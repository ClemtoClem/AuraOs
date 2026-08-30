#pragma once

/**
 * @brief Parcours generique d'une table de traduction multi-niveaux.
 *
 * ## Ce que les trois architectures partagent
 *
 * Beaucoup plus qu'il n'y parait. Toutes trois decoupent l'adresse virtuelle en
 * tranches de neuf bits, chacune indexant une table de 512 entrees de huit
 * octets ; toutes trois autorisent une entree a designer soit la table du
 * niveau inferieur, soit directement un bloc de memoire ; toutes trois placent
 * l'adresse physique dans les bits hauts de l'entree.
 *
 * Ce qui differe tient entierement dans l'*encodage* d'une entree : quel bit
 * marque la validite, quel bit distingue un bloc d'une table, ou se logent les
 * permissions, comment se code le type de memoire.
 *
 * Ce fichier contient donc la logique — descente, creation des tables
 * intermediaires, choix de la plus grande taille de page utilisable, parcours de
 * plages — et la delegue a un `Format` pour tout ce qui touche aux bits. Trois
 * descripteurs de format d'une centaine de lignes suffisent alors a couvrir les
 * trois architectures, et une quatrieme ne demanderait rien de plus.
 *
 * ## Numerotation des niveaux
 *
 * Le niveau 0 est la racine, le niveau LEVELS-1 celui des pages de base. Une
 * entree du niveau L couvre 2^(12 + 9 * (LEVELS - 1 - L)) octets.
 */

#include <cstdint>

#include "kernel/memory.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_table.hpp"

namespace kernel::memory {

    /**
     * @brief Logique de parcours, parametree par l'encodage des entrees.
     *
     * `Format` doit fournir : le type Entry, la constante LEVELS, et de quoi
     * lire et fabriquer une entree. Voir arch/<arch>/paging.hpp.
     */
    template <typename Format>
    class PageTableWalker {
    public:
        using Entry = typename Format::Entry;

        static constexpr unsigned LEVELS      = Format::LEVELS;
        static constexpr unsigned INDEX_BITS  = 9;
        static constexpr std::size_t ENTRIES  = std::size_t{1} << INDEX_BITS;

        /// Decalage de l'adresse couverte par une entree de ce niveau.
        static constexpr unsigned ShiftAt(unsigned level) {
            return Page::SHIFT + INDEX_BITS * (LEVELS - 1 - level);
        }

        /// Nombre d'octets couverts par une entree de ce niveau.
        static constexpr std::uint64_t SizeAt(unsigned level) {
            return std::uint64_t{1} << ShiftAt(level);
        }

        /// Index de l'entree de ce niveau pour une adresse donnee.
        static constexpr std::size_t IndexAt(VirtualAddress address, unsigned level) {
            return static_cast<std::size_t>((address.Value() >> ShiftAt(level)) &
                                            (ENTRIES - 1));
        }

        /// Niveau dont les entrees couvrent exactement cette taille de page.
        /// Non `constexpr` : Option porte un destructeur, et n'est donc pas un
        /// type litteral.
        static lib::Option<unsigned> LevelFor(PageSize size) {
            for (unsigned level = 0; level < LEVELS; ++level) {
                if (ShiftAt(level) == Shift(size)) {
                    return lib::Some{level};
                }
            }
            return lib::NONE;
        }

        static Entry* TableAt(PhysicalAddress physical) {
            return DirectPointer<Entry>(physical);
        }

        // ====================================================================
        // MAPPAGE
        // ====================================================================

        /**
         * @brief Etablit la traduction de `length` octets.
         *
         * Choisit a chaque pas la plus grande page que l'alignement des deux
         * adresses et la longueur restante autorisent. Sans cela, l'identity
         * mapping du premier gigaoctet consommerait 512 tables de niveau
         * inferieur — et epuiserait l'allocateur avant meme d'avoir fini.
         */
        static MemoryStatus Map(PageTableRoot root, VirtualAddress virtual_address,
                                PhysicalAddress physical_address, std::uint64_t length,
                                MemoryAttributes attributes,
                                PhysicalMemoryManager& frames) {
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (!virtual_address.IsAlignedTo(Page::SIZE) ||
                !physical_address.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }
            if (!virtual_address.IsCanonical()) {
                return lib::Err(MemoryError::InvalidAddress);
            }
            if (!IsHardwareRepresentableHere(attributes)) {
                return lib::Err(MemoryError::PermissionDenied);
            }

            std::uint64_t   remaining = AlignUp(length, Page::SIZE);
            VirtualAddress  current   = virtual_address;
            PhysicalAddress target    = physical_address;

            while (remaining > 0) {
                const unsigned level = LargestUsableLevel(current, target, remaining);

                Entry* entry = Descend(root, current, level, true, &frames);
                if (entry == nullptr) {
                    return lib::Err(MemoryError::OutOfMemory);
                }
                if (Format::IsValid(*entry)) {
                    return lib::Err(MemoryError::AlreadyMapped);
                }

                *entry = Format::MakeLeaf(target, attributes, level);

                const std::uint64_t step = SizeAt(level);
                current   += step;
                target    += step;
                remaining -= step;
            }

            Format::Barrier();
            return {};
        }

        // ====================================================================
        // SUPPRESSION
        // ====================================================================

        /**
         * @brief Supprime la traduction de `length` octets.
         *
         * Les tables intermediaires devenues vides ne sont pas recuperees : les
         * liberer exigerait un compteur d'entrees par table, et le gain — une
         * trame par tranche de deux megaoctets desormais inutilisee — ne le
         * justifie pas tant que le noyau ne detruit pas d'espaces d'adressage.
         * DestroyRoot s'en charge en bloc.
         */
        static MemoryStatus Unmap(PageTableRoot root, VirtualAddress virtual_address,
                                  std::uint64_t length) {
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (!virtual_address.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }

            std::uint64_t  remaining = AlignUp(length, Page::SIZE);
            VirtualAddress current   = virtual_address;

            while (remaining > 0) {
                unsigned level = 0;
                Entry*   entry = FindLeaf(root, current, level);

                if (entry == nullptr) {
                    // Rien a defaire ici : on avance d'une page de base.
                    const std::uint64_t step =
                        (remaining < Page::SIZE) ? remaining : Page::SIZE;
                    current   += step;
                    remaining -= step;
                    continue;
                }

                const std::uint64_t covered = SizeAt(level);

                // Un bloc qui deborde la plage demandee devrait etre coupe en
                // morceaux plus fins. Le faire silencieusement demapperait plus
                // que demande ; mieux vaut le dire.
                if (covered > remaining || !current.IsAlignedTo(covered)) {
                    return lib::Err(MemoryError::UnsupportedPageSize);
                }

                *entry = Format::EmptyEntry();
                Format::InvalidatePage(current);

                current   += covered;
                remaining -= covered;
            }

            Format::Barrier();
            return {};
        }

        // ====================================================================
        // PERMISSIONS
        // ====================================================================

        static MemoryStatus Protect(PageTableRoot root, VirtualAddress virtual_address,
                                    std::uint64_t length, MemoryAttributes attributes) {
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (!virtual_address.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }
            if (!IsHardwareRepresentableHere(attributes)) {
                return lib::Err(MemoryError::PermissionDenied);
            }

            std::uint64_t  remaining = AlignUp(length, Page::SIZE);
            VirtualAddress current   = virtual_address;

            while (remaining > 0) {
                unsigned level = 0;
                Entry*   entry = FindLeaf(root, current, level);

                if (entry == nullptr) {
                    return lib::Err(MemoryError::NotMapped);
                }

                const std::uint64_t covered = SizeAt(level);
                if (covered > remaining || !current.IsAlignedTo(covered)) {
                    return lib::Err(MemoryError::UnsupportedPageSize);
                }

                // L'adresse cible est conservee : seuls les attributs changent.
                *entry = Format::MakeLeaf(Format::AddressOf(*entry, level), attributes,
                                          level);
                Format::InvalidatePage(current);

                current   += covered;
                remaining -= covered;
            }

            Format::Barrier();
            return {};
        }

        // ====================================================================
        // INTERROGATION
        // ====================================================================

        static lib::Option<PhysicalAddress> Translate(PageTableRoot root,
                                                      VirtualAddress virtual_address) {
            unsigned     level = 0;
            const Entry* entry = FindLeafConst(root, virtual_address, level);
            if (entry == nullptr) {
                return lib::NONE;
            }

            // Un bloc couvre plus qu'une page de base : le decalage a conserver
            // est plus large que les douze bits habituels.
            const std::uint64_t mask = SizeAt(level) - 1;
            return lib::Some{PhysicalAddress{
                (Format::AddressOf(*entry, level).Value() & ~mask) |
                (virtual_address.Value() & mask)}};
        }

        static lib::Option<MemoryAttributes> Query(PageTableRoot root,
                                                   VirtualAddress virtual_address) {
            unsigned     level = 0;
            const Entry* entry = FindLeafConst(root, virtual_address, level);
            if (entry == nullptr) {
                return lib::NONE;
            }
            return lib::Some{Format::AttributesOf(*entry, level)};
        }

        // ====================================================================
        // CYCLE DE VIE
        // ====================================================================

        static MemoryResult<PageTableRoot> CreateRoot(PhysicalMemoryManager& frames) {
            const auto page = frames.AllocatePage();
            if (page.IsError()) {
                return lib::Err(page.Error());
            }

            // Une table racine dont les entrees ne seraient pas nulles
            // designerait des tables inexistantes des la premiere traduction.
            memset(TableAt(page.Value().Address()), 0, Page::SIZE);

            return lib::Ok(PageTableRoot{page.Value().Address(), 0});
        }

        /**
         * @brief Libere la racine et toutes les tables intermediaires.
         *
         * Les pages *mappees* ne sont pas liberees : elles appartiennent a
         * l'appelant, qui peut les partager avec un autre espace d'adressage.
         * Seules les tables de traduction, propriete exclusive de cet espace,
         * retournent au gestionnaire physique.
         */
        static void DestroyRoot(PageTableRoot root, PhysicalMemoryManager& frames) {
            if (root.IsNull()) {
                return;
            }
            FreeLevel(root.physical, 0, frames);
            frames.FreePage(PhysicalPage::Containing(root.physical));
        }

    private:
        /// Certaines combinaisons d'attributs n'ont pas d'encodage materiel.
        static bool IsHardwareRepresentableHere(MemoryAttributes attributes) {
            return Format::Accepts(attributes);
        }

        /// Plus grand niveau utilisable compte tenu des alignements et du reste.
        static unsigned LargestUsableLevel(VirtualAddress virtual_address,
                                           PhysicalAddress physical_address,
                                           std::uint64_t remaining) {
            for (unsigned level = 0; level < LEVELS - 1; ++level) {
                if (!Format::SupportsLeafAt(level)) {
                    continue;
                }
                const std::uint64_t size = SizeAt(level);
                if (virtual_address.IsAlignedTo(size) &&
                    physical_address.IsAlignedTo(size) && remaining >= size) {
                    return level;
                }
            }
            return LEVELS - 1;
        }

        /**
         * @brief Descend jusqu'a l'entree du niveau voulu.
         *
         * @param create Alloue les tables intermediaires manquantes.
         * @returns nullptr si une table manque et ne peut pas etre creee, ou si
         *          un bloc deja pose barre le chemin.
         */
        static Entry* Descend(PageTableRoot root, VirtualAddress address,
                              unsigned target_level, bool create,
                              PhysicalMemoryManager* frames) {
            Entry* table = TableAt(root.physical);

            for (unsigned level = 0; level < target_level; ++level) {
                Entry& entry = table[IndexAt(address, level)];

                if (!Format::IsValid(entry)) {
                    if (!create || frames == nullptr) {
                        return nullptr;
                    }

                    const auto page = frames->AllocatePage();
                    if (page.IsError()) {
                        return nullptr;
                    }

                    memset(TableAt(page.Value().Address()), 0, Page::SIZE);
                    entry = Format::MakeTable(page.Value().Address());

                } else if (Format::IsLeaf(entry, level)) {
                    // Un bloc recouvre deja cette plage. Le fractionner
                    // demanderait de recopier ses attributs sur 512 entrees ;
                    // ce n'est pas gere, et le signaler vaut mieux que de
                    // l'ecraser.
                    return nullptr;
                }

                table = TableAt(Format::AddressOf(entry, level));
            }

            return &table[IndexAt(address, target_level)];
        }

        /// Trouve la feuille couvrant l'adresse, quel que soit son niveau.
        static Entry* FindLeaf(PageTableRoot root, VirtualAddress address,
                               unsigned& level_out) {
            if (root.IsNull()) {
                return nullptr;
            }

            Entry* table = TableAt(root.physical);

            for (unsigned level = 0; level < LEVELS; ++level) {
                Entry& entry = table[IndexAt(address, level)];

                if (!Format::IsValid(entry)) {
                    return nullptr;
                }
                if (Format::IsLeaf(entry, level)) {
                    level_out = level;
                    return &entry;
                }
                if (level + 1 == LEVELS) {
                    return nullptr;
                }
                table = TableAt(Format::AddressOf(entry, level));
            }

            return nullptr;
        }

        static const Entry* FindLeafConst(PageTableRoot root, VirtualAddress address,
                                          unsigned& level_out) {
            return FindLeaf(root, address, level_out);
        }

        /// Libere recursivement les tables du niveau `level` et de ses cadets.
        static void FreeLevel(PhysicalAddress table_physical, unsigned level,
                              PhysicalMemoryManager& frames) {
            if (level + 1 >= LEVELS) {
                return;
            }

            Entry* table = TableAt(table_physical);
            for (std::size_t index = 0; index < ENTRIES; ++index) {
                Entry& entry = table[index];
                if (!Format::IsValid(entry) || Format::IsLeaf(entry, level)) {
                    continue;
                }

                const PhysicalAddress child = Format::AddressOf(entry, level);
                FreeLevel(child, level + 1, frames);
                frames.FreePage(PhysicalPage::Containing(child));
                entry = Format::EmptyEntry();
            }
        }
    };

} /* namespace kernel::memory */
