#pragma once

/**
 * @brief Metadonnees par trame physique.
 *
 * ## A quoi elles servent
 *
 * Un allocateur qui ne saurait que « libre » ou « occupee » suffirait a
 * distribuer des pages. Il ne suffit pas a un noyau : le buddy a besoin de
 * connaitre l'ordre et l'etat de la trame voisine pour fusionner, le
 * Copy-on-Write a besoin de savoir combien d'espaces d'adressage partagent une
 * trame, et le slab a besoin de retrouver le cache d'origine d'une page rendue.
 *
 * Ces quatre besoins tiennent dans seize octets par trame, soit 0,4 % de la
 * memoire decrite.
 *
 * ## Dimensionnement — un piege a eviter
 *
 * La table couvre l'intervalle des trames *utilisables*, et non l'intervalle des
 * adresses rapportees par le firmware. La distinction n'est pas theorique : sur
 * la machine x86_64 de QEMU, la carte memoire declare une region reservee a
 * 0xFD00000000, soit 1 Tio d'etendue totale pour 128 Mio de RAM. Se dimensionner
 * sur la borne haute reserverait 4 Gio de metadonnees pour decrire 128 Mio.
 *
 * L'indexation est de meme relative a la premiere trame utilisable : sur ARM et
 * RISC-V la RAM commence a 1 ou 2 Gio, et un tableau partant de la trame zero
 * gaspillerait des megaoctets a decrire un trou.
 *
 * ## Garanties SMP
 *
 * Le compteur de references est atomique et manipulable sans verrou. Les autres
 * champs sont proteges par le verrou de l'allocateur qui possede la trame.
 */

#include <cstdint>

#include "memory/core/address.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"
#include "memory/pma/bootstrap.hpp"
#include "memory/sync/atomic.hpp"

namespace kernel::memory {

    /// Valeur signalant l'absence de trame dans un chainage.
    inline constexpr std::uint32_t NO_FRAME = ~std::uint32_t{0};

    /// Etat d'une trame, combinable par OU.
    enum class PageFlag : std::uint16_t {
        None     = 0,
        /// Dans une liste libre : distribuable.
        Free     = 1u << 0,
        /// Jamais distribuable : image du noyau, firmware, MMIO, trou de la carte.
        Reserved = 1u << 1,
        /// Premiere trame d'un bloc buddy ; les suivantes n'ont pas d'ordre propre.
        Head     = 1u << 2,
        /// Appartient a un slab (jalon 4).
        Slab     = 1u << 3,
        /// Ne peut etre ni deplacee ni evincee — cible de DMA en cours.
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
     * @brief Etat d'une trame physique.
     *
     * Les chainages sont des index de trame et non des pointeurs : ils occupent
     * moitie moins de place, et surtout ils restent valides quand la trame
     * elle-meme n'est pas mappee. Ranger les liens dans la page libre — l'astuce
     * habituelle — obligerait a garder toute la memoire physique accessible.
     */
    struct PageMetadata {
        /// Nombre d'espaces d'adressage partageant la trame. Zero pour une trame
        /// libre, un pour une trame possedee, davantage apres un fork.
        Atomic<std::uint32_t> references{0};

        std::uint32_t next  = NO_FRAME;
        std::uint32_t prev  = NO_FRAME;

        /// Ordre du bloc buddy dont cette trame est la tete.
        std::uint8_t  order = 0;
        /// Zone physique d'appartenance.
        std::uint8_t  zone  = 0;
        /// Combinaison de PageFlag.
        std::uint16_t flags = 0;
    };

    static_assert(sizeof(PageMetadata) == 16,
                  "Seize octets par trame : toute croissance se paie sur la RAM decrite");

    /**
     * @brief Table des metadonnees, indexee par numero de trame absolu.
     *
     * Invariants : la table est immuable une fois initialisee ; toute trame hors
     * de l'intervalle couvert est signalee par Covers() plutot que d'entrainer
     * un acces hors bornes.
     *
     * Propriete : la memoire vient de l'allocateur d'amorcage et n'est jamais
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
         * @param covered Intervalle de trames a decrire, aligne sur une page.
         * @param source  Allocateur d'amorcage fournissant le stockage.
         * @post Toutes les trames sont marquees Reserved : c'est l'allocateur
         *       qui, en recevant ses plages libres, les rendra distribuables.
         *       Le sens de la precaution est de ne jamais distribuer par defaut.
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

        /// Octets consommes par la table.
        [[nodiscard]] std::uint64_t FootprintBytes() const {
            return m_count * sizeof(PageMetadata);
        }

        // --- Compteur de references ---
        //
        // Sans verrou : c'est le seul champ qu'un autre coeur peut modifier
        // pendant qu'on le lit, et le Copy-on-Write en depend entierement.

        /// Incremente le compteur ; renvoie sa nouvelle valeur.
        std::uint32_t Acquire(PhysicalPage page) {
            return At(page).references.FetchAdd(1, MemoryOrder::Relaxed) + 1;
        }

        /**
         * @brief Decremente le compteur ; renvoie sa nouvelle valeur.
         *
         * L'ordre Release garantit que tout ce que ce coeur a ecrit dans la page
         * est visible du coeur qui observera le compteur tomber a zero et
         * recyclera la trame.
         */
        std::uint32_t Release(PhysicalPage page) {
            const std::uint32_t previous =
                At(page).references.FetchSub(1, MemoryOrder::Release);
            KERNEL_REQUIRE(previous != 0, "PageMetadata : liberation d'une trame a zero reference");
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
     * @brief Intervalle de trames utilisables de la carte memoire.
     *
     * Borne basse et borne haute des seules regions distribuables, ce qui evite
     * de dimensionner la table sur les regions MMIO tres hautes du firmware.
     */
    [[nodiscard]] PhysicalRange UsableFrameSpan(const HAL::BootInfo& info);

} /* namespace kernel::memory */
