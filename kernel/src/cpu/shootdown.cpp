#include "cpu/shootdown.hpp"

#include "arch/current_paging.hpp"
#include "cpu/ipi.hpp"
#include "cpu/topology.hpp"
#include "hal/cpu.hpp"
#include "memory/sync/atomic.hpp"
#include "memory/sync/lock_guard.hpp"
#include "memory/sync/spinlock.hpp"
#include "memory/vmm/tlb.hpp"

namespace aura::kernel {

namespace {

    using memory::MemoryOrder;
    using memory::VirtualRange;

    /**
     * @brief La demande en cours.
     *
     * Une seule à la fois, protegee par un verrou dedie. Une file par coeur
     * serait plus rapide sous forte charge ; elle serait aussi bien plus facile
     * a rendre incorrecte, et rien ne l'exige encore.
     */
    struct Request {
        memory::Atomic<std::uint64_t> generation{0};
        memory::Atomic<std::uint64_t> acknowledged{0};
        VirtualRange                  range{};
        bool                          everything = false;
    };

    Request           g_request;
    memory::Spinlock  g_lock;

    /// Generation deja traitee par chaque coeur.
    memory::Atomic<std::uint64_t> g_seen[MAX_CPUS];

    memory::Atomic<std::uint64_t> g_served{0};

    /// Tours d'attente avant d'abandonner un coeur qui ne repond pas.
    constexpr std::uint64_t TIMEOUT = 100'000'000;

    /**
     * @brief Action executee sur le coeur destinataire.
     *
     * Appelee par le gestionnaire d'IPI, et aussi depuis les boucles d'attente
     * de verrou. Elle ne prend aucun verrou : c'est ce qui la rend sure a
     * n'importe quel instant.
     */
    void Serve() {
        const std::size_t index = Topology().Current().Id().Index();
        if (index >= MAX_CPUS) {
            return;
        }

        const std::uint64_t generation = g_request.generation.Load(MemoryOrder::Acquire);

        // La generation est **revendiquee** avant d'agir, et non marquee apres.
        //
        // Ce coeur peut entrer ici par deux voies à la fois : le gestionnaire
        // d'IPI, et le crochet des boucles d'attente. Une interruption tombant
        // au milieu d'un Serve deja commence trouverait l'ancienne valeur, et le
        // travail serait fait — et surtout **accuse** — deux fois. L'emetteur
        // repartirait alors avec un accuse de trop, en croyant tous les coeurs
        // servis alors que l'un d'eux ne l'a pas ete.
        std::uint64_t expected = g_seen[index].Load(MemoryOrder::Relaxed);
        if (expected == generation) {
            return;
        }
        if (!g_seen[index].CompareExchangeStrong(expected, generation,
                                                 MemoryOrder::AcquireRelease)) {
            return;   // une autre voie s'en est chargee
        }

        // La plage a ete publiee avant la generation : la lire ici est sur.
        if (g_request.everything) {
            arch::Paging::InvalidateAll();
        } else {
            memory::TlbManager<arch::Paging>::InvalidateRange(g_request.range);
        }

        g_served.FetchAdd(1, MemoryOrder::Relaxed);

        // L'accuse vient apres l'invalidation : l'ordre Release garantit a
        // l'emetteur que le tampon est reellement purge quand il le voit.
        g_request.acknowledged.FetchAdd(1, MemoryOrder::Release);
    }

    void Broadcast(VirtualRange range, bool everything) {
        CpuTopology& topology = Topology();

        const std::size_t others = topology.OnlineCount() - 1;
        if (others == 0) {
            return;   // seul en ligne : l'invalidation locale suffit
        }

        const memory::LockGuard guard(g_lock);

        g_request.range = range;
        g_request.everything = everything;

        const std::uint64_t before = g_request.acknowledged.Load(MemoryOrder::Acquire);
        const std::uint64_t next   = g_request.generation.Load(MemoryOrder::Relaxed) + 1;

        // L'emetteur se marque comme ayant deja servi cette generation. Sans
        // cela, il traiterait sa propre demande dans sa boucle d'attente et
        // s'accuserait reception a lui-meme : l'attente se terminerait alors
        // avec un accuse de moins que de coeurs distants, et l'appelant
        // recyclerait des trames qu'un autre coeur traduit encore.
        const std::size_t self = topology.Current().Id().Index();
        if (self < MAX_CPUS) {
            g_seen[self].Store(next, MemoryOrder::Relaxed);
        }

        // La demande est publiee avant la generation qui l'annonce.
        g_request.generation.Store(next, MemoryOrder::Release);

        SendIpiOthers(IpiReason::TlbShootdown);

        std::uint64_t spins = 0;
        while (g_request.acknowledged.Load(MemoryOrder::Acquire) - before < others &&
               spins < TIMEOUT) {
            // On sert aussi les demandes des autres pendant qu'on attend : sans
            // cela, deux coeurs qui s'invalident mutuellement s'attendraient.
            Serve();
            HAL::CPU::Relax();
            ++spins;
        }
    }

} /* namespace */

void ShootdownRange(VirtualRange range) {
    // Local d'abord : le coeur emetteur ne recoit pas son propre IPI.
    memory::TlbManager<arch::Paging>::InvalidateRange(range);
    Broadcast(range, false);
}

namespace {

    /// Adaptateur installe dans TlbManager : il ne fait que la part distante,
    /// la part locale ayant deja eu lieu chez l'appelant.
    void RemoteOnly(VirtualRange range) { Broadcast(range, false); }

} /* namespace */

void ShootdownAll() {
    arch::Paging::InvalidateAll();
    Broadcast(VirtualRange{}, true);
}

void InitialiseShootdown() {
    SetIpiAction(IpiReason::TlbShootdown, &Serve);
    memory::TlbManager<arch::Paging>::SetRemoteShootdown(&RemoteOnly);

    // Le crochet des boucles d'attente : c'est lui qui empeche l'interblocage
    // entre un coeur qui attend un verrou et celui qui attend son accuse.
    memory::SetSpinHook(&Serve);
}

std::uint64_t ShootdownCount() {
    return g_served.Load();
}

} /* namespace aura::kernel */
