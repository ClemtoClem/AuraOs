#pragma once

/**
 * @brief Parcours générique d'une table de traduction multi-niveaux.
 *
 * ## Ce que les trois architectures partagent
 * Beaucoup plus qu'il n'y paraît. Toutes trois découpent l'adresse virtuelle en
 * tranches de neuf bits, chacune indexant une table de 512 entrées de huit
 * octets ; toutes trois autorisent une entrée à désigner soit la table du
 * niveau inférieur, soit directement un bloc de mémoire ; toutes trois placent
 * l'adresse physique dans les bits hauts de l'entrée.
 *
 * Ce qui diffère tient entièrement dans l'encodage d'une entrée : quel bit
 * marque la validité, quel bit distingue un bloc d'une table, où se logent les
 * permissions, comment se code le type de mémoire.
 *
 * Ce fichier contient donc la logique — descente, création des tables
 * intermédiaires, choix de la plus grande taille de page utilisable, parcours de
 * plages — et la délègue à un `Format` pour tout ce qui touche aux bits. Trois
 * descripteurs de format d'une centaine de lignes suffisent alors à couvrir les
 * trois architectures, et une quatrième ne demanderait rien de plus.
 *
 * ## Numérotation des niveaux
 * Le niveau 0 est la racine, le niveau LEVELS-1 celui des pages de base. Une
 * entrée du niveau L couvre 2^(12 + 9
 * (LEVELS - 1 - L)) octets.
 */

#include <cstdint>

#include "kernel/memory.hpp"
#include "lib/option.hpp"
#include "memory/core/memory_attributes.hpp"
#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"
#include "memory/pma/zone.hpp"
#include "memory/vmm/page_table.hpp"

namespace aura::kernel::memory {

    namespace detail {

        // Deux familles de traduction partagent cette logique, et elles ne
        // manipulent pas les mêmes types. Celle du processeur traduit des
        // VirtualAddress selon des MemoryAttributes ; celle d'une IOMMU traduit
        // des DeviceAddress selon des DmaPermissions — qui n'ont ni exécution,
        // ni privilège, ni portée globale.
        //
        // Un Format qui ne déclare rien garde les types du processeur : aucun
        // des trois backends d'architecture n'a donc à changer.
        template <typename Format>
        struct WalkerAddress { using Type = VirtualAddress; };

        template <typename Format>
            requires requires { typename Format::Address; }
        struct WalkerAddress<Format> { using Type = typename Format::Address; };

        template <typename Format>
        struct WalkerAttributes { using Type = MemoryAttributes; };

        template <typename Format>
            requires requires { typename Format::Attributes; }
        struct WalkerAttributes<Format> { using Type = typename Format::Attributes; };

    } /* namespace detail */

    /**
     * @brief Logique de parcours, paramétrée par l'encodage des entrées.
     *
     * `Format` doit fournir : le type Entry, la constante LEVELS, et de quoi
     * lire et fabriquer une entrée. Voir arch/<arch>/paging.hpp.
     *
     * Il peut en outre déclarer `Address` et `Attributes` pour traduire autre
     * chose que des adresses virtuelles du processeur, et `IsAddressValid` pour
     * remplacer le contrôle de forme canonique — qui n'a de sens que pour
     * celui-ci. Voir le format de second niveau d'Intel VT-d.
     */
    template <typename Format>
    class PageTableWalker {
    public:
        using Entry      = typename Format::Entry;
        using Address    = typename detail::WalkerAddress<Format>::Type;
        using Attributes = typename detail::WalkerAttributes<Format>::Type;

        static constexpr unsigned LEVELS     = Format::LEVELS;
        static constexpr unsigned INDEX_BITS = 9;
        static constexpr std::size_t ENTRIES = std::size_t{1} << INDEX_BITS;

        // Décalage de l'adresse couverte par une entrée de ce niveau.
        static constexpr unsigned ShiftAt(unsigned level) {
            return Page::SHIFT + INDEX_BITS * (LEVELS - 1 - level);
        }

        // Nombre d'octets couverts par une entrée de ce niveau.
        static constexpr std::uint64_t SizeAt(unsigned level) {
            return std::uint64_t{1} << ShiftAt(level);
        }

        // Index de l'entrée de ce niveau pour une adresse donnée.
        static constexpr std::size_t IndexAt(Address address, unsigned level) {
            return static_cast<std::size_t>((address.Value() >> ShiftAt(level)) &
                                            (ENTRIES - 1));
        }

        // Niveau dont les entrées couvrent exactement cette taille de page.
        // Non `constexpr` : Option porte un destructeur, et n'est donc pas un
        // type littéral.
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
         * @brief Établit la traduction de `length` octets.
         * 
         * Choisit à chaque pas la plus grande page que l'alignement des deux
         * adresses et la longueur restante autorisent. Sans cela, l'identity
         * mapping du premier gigaoctet consommerait 512 tables de niveau
         * inférieur — et épuiserait l'allocateur avant même d'avoir fini.
         */
        static MemoryStatus Map(PageTableRoot root, Address virtual_address,
                                PhysicalAddress physical_address, std::uint64_t length,
                                Attributes attributes,
                                PhysicalMemoryManager& frames) {
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (!virtual_address.IsAlignedTo(Page::SIZE) ||
                !physical_address.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }
            if (!AddressIsValid(virtual_address)) {
                return lib::Err(MemoryError::InvalidAddress);
            }
            if (!IsHardwareRepresentableHere(attributes)) {
                return lib::Err(MemoryError::PermissionDenied);
            }

            std::uint64_t   remaining = AlignUp(length, Page::SIZE);
            Address
         current   = virtual_address;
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
                // Une ancienne traduction (souvent une grande page identite)
                // peut encore etre cachee dans le TLB. Sans cette invalidation,
                // les ecritures vers un MMIO recemment mappe partent vers la
                // memoire physique ordinaire et l'ecran reste fige.
                Format::InvalidatePage(current);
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
         * Les tables intermédiaires devenues vides ne sont pas récupérées : les
         * libérer exigerait un compteur d'entrées par table, et le gain — une
         * trame par tranche de deux mégaoctets désormais inutilisée — ne le
         * justifie pas tant que le noyau ne détruit pas d'espaces d'adressage.
         * DestroyRoot s'en charge en bloc.
         */
        static MemoryStatus Unmap(PageTableRoot root, Address virtual_address,
                                  std::uint64_t length) {
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (!virtual_address.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }

            std::uint64_t remaining = AlignUp(length, Page::SIZE);
            Address
       current   = virtual_address;

            while (remaining > 0) {
                unsigned level = 0;
                Entry*   entry = FindLeaf(root, current, level);

                if (entry == nullptr) {
                    // Rien à défaire ici : on avance d'une page de base.
                    const std::uint64_t step =
                        (remaining < Page::SIZE) ? remaining : Page::SIZE;
                    current   += step;
                    remaining -= step;
                    continue;
                }

                const std::uint64_t covered = SizeAt(level);

                // Un bloc qui déborde la plage demandée devrait être coupé en
                // morceaux plus fins. Le faire silencieusement démapperait plus
                // que demandé ; mieux vaut le dire.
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

        static MemoryStatus Protect(PageTableRoot root, Address virtual_address,
                                    std::uint64_t length, Attributes attributes) {
            if (root.IsNull()) {
                return lib::Err(MemoryError::InvalidState);
            }
            if (!virtual_address.IsAlignedTo(Page::SIZE)) {
                return lib::Err(MemoryError::InvalidAlignment);
            }
            if (!IsHardwareRepresentableHere(attributes)) {
                return lib::Err(MemoryError::PermissionDenied);
            }

            std::uint64_t remaining = AlignUp(length, Page::SIZE);
            Address
       current   = virtual_address;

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

                // L'adresse cible est conservée : seuls les attributs changent.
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
                                                      Address virtual_address) {
            unsigned
     level = 0;
            const Entry* entry = FindLeafConst(root, virtual_address, level);
            if (entry == nullptr) {
                return lib::NONE;
            }

            // Un bloc couvre plus qu'une page de base : le décalage à conserver
            // est plus large que les douze bits habituels.
            const std::uint64_t mask = SizeAt(level) - 1;
            return lib::Some{PhysicalAddress{
                (Format::AddressOf(*entry, level).Value() & ~mask) |
                (virtual_address.Value() & mask)}};
        }

        static lib::Option<Attributes> Query(PageTableRoot root,
                                             Address virtual_address) {
            unsigned
     level = 0;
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

            // Une table racine dont les entrées ne seraient pas nulles
            // désignerait des tables inexistantes dès la première traduction.
            memset(TableAt(page.Value().Address()), 0, Page::SIZE);
            return lib::Ok(PageTableRoot{page.Value().Address(), 0});
        }

        /**
         * @brief Libère la racine et toutes les tables intermédiaires.
         * 
         * Les pages mappées ne sont pas libérées : elles appartiennent à
         * l'appelant, qui peut les partager avec un autre espace d'adressage.
         * Seules les tables de traduction, propriété exclusive de cet espace,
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
        // Certaines combinaisons d'attributs n'ont pas d'encodage matériel.
        static bool IsHardwareRepresentableHere(Attributes attributes) {
            return Format::Accepts(attributes);
        }

        /**
         * @brief Entrée désignant la table du niveau inférieur.
         * 
         * Certains formats ont besoin de savoir **quel** niveau la table
         * désignée occupe : AMD inscrit ce numéro dans l'entrée elle-même, et
         * une entrée qui le porterait faux ferait descendre le matériel dans la
         * mauvaise table. Les formats qui n'en ont pas besoin gardent la forme à
         * un seul argument.
         */
        static Entry MakeTableEntry(PhysicalAddress physical, unsigned level) {
            if constexpr (requires { Format::MakeTable(physical, level); }) {
                return Format::MakeTable(physical, level);
            } else {
                return Format::MakeTable(physical);
            }
        }

        /**
         * @brief L'adresse est-elle représentable dans cet espace ?
         * 
         * Pour le processeur, c'est la forme canonique : ses bits hauts doivent
         * recopier le bit de signe, et une adresse qui y manque ne provoque pas
         * une faute de page mais une exception distincte. Une IOMMU n'a aucune
         * exigence de ce genre — son espace commence à zéro et finit à la
         * largeur qu'elle annonce — d'où ce point d'extension.
         */
        static bool AddressIsValid(Address address) {
            if constexpr (requires { Format::IsAddressValid(address); }) {
                return Format::IsAddressValid(address);
            } else {
                return address.IsCanonical();
            }
        }

        // Plus grand niveau utilisable compte tenu des alignements et du reste.
        static unsigned LargestUsableLevel(Address virtual_address,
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
         * @brief Descend jusqu'à l'entrée du niveau voulu.
         * 
         * @param create Alloue les tables intermédiaires manquantes.
         * @returns nullptr si une table manque et ne peut pas être créée, ou si
         *          un bloc déjà posé barre le chemin.
         */
        static Entry* Descend(PageTableRoot root, Address address,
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
                    entry = MakeTableEntry(page.Value().Address(), level);

                } else if (Format::IsLeaf(entry, level)) {
                    // Un bloc recouvre déjà cette plage. Le fractionner
                    // demanderait de recopier ses attributs sur 512 entrées ;
                    // ce n'est pas géré, et le signaler vaut mieux que de
                    // l'écraser.
                    return nullptr;
                }

                table = TableAt(Format::AddressOf(entry, level));
            }

            return &table[IndexAt(address, target_level)];
        }

        // Trouve la feuille couvrant l'adresse, quel que soit son niveau.
        static Entry* FindLeaf(PageTableRoot root, Address address,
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

        static const Entry* FindLeafConst(PageTableRoot root, Address address,
                                          unsigned& level_out) {
            return FindLeaf(root, address, level_out);
        }

        // Libère récursivement les tables du niveau `level` et de ses cadets.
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

} /* namespace aura::kernel::memory */