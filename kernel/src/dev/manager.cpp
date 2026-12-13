#include "dev/manager.hpp"

#include "memory/sync/lock_guard.hpp"

namespace aura::kernel::dev {

namespace {

    /// Constant-initialisée : aucun constructeur statique n'est exécuté par le
    /// noyau, et un `DriverManager` n'a que des membres à valeur par défaut.
    constinit DriverManager g_manager;

} /* namespace */

// ============================================================================
// BUS
// ============================================================================

DeviceStatus DriverManager::RegisterBus(Bus& bus) {
    std::size_t slot = MAX_BUSES;
    {
        const memory::LockGuard guard(m_lock);
        for (std::size_t index = 0; index < MAX_BUSES; ++index) {
            if (m_buses[index] == &bus) {
                return lib::Err(DeviceError::AlreadyExists);
            }
            if (m_buses[index] == nullptr && slot == MAX_BUSES) {
                slot = index;
            }
        }
        if (slot == MAX_BUSES) {
            return lib::Err(DeviceError::NoSpace);
        }
        // Réservé avant de rendre le verrou : un second enregistrement
        // concurrent ne doit pas prendre le même emplacement.
        m_buses[slot] = &bus;
    }

    DeviceDescription root{};
    root.name = lib::StringView{bus.Name()};
    root.bus  = BusKind::Root;

    const auto added = AddDevice(root);
    if (added.IsError()) {
        const memory::LockGuard guard(m_lock);
        m_buses[slot] = nullptr;
        return lib::Err(added.Error());
    }

    {
        const memory::LockGuard guard(m_lock);
        m_bus_roots[slot] = added.Value();
    }

    const auto scanned = bus.Scan(*this, *added.Value());
    if (scanned.IsError() && scanned.Error() == DeviceError::NotPresent) {
        // Un bus absent de cette machine n'est pas retenu : sa racine vide
        // laisserait croire à un bus présent dont rien n'a été trouvé.
        (void)RemoveDevice(*added.Value());
        const memory::LockGuard guard(m_lock);
        m_buses[slot]     = nullptr;
        m_bus_roots[slot] = nullptr;
    }
    return scanned;
}

// ============================================================================
// PÉRIPHÉRIQUES
// ============================================================================

Device* DriverManager::FindLocked(lib::StringView name) {
    for (Device& device : m_devices) {
        if (device.IsPresent() && device.Name() == name) {
            return &device;
        }
    }
    return nullptr;
}

DeviceResult<Device*> DriverManager::AddDevice(const DeviceDescription& description) {
    Device* device = nullptr;
    {
        const memory::LockGuard guard(m_lock);

        if (FindLocked(description.name) != nullptr) {
            return lib::Err(DeviceError::AlreadyExists);
        }
        if (description.parent != nullptr && !description.parent->IsPresent()) {
            // Un parent déjà retiré : l'enfant naîtrait orphelin, et
            // `RemoveDevice` ne le trouverait jamais en descendant l'arbre.
            return lib::Err(DeviceError::NotPresent);
        }

        for (Device& candidate : m_devices) {
            if (!candidate.IsPresent()) {
                device = &candidate;
                break;
            }
        }
        if (device == nullptr) {
            ++m_rejected;
            return lib::Err(DeviceError::NoSpace);
        }

        const auto assigned = device->Assign(description);
        if (assigned.IsError()) {
            return lib::Err(assigned.Error());
        }
    }

    // Une racine de bus n'est jamais proposée : c'est un nœud de l'arbre, pas
    // du matériel.
    if (description.bus != BusKind::Root && Probe(*device, nullptr)) {
        RetryDeferred();
    }
    return lib::Ok(device);
}

DeviceStatus DriverManager::Detach(Device& device) {
    Driver* driver = nullptr;
    {
        const memory::LockGuard guard(m_lock);
        if (device.m_state == DeviceState::Probing) {
            return lib::Err(DeviceError::Busy);
        }
        if (device.m_state != DeviceState::Bound) {
            device.m_state       = DeviceState::Unbound;
            device.m_driver      = nullptr;
            device.m_driver_data = nullptr;
            return {};
        }

        // Réservé pendant `Unbind`, pour la même raison que pendant `Bind`.
        driver         = device.m_driver;
        device.m_state = DeviceState::Probing;
        ++m_probing;
    }

    driver->Unbind(device);

    const memory::LockGuard guard(m_lock);
    --m_probing;
    device.m_state       = DeviceState::Unbound;
    device.m_driver      = nullptr;
    device.m_driver_data = nullptr;
    return {};
}

DeviceStatus DriverManager::RemoveDevice(Device& device) {
    if (!device.IsPresent()) {
        return lib::Err(DeviceError::NotPresent);
    }

    // Les descendants d'abord, en profondeur.
    const auto children = RemoveChildren(device);
    if (children.IsError()) {
        return children;
    }

    const auto detached = Detach(device);
    if (detached.IsError()) {
        return detached;
    }

    const memory::LockGuard guard(m_lock);
    for (std::size_t index = 0; index < MAX_BUSES; ++index) {
        if (m_bus_roots[index] == &device) {
            m_bus_roots[index] = nullptr;
        }
    }
    device.Clear();
    return {};
}

DeviceStatus DriverManager::RemoveChildren(const Device& parent) {
    // Un enfant à la fois, en recommençant la recherche : `RemoveDevice`
    // emporte aussi ses propres descendants, et libère des emplacements.
    for (;;) {
        Device* child = nullptr;
        {
            const memory::LockGuard guard(m_lock);
            for (Device& candidate : m_devices) {
                if (candidate.IsPresent() && candidate.m_parent == &parent) {
                    child = &candidate;
                    break;
                }
            }
        }
        if (child == nullptr) {
            return {};
        }
        const auto removed = RemoveDevice(*child);
        if (removed.IsError()) {
            return removed;
        }
    }
}

// ============================================================================
// PILOTES
// ============================================================================

DeviceStatus DriverManager::RegisterDriver(Driver& driver) {
    {
        const memory::LockGuard guard(m_lock);
        Driver** free_slot = nullptr;
        for (Driver*& slot : m_drivers) {
            if (slot == &driver) {
                return lib::Err(DeviceError::AlreadyExists);
            }
            if (slot == nullptr && free_slot == nullptr) {
                free_slot = &slot;
            }
        }
        if (free_slot == nullptr) {
            return lib::Err(DeviceError::NoSpace);
        }
        *free_slot = &driver;
    }

    // Seul le nouveau pilote est proposé : les autres ont déjà vu ces
    // périphériques, et un pilote qui a échoué une fois échouerait de nouveau.
    bool bound_any = false;
    for (Device& device : m_devices) {
        if (device.IsPresent() && device.Bus() != BusKind::Root) {
            bound_any |= Probe(device, &driver);
        }
    }
    if (bound_any) {
        RetryDeferred();
    }
    return {};
}

DeviceStatus DriverManager::UnregisterDriver(Driver& driver) {
    {
        const memory::LockGuard guard(m_lock);
        if (m_probing != 0) {
            return lib::Err(DeviceError::Busy);
        }

        bool known = false;
        for (Driver*& slot : m_drivers) {
            if (slot == &driver) {
                // Retiré de la table avant le détachement : aucun sondage
                // concurrent ne doit pouvoir le reprendre entre-temps.
                slot  = nullptr;
                known = true;
            }
        }
        if (!known) {
            return lib::Err(DeviceError::NotFound);
        }
    }

    for (Device& device : m_devices) {
        bool mine = false;
        {
            const memory::LockGuard guard(m_lock);
            mine = device.IsPresent() && device.m_driver == &driver &&
                   device.m_state == DeviceState::Bound;
        }
        if (mine) {
            const auto detached = Detach(device);
            if (detached.IsError()) {
                return detached;
            }
        }
    }
    return {};
}

// ============================================================================
// APPARIEMENT
// ============================================================================

bool DriverManager::Probe(Device& device, Driver* only) {
    bool deferred = false;

    // Un pilote n'est essayé qu'une fois par sondage. Le tableau est local :
    // aucun état ne survit à l'appel, et deux cœurs qui sondent des
    // périphériques différents ne se partagent rien.
    bool tried[MAX_DRIVERS]{};

    for (std::size_t attempt = 0; attempt < MAX_DRIVERS; ++attempt) {
        Driver*   driver    = nullptr;
        std::size_t chosen  = MAX_DRIVERS;
        MatchRank best      = MatchRank::None;

        {
            const memory::LockGuard guard(m_lock);
            if (!device.IsPresent()) {
                return false;
            }
            if (device.m_state != DeviceState::Unbound &&
                device.m_state != DeviceState::Deferred) {
                // Lié ou en cours de sondage ailleurs : ce n'est plus à nous.
                return device.m_state == DeviceState::Bound;
            }

            // Choisir le meilleur candidat, et non le premier enregistré :
            // un pilote de classe ne doit pas masquer un pilote qui connaît
            // le modèle exact, quel que soit l'ordre d'arrivée.
            for (std::size_t index = 0; index < MAX_DRIVERS; ++index) {
                Driver* candidate = m_drivers[index];
                if (candidate == nullptr || tried[index] ||
                    (only != nullptr && candidate != only)) {
                    continue;
                }
                // `Match` est sans effet ni accès au matériel : l'appeler sous
                // le verrou ne coûte qu'une comparaison de chaînes.
                if (!candidate->Match(device)) {
                    continue;
                }
                const MatchRank rank = candidate->Rank(device);
                if (rank > best) {
                    best   = rank;
                    driver = candidate;
                    chosen = index;
                }
            }

            if (driver == nullptr) {
                return false;
            }

            tried[chosen]       = true;
            device.m_state       = DeviceState::Probing;
            device.m_driver      = driver;
            device.m_driver_data = nullptr;
            ++m_probing;
        }

        const auto bound = driver->Bind(device);

        const memory::LockGuard guard(m_lock);
        --m_probing;
        if (bound.IsOk()) {
            device.m_state = DeviceState::Bound;
            return true;
        }

        // Échec ou report : l'état éventuellement posé par le pilote avant son
        // échec ne doit pas survivre, le suivant ne saurait qu'en faire.
        device.m_driver      = nullptr;
        device.m_driver_data = nullptr;
        if (bound.Error() == DeviceError::ProbeDeferred) {
            deferred = true;
        }
        device.m_state = deferred ? DeviceState::Deferred : DeviceState::Unbound;
    }

    return false;
}

void DriverManager::RetryDeferred() {
    {
        const memory::LockGuard guard(m_lock);
        if (m_retrying) {
            // Une liaison faite pendant l'essai en cours : la boucle en cours
            // repassera, inutile d'en empiler une seconde.
            m_retry_needed = true;
            return;
        }
        m_retrying = true;
    }

    for (;;) {
        {
            const memory::LockGuard guard(m_lock);
            m_retry_needed = false;
        }

        bool progress = false;
        for (Device& device : m_devices) {
            bool waiting = false;
            {
                const memory::LockGuard guard(m_lock);
                waiting = device.IsPresent() && device.m_state == DeviceState::Deferred;
            }
            if (waiting) {
                progress |= Probe(device, nullptr);
            }
        }

        const memory::LockGuard guard(m_lock);
        if (!progress && !m_retry_needed) {
            m_retrying = false;
            return;
        }
    }
}

// ============================================================================
// INVENTAIRE
// ============================================================================

std::size_t DriverManager::DeviceCount() const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Device& device : m_devices) {
        if (device.IsPresent()) {
            ++count;
        }
    }
    return count;
}

std::size_t DriverManager::BoundCount() const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Device& device : m_devices) {
        if (device.IsPresent() && device.IsBound()) {
            ++count;
        }
    }
    return count;
}

std::size_t DriverManager::DeferredCount() const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Device& device : m_devices) {
        if (device.IsPresent() && device.State() == DeviceState::Deferred) {
            ++count;
        }
    }
    return count;
}

std::size_t DriverManager::DriverCount() const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Driver* driver : m_drivers) {
        if (driver != nullptr) {
            ++count;
        }
    }
    return count;
}

std::size_t DriverManager::BusCount() const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Bus* bus : m_buses) {
        if (bus != nullptr) {
            ++count;
        }
    }
    return count;
}

std::size_t DriverManager::RejectedCount() const {
    const memory::LockGuard guard(m_lock);
    return m_rejected;
}

std::size_t DriverManager::DeviceCount(DeviceClass device_class) const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Device& device : m_devices) {
        if (device.IsPresent() && device.Class() == device_class) {
            ++count;
        }
    }
    return count;
}

std::size_t DriverManager::BoundCount(DeviceClass device_class) const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Device& device : m_devices) {
        if (device.IsPresent() && device.IsBound() && device.Class() == device_class) {
            ++count;
        }
    }
    return count;
}

lib::Option<Device*> DriverManager::FindByClass(DeviceClass device_class,
                                                std::size_t occurrence) {
    const memory::LockGuard guard(m_lock);
    for (Device& device : m_devices) {
        if (!device.IsPresent() || device.Class() != device_class) {
            continue;
        }
        if (occurrence == 0) {
            return lib::Some{&device};
        }
        --occurrence;
    }
    return lib::NONE;
}

DeviceStatus DriverManager::SuspendAll() {
    Device* devices[MAX_DEVICES]{};
    Driver* drivers[MAX_DEVICES]{};
    std::size_t count = 0;

    {
        const memory::LockGuard guard(m_lock);
        for (Device& device : m_devices) {
            if (device.IsPresent() && device.IsBound()) {
                devices[count] = &device;
                drivers[count] = device.BoundDriver();
                ++count;
            }
        }
    }

    DeviceStatus first{};
    for (std::size_t index = 0; index < count; ++index) {
        const auto status = drivers[index]->Suspend(*devices[index]);
        if (status.IsError() && first.IsOk()) {
            first = status;
        }
    }
    return first;
}

DeviceStatus DriverManager::ResumeAll() {
    Device* devices[MAX_DEVICES]{};
    Driver* drivers[MAX_DEVICES]{};
    std::size_t count = 0;

    {
        const memory::LockGuard guard(m_lock);
        for (Device& device : m_devices) {
            if (device.IsPresent() && device.IsBound()) {
                devices[count] = &device;
                drivers[count] = device.BoundDriver();
                ++count;
            }
        }
    }

    DeviceStatus first{};
    for (std::size_t index = 0; index < count; ++index) {
        const auto status = drivers[index]->Resume(*devices[index]);
        if (status.IsError() && first.IsOk()) {
            first = status;
        }
    }
    return first;
}

void DriverManager::ShutdownAll() {
    Device* devices[MAX_DEVICES]{};
    Driver* drivers[MAX_DEVICES]{};
    std::size_t count = 0;

    {
        const memory::LockGuard guard(m_lock);
        for (Device& device : m_devices) {
            if (device.IsPresent() && device.IsBound()) {
                devices[count] = &device;
                drivers[count] = device.BoundDriver();
                ++count;
            }
        }
    }

    for (std::size_t index = 0; index < count; ++index) {
        drivers[index]->Shutdown(*devices[index]);
    }
}

lib::Option<Device*> DriverManager::DeviceAt(std::size_t index) {
    const memory::LockGuard guard(m_lock);
    std::size_t seen = 0;
    for (Device& device : m_devices) {
        if (!device.IsPresent()) {
            continue;
        }
        if (seen == index) {
            return lib::Some{&device};
        }
        ++seen;
    }
    return lib::NONE;
}

lib::Option<Device*> DriverManager::Find(lib::StringView name) {
    const memory::LockGuard guard(m_lock);
    Device* device = FindLocked(name);
    if (device == nullptr) {
        return lib::NONE;
    }
    return lib::Some{device};
}

lib::Option<Device*> DriverManager::FindBusRoot(lib::StringView name) {
    const memory::LockGuard guard(m_lock);
    for (Device* root : m_bus_roots) {
        if (root != nullptr && root->Name() == name) {
            return lib::Some{root};
        }
    }
    return lib::NONE;
}

lib::Option<Driver*> DriverManager::DriverAt(std::size_t index) const {
    const memory::LockGuard guard(m_lock);
    std::size_t seen = 0;
    for (Driver* driver : m_drivers) {
        if (driver == nullptr) {
            continue;
        }
        if (seen == index) {
            return lib::Some{driver};
        }
        ++seen;
    }
    return lib::NONE;
}

std::size_t DriverManager::ChildCount(const Device& parent) const {
    const memory::LockGuard guard(m_lock);
    std::size_t count = 0;
    for (const Device& device : m_devices) {
        if (device.IsPresent() && device.Parent() == &parent) {
            ++count;
        }
    }
    return count;
}

DriverManager& Devices() {
    return g_manager;
}

} // namespace aura::kernel::dev
