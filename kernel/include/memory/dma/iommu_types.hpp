#pragma once

/**
 * @brief Vocabulaire commun à toutes les unités de traduction des accès
 *        périphériques.
 *
 * Ce fichier ne connaît aucun matériel. Il ne porte que ce dont les quatre
 * backends ont besoin pour se parler : comment nommer un périphérique, quels
 * droits lui accorder, et comment décrire la mémoire qu'on lui rend visible.
 *
 * Il est séparé de `iommu.hpp` pour une raison pratique : l'allocateur DMA a
 * besoin de ces types sans avoir besoin du gestionnaire, et l'inverse créerait
 * un cycle d'inclusion.
 */

#include <cstddef>
#include <cstdint>

#include "memory/core/address.hpp"
#include "memory/core/page.hpp"
#include "memory/core/range.hpp"

namespace aura::kernel::memory {

    // ========================================================================
    // Droits
    // ========================================================================
    /**
     * @brief Ce qu'un périphérique a le droit de faire sur une plage.
     *
     * Deux bits, et pas d'exécution : aucune des quatre unités ciblées ne sait
     * exprimer un droit d'exécution pour un périphérique, et un contrôleur
     * DMA n'exécute rien. Ajouter la valeur « pour la symétrie » obligerait
     * chaque backend à la refuser, ce qui est pire que ne pas l'avoir.
     *
     * La valeur par défaut est `None`, et c'est délibéré : une structure de
     * droits construite sans y penser n'accorde rien.
     */
    enum class DmaPermissions : std::uint8_t {
        None      = 0,
        Read      = 1u << 0,
  ///< Le périphérique lit la mémoire.
        Write     = 1u << 1,
  ///< Le périphérique écrit la mémoire.
        ReadWrite = Read | Write,
    };

    [[nodiscard]] constexpr DmaPermissions operator|(DmaPermissions left,
                                                     DmaPermissions right) {
        return static_cast<DmaPermissions>(static_cast<std::uint8_t>(left) |
                                           static_cast<std::uint8_t>(right));
    }

    [[nodiscard]] constexpr DmaPermissions operator&(DmaPermissions left,
                                                     DmaPermissions right) {
        return static_cast<DmaPermissions>(static_cast<std::uint8_t>(left) &
                                           static_cast<std::uint8_t>(right));
    }

    [[nodiscard]] constexpr bool IsReadable(DmaPermissions permissions) {
        return (permissions & DmaPermissions::Read) != DmaPermissions::None;
    }

    [[nodiscard]] constexpr bool IsWritable(DmaPermissions permissions) {
        return (permissions & DmaPermissions::Write) != DmaPermissions::None;
    }

    // `true` si `granted` couvre au moins `wanted`.
    [[nodiscard]] constexpr bool Covers(DmaPermissions granted, DmaPermissions wanted) {
        return (granted & wanted) == wanted;
    }

    // Message lisible : "r-", "-w", "rw", "--".
    const char* Describe(DmaPermissions permissions);

    // ========================================================================
    // Sens du transfert
    // ========================================================================
    /**
     * @brief Sens du transfert, qui détermine l'entretien de cache nécessaire
     *        **et** les droits minimaux à accorder.
     *
     * Les deux vont ensemble, et c'est pour cela que le type vit ici plutôt que
     * dans l'allocateur : un tampon que le périphérique se contente de lire n'a
     * aucune raison de lui être accessible en écriture. Déduire les droits du
     * sens plutôt que de les demander séparément supprime la possibilité même
     * d'accorder plus que nécessaire par inadvertance.
     */
    enum class DmaDirection : std::uint8_t {
        // Le noyau écrit, le périphérique lit.
        ToDevice,
        // Le périphérique écrit, le noyau lit.
        FromDevice,
        // Les deux sens.
        Bidirectional,
    };

    // Droits strictement nécessaires à un transfert de ce sens.
    [[nodiscard]] constexpr DmaPermissions PermissionsFor(DmaDirection direction) {
        switch (direction) {
            case DmaDirection::ToDevice:   return DmaPermissions::Read;
            case DmaDirection::FromDevice: return DmaPermissions::Write;
            case DmaDirection::Bidirectional:
            default:
                       return DmaPermissions::ReadWrite;
        }
    }

    // ========================================================================
    // Identité d'un périphérique
    // ========================================================================
    /**
     * @brief Ce par quoi une IOMMU reconnaît l'émetteur d'un accès.
     *
     * Les quatre architectures nomment cela différemment — *Source ID* chez
     * Intel, *Device ID* chez AMD et sur RISC-V, *StreamID* chez ARM — mais
     * toutes désignent la même chose : un nombre que le matériel lit sur le bus
     * et qui sert d'index dans une table.
     *
     * Le segment est porté séparément parce qu'il ne fait partie d'aucun de ces
     * nombres : une machine à plusieurs domaines PCI peut héberger deux
     * périphériques de même BDF, sous deux unités différentes.
     */
    class DeviceStream {
    public:
        constexpr DeviceStream() = default;

        constexpr DeviceStream(std::uint16_t segment, std::uint32_t stream)
            : m_stream(stream), m_segment(segment) {}

        /**
         * @brief Construit depuis une adresse PCI.
         * 
         * Le BDF se code comme le matériel l'émet : bus sur les huit bits
         * hauts, périphérique sur cinq, fonction sur trois.
         */
        [[nodiscard]] static constexpr DeviceStream FromPci(std::uint16_t segment,
                                                            std::uint8_t bus,
                                                            std::uint8_t device,
                                                            std::uint8_t function) {
            return DeviceStream{segment,
                                static_cast<std::uint32_t>(
                                    (static_cast<std::uint32_t>(bus) << 8) |
                                    ((device & 0x1Fu) << 3) | (function & 0x07u))};
        }

        [[nodiscard]] constexpr std::uint32_t Value() const { return m_stream; }
        [[nodiscard]] constexpr std::uint16_t Segment() const { return m_segment; }

        // --- Relecture des champs PCI, pour le diagnostic ---
        [[nodiscard]] constexpr std::uint8_t Bus() const {
            return static_cast<std::uint8_t>((m_stream >> 8) & 0xFFu);
        }

        [[nodiscard]] constexpr std::uint8_t Device() const {
            return static_cast<std::uint8_t>((m_stream >> 3) & 0x1Fu);
        }

        [[nodiscard]] constexpr std::uint8_t Function() const {
            return static_cast<std::uint8_t>(m_stream & 0x07u);
        }

        [[nodiscard]] constexpr bool operator==(const DeviceStream&) const = default;

    private:
        std::uint32_t m_stream  = 0;
        std::uint16_t m_segment = 0;
    };

    // ========================================================================
    // Description d'une mémoire dispersée
    // ========================================================================
    /**
     * @brief Une suite de trames physiquement consécutives.
     *
     * C'est l'unité dont se compose un tampon fragmenté : le gestionnaire
     * physique rend rarement une seule grande plage, mais souvent quelques
     * morceaux de tailles inégales.
     */
    struct PhysicalChunk {
        PhysicalAddress physical{};
        std::uint64_t   length = 0;

        [[nodiscard]] constexpr bool IsValid() const { return length != 0; }

        [[nodiscard]] constexpr PhysicalRange Range() const {
            return PhysicalRange::FromLength(physical, length);
        }
    };

    /**
     * @brief Vue non possédante sur une liste de morceaux physiques.
     *
     * Volontairement minimale, et volontairement *non possédante* : la liste
     * appartient à l'appelant, qui la garde sur sa pile ou dans son tampon le
     * temps du mappage. Une IOMMU qui la copierait devrait l'allouer, et une
     * allocation sur le chemin d'allocation DMA est exactement le cycle que le
     * sous-système cherche à éviter.
     *
     * L'en-tête `<span>` n'existe pas dans l'environnement autonome du noyau, et
     * en écrire un complet pour ce seul usage serait disproportionné.
     */
    class ScatterList {
    public:
        constexpr ScatterList() = default;

        constexpr ScatterList(const PhysicalChunk* chunks, std::size_t count)
            : m_chunks(chunks), m_count(count) {}

        // Cas fréquent : un tampon d'un seul tenant se décrit comme une liste
        // d'un élément, sans que l'appelant ait à fabriquer un tableau.
        template <std::size_t N>
        constexpr explicit ScatterList(const PhysicalChunk (&chunks)[N])
            : m_chunks(chunks), m_count(N) {}

        [[nodiscard]] constexpr std::size_t Count() const { return m_count; }
        [[nodiscard]] constexpr bool IsEmpty() const { return m_count == 0; }

        [[nodiscard]] constexpr const PhysicalChunk& operator[](std::size_t index) const {
            return m_chunks[index];
        }

        [[nodiscard]] constexpr const PhysicalChunk* begin() const { return m_chunks; }
        [[nodiscard]] constexpr const PhysicalChunk* end() const { return m_chunks + m_count; }

        // Somme des longueurs. C'est la taille que le périphérique verra.
        [[nodiscard]] constexpr std::uint64_t TotalBytes() const {
            std::uint64_t total = 0;
            for (std::size_t index = 0; index < m_count; ++index) {
                total += m_chunks[index].length;
            }
            return total;
        }

        // `true` si chaque morceau est aligné sur `alignment`, longueur comprise.
        [[nodiscard]] constexpr bool IsAlignedTo(std::uint64_t alignment) const {
            for (std::size_t index = 0; index < m_count; ++index) {
                if (!m_chunks[index].physical.IsAlignedTo(alignment) ||
                    (m_chunks[index].length & (alignment - 1)) != 0) {
                    return false;
                }
            }
            return true;
        }

    private:
        const PhysicalChunk* m_chunks = nullptr;
        std::size_t
          m_count  = 0;
    };

    // ========================================================================
    // Fautes signalées par le matériel
    // ========================================================================
    // Nature de l'accès qui a provoqué la faute.
    enum class DmaAccess : std::uint8_t {
        Read,
        Write,
        Unknown,
    };

    // Pourquoi le matériel a refusé l'accès.
    enum class DmaFaultReason : std::uint8_t {
        // Aucune traduction pour cette adresse. Le cas nominal d'une isolation
        // qui fonctionne : le périphérique a tenté ce qu'on ne lui a pas permis.
        NotMapped,
        // Une traduction existe, mais pas ce droit-là.
        PermissionDenied,
        // Le périphérique n'est rattaché à aucun domaine.
        DeviceNotAttached,
        // Structure de traduction malformée : c'est un bogue du noyau.
        MalformedTable,
        // Le matériel n'a pas su qualifier davantage.
        Unknown,
    };

    const char* Describe(DmaAccess access);
    const char* Describe(DmaFaultReason reason);

    /**
     * @brief Une faute telle qu'elle est rapportée au noyau.
     *
     * Une faute d'IOMMU n'est **pas** une raison de paniquer. C'est au contraire
     * la preuve que l'isolation a fonctionné : un périphérique a voulu sortir de
     * son domaine et en a été empêché. Le noyau la journalise et poursuit.
     */
    struct DmaFault {
        DeviceStream   device{};
        DeviceAddress  address{};
        DmaAccess
      access = DmaAccess::Unknown;
        DmaFaultReason reason = DmaFaultReason::Unknown;
    };

}
 // namespace aura::kernel::memory