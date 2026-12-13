#pragma once

/**
 * @file span.hpp
 * @brief Span<T> — une vue bornée sur une suite d'objets contigus.
 *
 * ## Pourquoi il manquait
 * `Ref<T>` désigne **un** objet, et `RefMut<std::uint8_t[]>` ne compile pas :
 * l'instanciation échoue sur « function returning an array ». `lib::Buffer`
 * possède son stockage, il ne regarde pas celui d'autrui. Or c'est exactement ce
 * que demande un périphérique de bloc : « écris ces 4096 octets, qui ne
 * t'appartiennent pas ». Un pointeur nu et une longueur séparés font l'affaire,
 * jusqu'au jour où quelqu'un passe la longueur d'un autre tampon.
 *
 * ## Ce qu'il garantit
 * - Le pointeur et la longueur voyagent ensemble, et ne se séparent pas.
 * - Tout accès indexé est vérifié, comme dans `Vector` : un débordement arrête
 *   le noyau là où il a lieu, pas trois fonctions plus loin.
 * - `Span<T>` se convertit implicitement en `Span<const T>`, jamais l'inverse.
 *
 * ## Ce qu'il ne garantit pas
 * La durée de vie. Comme `StringView`, la vue ne possède rien : c'est à
 * l'appelant de garantir que la mémoire survit à la vue.
 */

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "lib/contract.hpp"

namespace aura::kernel::lib {

    template <typename T>
    class Span {
        static_assert(!std::is_reference_v<T>, "Span<T&> n'a pas de sens : employer Span<T>.");

    public:
        using ElementType = T;

        constexpr Span() = default;

        constexpr Span(T* data, std::size_t size) : m_data(data), m_size(size) {
            KERNEL_REQUIRE(data != nullptr || size == 0, "Span : pointeur nul de taille non nulle");
        }

        /// Depuis un tableau C : la taille est celle du type, jamais devinée.
        template <std::size_t N>
        constexpr Span(T (&array)[N]) : m_data(array), m_size(N) {}

        /// `Span<T>` vers `Span<const T>` — l'ajout de `const` est le seul sens permis.
        template <typename U>
            requires(std::is_same_v<const U, T> && !std::is_same_v<U, T>)
        constexpr Span(Span<U> other) : m_data(other.Data()), m_size(other.Size()) {}

        [[nodiscard]] constexpr T*          Data() const { return m_data; }
        [[nodiscard]] constexpr std::size_t Size() const { return m_size; }
        [[nodiscard]] constexpr std::size_t SizeBytes() const { return m_size * sizeof(T); }
        [[nodiscard]] constexpr bool        IsEmpty() const { return m_size == 0; }

        [[nodiscard]] constexpr T& operator[](std::size_t index) const {
            KERNEL_REQUIRE(index < m_size, "Span : index hors bornes");
            return m_data[index];
        }

        /// Les `count` premiers éléments.
        [[nodiscard]] constexpr Span First(std::size_t count) const {
            KERNEL_REQUIRE(count <= m_size, "Span::First : au-delà de la fin");
            return Span{m_data, count};
        }

        /// `count` éléments à partir de `offset`.
        [[nodiscard]] constexpr Span Subspan(std::size_t offset, std::size_t count) const {
            // Deux comparaisons plutôt qu'une somme : `offset + count` peut
            // déborder et passer le test qu'il était censé échouer.
            KERNEL_REQUIRE(offset <= m_size && count <= m_size - offset,
                           "Span::Subspan : au-delà de la fin");
            return Span{m_data + offset, count};
        }

        /// Tout ce qui suit `offset`.
        [[nodiscard]] constexpr Span Subspan(std::size_t offset) const {
            KERNEL_REQUIRE(offset <= m_size, "Span::Subspan : au-delà de la fin");
            return Span{m_data + offset, m_size - offset};
        }

        [[nodiscard]] constexpr T* begin() const { return m_data; }
        [[nodiscard]] constexpr T* end() const { return m_data + m_size; }

    private:
        T*          m_data = nullptr;
        std::size_t m_size = 0;
    };

    template <typename T, std::size_t N>
    Span(T (&)[N]) -> Span<T>;

    /// Les octets d'une vue, en lecture.
    template <typename T>
    [[nodiscard]] Span<const std::uint8_t> AsBytes(Span<T> span) {
        return Span<const std::uint8_t>{reinterpret_cast<const std::uint8_t*>(span.Data()),
                                        span.SizeBytes()};
    }

    /// Les octets d'une vue, en écriture. Refusé à la compilation sur `Span<const T>`.
    template <typename T>
        requires(!std::is_const_v<T>)
    [[nodiscard]] Span<std::uint8_t> AsWritableBytes(Span<T> span) {
        return Span<std::uint8_t>{reinterpret_cast<std::uint8_t*>(span.Data()),
                                  span.SizeBytes()};
    }

} // namespace aura::kernel::lib
