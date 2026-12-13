#include "cpu/topology.hpp"

#include "hal/cpu.hpp"
#include "kernel/panic.hpp"

namespace aura::kernel {

namespace {

    // En .bss, à la maniere des autres singletons du noyau : aucun constructeur
    // statique n'est execute ici, et un objet tout a zero est deja dans un etat
    // valide — non initialise, mais coherent.
    CpuTopology g_topology;

} /* namespace */

const char* CpuStatusName(CpuStatus status) {
    switch (status) {
    case CpuStatus::Offline:  return "hors ligne";
    case CpuStatus::Starting: return "en demarrage";
    case CpuStatus::Online:   return "en ligne";
    case CpuStatus::Stopping: return "en arret";
    case CpuStatus::Halted:   return "arrete";
    }
    return "inconnu";
}

bool CpuTopology::Initialise(const HAL::BootInfo& info, HardwareCpuId boot_hardware_id) {
    if (info.processor_count == 0) {
        return false;
    }

    m_count = 0;

    // Le cœur d'amorçage prend le CpuId 0, ou qu'il figure dans l'enumeration
    // du firmware — et meme s'il n'y figure pas : c'est lui qui execute ce code,
    // son existence n'est donc pas discutable.
    m_cpus[m_count].Describe(CpuId{0}, boot_hardware_id, true);
    m_cpus[m_count].SetStatus(CpuStatus::Online);
    ++m_count;

    for (std::size_t index = 0; index < info.processor_count && m_count < MAX_CPUS;
         ++index) {
        const HAL::ProcessorInfo& processor = info.processors[index];
        const HardwareCpuId       hardware_id{processor.hardware_id};

        if (hardware_id == boot_hardware_id) {
            // Deja inscrit ci-dessus ; le firmware ne lui donne pas d'autre nom.
            m_cpus[BOOT_CPU.Index()].Describe(BOOT_CPU, hardware_id, processor.usable);
            continue;
        }

        m_cpus[m_count].Describe(CpuId{static_cast<CpuId::ValueType>(m_count)},
                                 hardware_id, processor.usable);
        m_cpus[m_count].SetStatus(CpuStatus::Offline);
        ++m_count;
    }

    // Le cœur d'amorçage arme son propre registre per-CPU : les secondaires le
    // font a leur réveil, mais personne ne le ferait pour celui-ci. Sans cela,
    // `Current()` retomberait indéfiniment sur le parcours de la table.
    HAL::CPU::SetLocal(&m_cpus[BOOT_CPU.Index()]);

    return true;
}

std::size_t CpuTopology::OnlineCount() const {
    std::size_t online = 0;

    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_cpus[index].IsOnline()) {
            ++online;
        }
    }

    return online;
}

std::size_t CpuTopology::UsableCount() const {
    std::size_t usable = 0;

    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_cpus[index].IsUsable()) {
            ++usable;
        }
    }

    return usable;
}

lib::Option<CpuLocal*> CpuTopology::GetCpu(CpuId id) {
    if (!id.IsValid() || id.Index() >= m_count) {
        return lib::NONE;
    }

    return lib::MakeSome(&m_cpus[id.Index()]);
}

lib::Option<CpuId> CpuTopology::Lookup(HardwareCpuId hardware_id) const {
    for (std::size_t index = 0; index < m_count; ++index) {
        if (m_cpus[index].HardwareId() == hardware_id) {
            return lib::MakeSome(m_cpus[index].Id());
        }
    }

    return lib::NONE;
}

CpuLocal& CpuTopology::Current() {
    // Chemin normal : le registre per-CPU répond en une lecture. C'est ce que
    // promettait la premiere redaction de cette fonction, et ce que le
    // demarrage des cœurs secondaires a rendu possible.
    if (auto* local = static_cast<CpuLocal*>(HAL::CPU::GetLocal()); local != nullptr) {
        return *local;
    }

    // Repli, avant que le registre ne soit arme : la table fait foi.
    const HardwareCpuId hardware_id{HAL::CPU::CoreId()};

    const lib::Option<CpuId> id = Lookup(hardware_id);
    if (id.IsNone()) {
        // Un cœur qui execute du code du noyau sans figurer dans la table est
        // un cœur que personne ne pilote : continuer reviendrait a lui preter
        // l'etat d'un autre.
        Panic("Coeur materiel 0x%lx absent de la table de topologie.",
              static_cast<unsigned long>(hardware_id.Value()));
    }

    return m_cpus[id.Unwrap().Index()];
}

CpuTopology& Topology() {
    return g_topology;
}

} /* namespace aura::kernel */
