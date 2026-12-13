#include "audio/audio.hpp"

#include <new>
#include <utility>

#include "audio/backend.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"

namespace aura::kernel::audio {

namespace {

    constexpr std::size_t MAX_BACKENDS = 4;

    struct State {
        detail::Backend backends[MAX_BACKENDS]{};
        std::size_t     count = 0;
        detail::Backend* active = nullptr;
        Info            info{};
        bool            initialised = false;
        memory::Spinlock lock;
    };

    alignas(State) std::uint8_t g_storage[sizeof(State)]{};
    State* g_state = nullptr;

    void CopyName(char (&destination)[32], const char* source) {
        std::size_t index = 0;
        if (source != nullptr) {
            while (index + 1 < sizeof(destination) && source[index] != '\0') {
                destination[index] = source[index];
                ++index;
            }
        }
        destination[index] = '\0';
    }

    State& EnsureState() {
        if (g_state == nullptr) {
            g_state = new (static_cast<void*>(g_storage)) State();
        }
        return *g_state;
    }

    void Activate(State& state, detail::Backend& backend) {
        state.active = &backend;
        state.info = backend.info;
        state.info.ready = true;
        state.info.volume = backend.info.volume;
        state.info.capacity_frames = backend.info.capacity_frames;
        CopyName(state.info.name, backend.name);
    }

} /* namespace */

namespace detail {

    bool Register(const Backend& backend) {
        if (backend.ops == nullptr || backend.ops->play == nullptr) {
            return false;
        }
        State& state = EnsureState();
        const memory::LockGuard guard(state.lock);
        if (state.count >= MAX_BACKENDS) {
            return false;
        }
        detail::Backend& slot = state.backends[state.count++];
        slot = backend;
        slot.info.ready = true;
        slot.info.volume = backend.info.volume;
        if (state.active == nullptr || slot.priority > state.active->priority) {
            Activate(state, slot);
        }
        return true;
    }

    bool Unregister(void* context) {
        if (g_state == nullptr) {
            return false;
        }
        State& state = *g_state;
        const memory::LockGuard guard(state.lock);
        std::size_t index = 0;
        while (index < state.count && state.backends[index].context != context) {
            ++index;
        }
        if (index >= state.count) {
            return false;
        }
        for (std::size_t current = index; current + 1 < state.count; ++current) {
            state.backends[current] = state.backends[current + 1];
        }
        --state.count;
        state.backends[state.count] = detail::Backend{};
        // Les emplacements ont glisse : on recalcule le meilleur backend
        // plutot que de garder un pointeur sur une case deplacee.
        state.active = nullptr;
        for (std::size_t current = 0; current < state.count; ++current) {
            detail::Backend& candidate = state.backends[current];
            if (state.active == nullptr ||
                candidate.priority > state.active->priority) {
                state.active = &candidate;
            }
        }
        if (state.active != nullptr) {
            Activate(state, *state.active);
        } else {
            state.info = Info{};
        }
        return true;
    }

} /* namespace detail */

bool Initialise() {
    State& state = EnsureState();
    if (state.initialised) {
        return state.active != nullptr;
    }
    state.initialised = true;

    // HDA d'abord : c'est le contrôleur des PC modernes. virtio-sound est
    // enregistré par le gestionnaire de périphériques avant cet appel.
    // AC'97 reste le repli des machines émulées plus anciennes.
    (void)detail::ProbeHda();
    (void)detail::ProbeAc97();

    return state.active != nullptr;
}

const Info& DeviceInfo() {
    static const Info empty{};
    return g_state != nullptr ? g_state->info : empty;
}

bool IsReady() {
    return g_state != nullptr && g_state->active != nullptr &&
           g_state->active->ops != nullptr;
}

const char* BackendName() {
    if (!IsReady()) {
        return "";
    }
    return g_state->active->name;
}

std::uint32_t CapacityFrames() {
    if (!IsReady()) {
        return 0;
    }
    return g_state->info.capacity_frames;
}

bool Play(const std::int16_t* pcm, std::uint32_t frames) {
    if (!IsReady() || pcm == nullptr || frames == 0 ||
        frames > CapacityFrames()) {
        return false;
    }
    State& state = *g_state;
    const memory::LockGuard guard(state.lock);
    return state.active->ops->play(state.active->context, pcm, frames);
}

void Stop() {
    if (!IsReady()) {
        return;
    }
    State& state = *g_state;
    const memory::LockGuard guard(state.lock);
    if (state.active->ops->stop != nullptr) {
        state.active->ops->stop(state.active->context);
    }
}

bool SetVolume(std::uint32_t percent) {
    if (!IsReady()) {
        return false;
    }
    if (percent > 100) {
        percent = 100;
    }
    State& state = *g_state;
    const memory::LockGuard guard(state.lock);
    if (state.active->ops->set_volume == nullptr) {
        return false;
    }
    if (!state.active->ops->set_volume(state.active->context, percent)) {
        return false;
    }
    state.info.volume = percent;
    state.active->info.volume = percent;
    return true;
}

std::uint32_t Volume() {
    if (!IsReady()) {
        return 0;
    }
    return g_state->info.volume;
}

} // namespace aura::kernel::audio
