#pragma once

/**
 * @brief Métadonnées par trame physique.
 *
 * ## À quoi elles servent
 * Un allocateur qui ne saurait que « libre » ou « occupée » suffirait à
 * distribuer des pages. Il ne suffit pas à un noyau : le buddy a besoin de
 * connaître l'ordre et l'état de la trame voisine pour fusionner, le
 * Copy-on-Write a besoin de savoir combien d'espaces d'adressage partagent une
 * trame, et le slab a besoin de retrouver le cache d'origine d'une page rendue.
 *
 * Ces quatre besoins tiennent dans seize octets par trame, soit 0,4 % de la
 * mémoire décrite.
 *
 * ## Dimensionnement — un piège à éviter
 * La table couvre l'intervalle des trames utilisables, et non l'intervalle des
 * adresses rapportées par le firmware. La distinction n'est pas théorique : sur
 * la machine x86_64 de QEMU, la carte mémoire déclare une région réservée à
 * 0xFD00000000, soit 1 Tio d'étendue totale pour 128 Mio de RAM. Se dimensionner
 * sur la borne haute réserverait 4 Gio de métadonnées pour décrire 128 Mio.
 *
 * L'indexation est de même relative à la première trame utilisable : sur ARM et
 * RISC-V la RAM commence à 1 ou 2 Gio, et un tableau partant de la trame zéro
 * gaspillerait des mégaoctets à décrire un trou.
 *
 * ## Garanties SMP
 * Le compteur de références est atomique et manipulable sans verrou. Les autres
 * champs sont protégés par le verrou de l'allocateur qui possède la trame.
 */
#include <cstdint>

#include "memory/core/address.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/bootstrap.hpp"
#include "memory/sync/atomic.hpp"

namespace aura::kernel::memory {

    // Valeur signalant l'absence de trame dans un chaînage.
    inline constexpr std::uint32_t NO_FRAME = ~std::uint32_t{0};

    // État d'une trame, combinable par OU.
    enum class PageFlag : std::uint16_t {
        None     = 0,
        // Dans une liste libre : distribuable.
        Free     = 1u << 0,
        // Jamais distribuable : image du noyau, firmware, MMIO, trou de la carte.
        Reserved = 1u << 1,
        // Première trame d'un bloc buddy ; les suivantes n'ont pas d'ordre propre.
        Head     = 1u << 2,
        // Appartient à un slab (jalon 4).
        Slab     = 1u << 3,
        // Ne peut être ni déplacée ni évincée — cible de DMA en cours.
        Pinned   = 1u << 4,
    };

    [[nodiscard]] constexpr PageFlag operator|(PageFlag left, PageFlag right) {
        return static_cast<PageFlag>(static_cast<std::uint16_t>(left) |
                                     static_cast<std::uint16_t>(right));
    }

    [[nodiscard]] constexpr bool Has(PageFlag set, PageFlag flag) {
        return (static_cast<std::uint16_t>(set) & static_cast<std::uint16_t>(flag)) != 0;
    }

    /**
     * @brief État d'une trame physique.
     *
     * Les chaînages sont des index de trame et non des pointeurs : ils occupent
     * moitié moins de place, et surtout ils restent valides quand la trame
     * elle-même n'est pas mappée. Ranger les liens dans la page libre — l'astuce
     * habituelle — obligerait à garder toute la mémoire physique accessible.
     */
    struct PageMetadata {
        // Nombre d'espaces d'adressage partageant la trame. Zéro pour une trame
        // libre, un pour une trame possédée, davantage après un fork.
        Atomic<std::uint32_t> references{0};
        std::uint32_t next = NO_FRAME;
        std::uint32_t prev = NO_FRAME;

        // Ordre du bloc buddy dont cette trame est la tête.
        std::uint8_t  order = 0;
        // Zone physique d'appartenance.
        std::uint8_t  zone  = 0;
        // Combinaison de PageFlag.
        std::uint16_t flags = 0;
    };

    static_assert(sizeof(PageMetadata) == 16,
                  "Seize octets par trame : toute croissance se paie sur la RAM décrite");

    /**
     * @brief Table des métadonnées, indexée par numéro de trame absolu.
     *
     * Invariants : la table est immuable une fois initialisée ; toute trame hors
     * de l'intervalle couvert est signalée par Covers() plutôt que d'entraîner
     * un accès hors bornes.
     *
     * Propriété : la mémoire vient de l'allocateur d'amorçage et n'est jamais
     * rendue — la table vit aussi longtemps que le noyau.
     */
    class PageMetadataTable {
    public:
        constexpr PageMetadataTable() = default;

        PageMetadataTable(const PageMetadataTable&)            = delete;
        PageMetadataTable& operator=(const PageMetadataTable&) = delete;

        /**
         * @brief Alloue et initialise la table couvrant `covered`.
         * 
         * @param covered Intervalle de trames à décrire, aligné sur une page.
         * @param source  Allocateur d'amorçage fournissant le stockage.
         * @post Toutes les trames sont marquées Reserved : c'est l'allocateur
         *       qui, en recevant ses plages libres, les rendra distribuables.
         *       Le sens de la précaution est de ne jamais distribuer par défaut.
         */
        MemoryStatus Initialise(PhysicalRange covered, BootstrapAllocator& source);
        [[nodiscard]] bool IsReady() const { return m_entries != nullptr; }

        [[nodiscard]] bool Covers(PhysicalPage page) const {
            return page.Index() >= m_first_frame &&
                   page.Index() < m_first_frame + m_count;
        }

        [[nodiscard]] PageMetadata& At(PhysicalPage page) {
            return m_entries[page.Index() - m_first_frame];
        }

        [[nodiscard]] const PageMetadata& At(PhysicalPage page) const {
            return m_entries[page.Index() - m_first_frame];
        }

        [[nodiscard]] PhysicalPage FirstPage() const { return PhysicalPage{m_first_frame}; }
        [[nodiscard]] std::uint64_t Count() const { return m_count; }
        [[nodiscard]] PhysicalRange Covered() const;

        // Octets consommés par la table.
        [[nodiscard]] std::uint64_t FootprintBytes() const {
            return m_count * sizeof(PageMetadata);
        }

        // --- Compteur de références ---
        //
        // Sans verrou : c'est le seul champ qu'un autre cœur peut modifier
        // pendant qu'on le lit, et le Copy-on-Write en dépend entièrement.

        // Incrémente le compteur ; renvoie sa nouvelle valeur.
        std::uint32_t Acquire(PhysicalPage page) {
            return At(page).references.FetchAdd(1, MemoryOrder::Relaxed) + 1;
        }

        /**
         * @brief Décrémente le compteur ; renvoie sa nouvelle valeur.
         * 
         * L'ordre Release garantit que tout ce que ce cœur a écrit dans la page
         * est visible du cœur qui observera le compteur tomber à zéro et
         * recyclera la trame.
         */
        std::uint32_t Release(PhysicalPage page) {
            const std::uint32_t previous =
                At(page).references.FetchSub(1, MemoryOrder::Release);
            KERNEL_REQUIRE(previous != 0, "PageMetadata : libération d'une trame à zéro référence");
            return previous - 1;
        }

        [[nodiscard]] std::uint32_t References(PhysicalPage page) const {
            return At(page).references.Load(MemoryOrder::Relaxed);
        }

        // --- Drapeaux ---
        [[nodiscard]] bool HasFlag(PhysicalPage page, PageFlag flag) const {
            return Has(static_cast<PageFlag>(At(page).flags), flag);
        }

        void SetFlag(PhysicalPage page, PageFlag flag) {
            At(page).flags |= static_cast<std::uint16_t>(flag);
        }

        void ClearFlag(PhysicalPage page, PageFlag flag) {
            At(page).flags &= static_cast<std::uint16_t>(~static_cast<std::uint16_t>(flag));
        }

    private:
        PageMetadata* m_entries     = nullptr;
        std::uint64_t m_first_frame = 0;
        std::uint64_t m_count       = 0;
    };

    /**
     * @brief Intervalle de trames utilisables de la carte mémoire.
     *
     * Borne basse et borne haute des seules régions distribuables, ce qui évite
     * de dimensionner la table sur les régions MMIO très hautes du firmware.
     */
    [[nodiscard]] PhysicalRange UsableFrameSpan(const HAL::BootInfo& info);

}
 // namespace aura::kernel::memory