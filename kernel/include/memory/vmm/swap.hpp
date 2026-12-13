#pragma once

/**
 * @brief Abstraction du périphérique d'échange.
 *
 * ## Ce que c'est, et ce que ce n'est pas
 * Évincer une page, c'est en recopier le contenu ailleurs, retirer sa
 * traduction, et rendre la trame au gestionnaire physique. La page reste
 * *déclarée* — sa VMA existe toujours — mais n'est plus *présente*. La
 * prochaine référence faute, et le gestionnaire de fautes la fait revenir.
 *
 * Le VMM n'a donc pas besoin de savoir ce qu'est un disque : il lui suffit d'un
 * objet capable de prendre une page et de rendre un jeton, puis de restituer la
 * page contre ce jeton. C'est tout le contrat ci-dessous.
 *
 * ## Pourquoi un Concept et non une classe de base
 * Même raison qu'ailleurs dans ce sous-système : le backend est connu à la
 * compilation, et une table virtuelle sur le chemin d'une faute de page ne
 * paierait rien. `NoSwap` est vide, et un espace d'adressage qui l'emploie ne
 * porte pas un octet de plus qu'avant l'existence de ce fichier.
 */

#include <cstddef>
#include <cstdint>

#include "memory/core/memory_error.hpp"
#include "memory/core/page.hpp"

namespace aura::kernel::memory {

    /**
     * @brief Jeton désignant une page rangée sur le périphérique d'échange.
     *
     * Sa valeur n'a de sens que pour le backend qui l'a émise. Le VMM ne fait
     * que la conserver et la lui rendre.
     */
    class SwapSlot {
    public:
        static constexpr std::uint64_t INVALID = ~0ull;

        constexpr SwapSlot() = default;
        constexpr explicit SwapSlot(std::uint64_t value) : m_value(value) {}

        [[nodiscard]] constexpr std::uint64_t Value() const { return m_value; }
        [[nodiscard]] constexpr bool IsValid() const { return m_value != INVALID; }

        friend constexpr bool operator==(SwapSlot left, SwapSlot right) {
            return left.m_value == right.m_value;
        }

    private:
        std::uint64_t m_value = INVALID;
    };

    /**
     * @brief Ce qu'un périphérique d'échange doit savoir faire.
     *
     * Les deux opérations manipulent exactement une page de `Page::SIZE` octets.
     * `Store` en prend une copie et rend un jeton ; `Load` restitue le contenu
     * dans la page fournie ; `Discard` abandonne un jeton dont on n'a plus
     * l'usage — page rendue, ou zone détruite.
     */
    template <typename T>
    concept SwapBackend = requires(T& backend, const void* source, void* destination,
                                   SwapSlot slot) {
        { backend.Store(source) } -> std::same_as<MemoryResult<SwapSlot>>;
        { backend.Load(slot, destination) } -> std::same_as<MemoryStatus>;
        { backend.Discard(slot) } -> std::same_as<void>;
    };

    /**
     * @brief Le backend par défaut : aucun échange possible.
     *
     * AuraOS n'a ni pilote de bloc ni système de fichiers ; il n'y a donc
     * aujourd'hui nulle part où écrire une page évincée. Plutôt que de faire
     * comme si, ce backend refuse franchement, et l'espace d'adressage rapporte
     * `NotSupported` à qui tente d'évincer.
     *
     * La classe est vide : elle ne coûte rien à l'espace qui la porte.
     */
    class NoSwap {
    public:
        [[nodiscard]] MemoryResult<SwapSlot> Store(const void*) {
            return lib::Err(MemoryError::NotSupported);
        }

        [[nodiscard]] MemoryStatus Load(SwapSlot, void*) {
            return lib::Err(MemoryError::NotSupported);
        }

        void Discard(SwapSlot) {}
    };

    static_assert(SwapBackend<NoSwap>, "NoSwap doit satisfaire le contrat qu'il incarne");

} /* namespace aura::kernel::memory */