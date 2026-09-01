#pragma once

/**
 * @brief Emprunts non proprietaires, inspires de `&T` et `&mut T` de Rust.
 *
 * ## Ce qu'ils apportent par rapport a `const T&` et `T&`
 *
 * Une reference C++ ordinaire ne dit rien de la duree de vie de ce qu'elle
 * designe, et se lie volontiers à un temporaire :
 *
 * @code
 * const Config& mauvais = FabriqueConfig();  // le temporaire meurt aussitot
 * @endcode
 *
 * Ref<T> refuse cette construction à la compilation. Dans un noyau, ou une
 * reference pendante ne produit pas un plantage franc mais une corruption
 * silencieuse decouverte bien plus tard, la distinction vaut son cout — qui est
 * nul : les deux types se reduisent à un pointeur.
 *
 * ## Ce qu'ils n'apportent pas
 *
 * Il n'y a pas de verification d'emprunt : rien n'empeche deux RefMut vers le
 * meme objet. C++ n'a pas de quoi l'exprimer. Ces types documentent une
 * intention et suppriment une classe d'erreurs, ils ne remplacent pas le
 * verificateur d'emprunts de Rust.
 */

#include <type_traits>
#include <utility>

namespace kernel::lib {

    /**
     * @brief Emprunt en lecture seule.
     *
     * Invariants : ne possede rien, ne libere jamais, et ne peut pas designer un
     * temporaire. La duree de vie de l'objet emprunte doit englober celle du Ref,
     * ce qui reste à la charge de l'appelant.
     */
    template <typename T>
    class Ref {
        static_assert(!std::is_pointer_v<T>,
                      "Ref<T*> est ambigu : employer Ref<T> sur la valeur pointee.");
        static_assert(!std::is_reference_v<T>,
                      "Ref<T&> est redondant : employer Ref<T>.");

    public:
        /// Construit depuis une lvalue.
        constexpr Ref(const T& resource) noexcept : m_pointer(&resource) {}

        /// Interdit l'emprunt d'un temporaire, qui serait pendant des la fin de
        /// l'expression.
        Ref(const T&&) = delete;

        constexpr Ref(const Ref&) noexcept            = default;
        constexpr Ref& operator=(const Ref&) noexcept = default;

        [[nodiscard]] constexpr const T* Get() const noexcept { return m_pointer; }
        [[nodiscard]] constexpr const T& operator*() const noexcept { return *m_pointer; }
        [[nodiscard]] constexpr const T* operator->() const noexcept { return m_pointer; }

        /// Conversion implicite, pour rester utilisable avec les API existantes.
        [[nodiscard]] constexpr operator const T&() const noexcept { return *m_pointer; }

        /// `true` si les deux emprunts designent le meme objet.
        [[nodiscard]] constexpr bool SameObject(const Ref& other) const noexcept {
            return m_pointer == other.m_pointer;
        }

        // Les comparaisons portent sur la *valeur* et non sur l'adresse : c'est
        // le comportement attendu d'une reference. Voir SameObject pour l'autre.
        [[nodiscard]] constexpr bool operator==(const Ref& other) const {
            return *m_pointer == *other.m_pointer;
        }

        [[nodiscard]] constexpr bool operator==(const T& other) const {
            return *m_pointer == other;
        }

    private:
        const T* m_pointer;
    };

    /**
     * @brief Emprunt en lecture et ecriture.
     *
     * Le constructeur est `explicit` : convertir implicitement une variable en
     * emprunt mutable masquerait le fait qu'on autorise sa modification.
     */
    template <typename T>
    class RefMut {
        static_assert(!std::is_const_v<T>,
                      "RefMut<const T> n'a pas de sens : employer Ref<T>.");
        static_assert(!std::is_pointer_v<T>,
                      "RefMut<T*> est ambigu : employer RefMut<T> sur la valeur pointee.");
        static_assert(!std::is_reference_v<T>,
                      "RefMut<T&> est redondant : employer RefMut<T>.");

    public:
        constexpr explicit RefMut(T& resource) noexcept : m_pointer(&resource) {}

        RefMut(T&&) = delete;

        constexpr RefMut(const RefMut&) noexcept            = default;
        constexpr RefMut& operator=(const RefMut&) noexcept = default;

        [[nodiscard]] constexpr T* Get() const noexcept { return m_pointer; }
        [[nodiscard]] constexpr T& operator*() const noexcept { return *m_pointer; }
        [[nodiscard]] constexpr T* operator->() const noexcept { return m_pointer; }

        [[nodiscard]] constexpr operator T&() const noexcept { return *m_pointer; }

        /// Degradation vers un emprunt en lecture seule.
        [[nodiscard]] constexpr operator Ref<T>() const noexcept { return Ref<T>(*m_pointer); }

        [[nodiscard]] constexpr bool SameObject(const RefMut& other) const noexcept {
            return m_pointer == other.m_pointer;
        }

        /// Remplace la valeur designee et renvoie l'ancienne.
        [[nodiscard]] T Replace(T replacement) const {
            T previous = std::move(*m_pointer);
            *m_pointer = std::move(replacement);
            return previous;
        }

        /// Echange la valeur designee avec `other`.
        void Swap(T& other) const {
            std::swap(*m_pointer, other);
        }

        [[nodiscard]] constexpr bool operator==(const RefMut& other) const {
            return *m_pointer == *other.m_pointer;
        }

    private:
        T* m_pointer;
    };

    /// Fabriques a deduction de type.
    template <typename T>
    [[nodiscard]] constexpr Ref<T> MakeRef(const T& value) noexcept {
        return Ref<T>(value);
    }

    template <typename T>
    [[nodiscard]] constexpr RefMut<T> MakeRefMut(T& value) noexcept {
        return RefMut<T>(value);
    }

} /* namespace kernel::lib */
