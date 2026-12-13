#include "cpu/ipi.hpp"

#include "arch/current_smp.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "memory/sync/atomic.hpp"

namespace aura::kernel {

namespace {

    /**
     * @brief Raisons en attente, par coeur.
     *
     * Un champ de bits atomique, et non une file : une raison se **fusionne**.
     * Recevoir deux fois « invalide ton tampon » revient à le recevoir une
     * fois, et une file finirait par deborder sous un coeur lent. C'est aussi
     * ce qui rend l'operation sans allocation, donc utilisable depuis un
     * gestionnaire d'interruption.
     */
    memory::Atomic<std::uint32_t> g_pending[MAX_CPUS];

    /// Compteur d'IPI recus, par coeur.
    memory::Atomic<std::uint64_t> g_received[MAX_CPUS];

    /// Une action par raison, partagee par tous les coeurs.
    IpiAction g_actions[IPI_REASON_COUNT];

    [[nodiscard]] std::uint32_t Bit(IpiReason reason) {
        return 1u << static_cast<std::uint32_t>(reason);
    }

    void Post(CpuId target, IpiReason reason) {
        if (!target.IsValid() || target.Index() >= MAX_CPUS) {
            return;
        }

        // La raison est publiee avant l'envoi : le coeur reveille doit la voir.
        g_pending[target.Index()].FetchOr(Bit(reason), memory::MemoryOrder::Release);
    }

} /* namespace */

const char* Describe(IpiReason reason) {
    switch (reason) {
    case IpiReason::Reschedule:   return "reordonnancement";
    case IpiReason::TlbShootdown: return "invalidation de TLB";
    case IpiReason::Stop:         return "arret";
    case IpiReason::Wakeup:       return "reveil";
    case IpiReason::Count:        break;
    }
    return "?";
}

void SetIpiAction(IpiReason reason, IpiAction action) {
    const auto index = static_cast<std::size_t>(reason);
    if (index < IPI_REASON_COUNT) {
        g_actions[index] = action;
    }
}

void SendIpi(CpuId target, IpiReason reason) {
    auto found = Topology().GetCpu(target);
    if (found.IsNone()) {
        return;
    }

    CpuLocal* cpu = found.Unwrap();
    if (!cpu->IsOnline()) {
        // Un coeur hors ligne ne repondra pas : lui envoyer un IPI et l'attendre
        // bloquerait l'emetteur pour toujours.
        return;
    }

    Post(target, reason);

    if (cpu->Id() == Topology().Current().Id()) {
        // Un coeur qui s'adresse a lui-meme n'a pas besoin d'une interruption :
        // il lui suffit de traiter la raison au prochain point de service.
        return;
    }

    arch::Smp::SendIpi(cpu->HardwareId());
}

void SendIpiOthers(IpiReason reason) {
    CpuTopology&  topology = Topology();
    const CpuId   self     = topology.Current().Id();

    for (std::size_t index = 0; index < topology.Count(); ++index) {
        const CpuId target{static_cast<CpuId::ValueType>(index)};
        if (target != self) {
            SendIpi(target, reason);
        }
    }
}

void SendIpiAll(IpiReason reason) {
    CpuTopology& topology = Topology();

    for (std::size_t index = 0; index < topology.Count(); ++index) {
        SendIpi(CpuId{static_cast<CpuId::ValueType>(index)}, reason);
    }
}

void ServiceIpi() {
    const std::size_t index = Topology().Current().Id().Index();
    if (index >= MAX_CPUS) {
        return;
    }

    // Tout est preleve d'un coup : une raison qui arriverait pendant le
    // traitement sera vue au tour suivant, et non perdue.
    const std::uint32_t pending =
        g_pending[index].Exchange(0, memory::MemoryOrder::Acquire);
    if (pending == 0) {
        return;
    }

    g_received[index].FetchAdd(1, memory::MemoryOrder::Relaxed);

    for (std::size_t reason = 0; reason < IPI_REASON_COUNT; ++reason) {
        if ((pending & (1u << reason)) == 0) {
            continue;
        }
        if (g_actions[reason] != nullptr) {
            g_actions[reason]();
        }
    }
}

std::uint64_t IpiReceivedCount() {
    const std::size_t index = Topology().Current().Id().Index();
    return index < MAX_CPUS ? g_received[index].Load() : 0;
}

bool InitialiseIpi() {
    return arch::Smp::InitialiseIpi();
}

} /* namespace aura::kernel */
