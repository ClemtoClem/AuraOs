#pragma once

/**
 * @brief Option<T> — une valeur, ou rien, sans pointeur nul.
 *
 * ## Pourquoi
 *
 * Un noyau renvoie constamment « une valeur ou rien » : la trame trouvee, la
 * VMA contenant une adresse, l'entree de table presente. L'idiome habituel — un
 * pointeur eventuellement nul, ou un booleen accompagne d'un parametre de
 * sortie — a deux defauts : rien n'oblige l'appelant a verifier, et le cas vide
 * n'est pas representable pour un type qui n'est pas un pointeur.
 *
 * Option<T> rend l'absence explicite dans le type. L'appelant ne peut pas
 * atteindre la valeur sans avoir traverse IsSome(), Match() ou UnwrapOr().
 *
 * ## Adaptation au noyau
 *
 * L'implementation de reference leve BadOptionAccess sur acces invalide. Le
 * noyau etant compile en -fno-exceptions, un tel acces devient une rupture de
 * contrat : il interrompt le noyau au lieu de renvoyer une valeur inventee.
 * C'est le comportement le plus sur — lire un union inactif corromprait
 * silencieusement l'appelant.
 *
 * @code
 * Option<PhysicalPage> page = allocator.Allocate();
 * if (page.IsNone()) {
 *     return Err(MemoryError::OutOfMemory);
 * }
 * Use(*page);
 * @endcode
 */

#include <functional>
#include <new>
#include <type_traits>
#include <utility>

#include "lib/contract.hpp"

namespace aura::kernel::lib {

    // Declarations anticipees : Option et Result se convertissent l'un en
    // l'autre, mais aucun des deux n'a besoin de la definition complete de
    // l'autre pour etre declare.
    template <typename T, typename E> class Result;
    template <typename T> struct Ok;
    template <typename E> struct Err;

    // ------------------------------------------------------------------------
    // NONE et Some
    // ------------------------------------------------------------------------

    /// Marqueur d'absence de valeur.
    struct NoneType {
        constexpr NoneType() noexcept = default;
    };

    inline constexpr NoneType NONE{};

    /// Enveloppe une valeur presente. Sert a distinguer Option(valeur) d'un
    /// Option construit par copie depuis un autre Option.
    template <typename T>
    struct Some {
        T value;

        constexpr explicit Some(T initial) : value(std::move(initial)) {}

        template <typename... Arguments>
        constexpr explicit Some(std::in_place_t, Arguments&&... arguments)
            : value(std::forward<Arguments>(arguments)...) {}
    };

    template <typename T> Some(T) -> Some<T>;

    // ------------------------------------------------------------------------
    // Option<T>
    // ------------------------------------------------------------------------

    template <typename T>
    class Option {
        static_assert(!std::is_reference_v<T>,
                      "Option<T&> est interdit : employer Option<Ref<T>>.");

        // Union anonyme : la valeur n'est construite que dans l'etat Some, ce qui
        // permet d'accueillir un T sans constructeur par defaut et n'occupe
        // jamais plus que sizeof(T) plus un booleen.
        union {
            T    m_value;
            char m_empty;
        };
        bool m_is_some;

    public:
        using ValueType = T;

        // --- Construction ---

        constexpr Option() noexcept : m_empty{}, m_is_some(false) {}
        constexpr Option(NoneType) noexcept : m_empty{}, m_is_some(false) {}

        constexpr Option(Some<T> some)
            : m_value(std::move(some.value)), m_is_some(true) {}

        template <typename... Arguments>
        constexpr explicit Option(std::in_place_t, Arguments&&... arguments)
            : m_value(std::forward<Arguments>(arguments)...), m_is_some(true) {}

        ~Option() { Clear(); }

        Option(const Option& other) : m_empty{}, m_is_some(false) {
            if (other.m_is_some) {
                Construct(other.m_value);
            }
        }

        Option(Option&& other) : m_empty{}, m_is_some(false) {
            if (other.m_is_some) {
                Construct(std::move(other.m_value));
            }
        }

        Option& operator=(const Option& other) {
            if (this == &other) {
                return *this;
            }
            // Les quatre combinaisons sont ecrites separement : factoriser
            // obligerait a nommer other.m_value meme quand il est inactif, ce
            // que le langage n'autorise pas.
            if (!other.m_is_some) {
                Clear();
            } else if (m_is_some) {
                m_value = other.m_value;
            } else {
                Construct(other.m_value);
            }
            return *this;
        }

        Option& operator=(Option&& other) {
            if (this == &other) {
                return *this;
            }
            if (!other.m_is_some) {
                Clear();
            } else if (m_is_some) {
                m_value = std::move(other.m_value);
            } else {
                Construct(std::move(other.m_value));
            }
            return *this;
        }

        Option& operator=(NoneType) {
            Clear();
            return *this;
        }

        Option& operator=(Some<T> some) {
            if (m_is_some) {
                m_value = std::move(some.value);
            } else {
                Construct(std::move(some.value));
            }
            return *this;
        }

        // --- Inspection ---

        [[nodiscard]] constexpr bool IsSome() const noexcept { return m_is_some; }
        [[nodiscard]] constexpr bool IsNone() const noexcept { return !m_is_some; }
        [[nodiscard]] explicit constexpr operator bool() const noexcept { return m_is_some; }

        /// `true` si une valeur est presente et satisfait le predicat.
        template <typename Predicate>
        [[nodiscard]] bool IsSomeAnd(Predicate&& predicate) const {
            return m_is_some && std::invoke(std::forward<Predicate>(predicate), m_value);
        }

        // --- Acces ---
        //
        // Tous les acces directs verifient la presence : un union inactif lu par
        // megarde corromprait l'appelant sans le moindre signe.

        [[nodiscard]] const T& Value() const {
            KERNEL_REQUIRE(m_is_some, "Option::Value sur un NONE");
            return m_value;
        }

        [[nodiscard]] T& Value() {
            KERNEL_REQUIRE(m_is_some, "Option::Value sur un NONE");
            return m_value;
        }

        [[nodiscard]] const T& operator*() const { return Value(); }
        [[nodiscard]] T&       operator*() { return Value(); }
        [[nodiscard]] const T* operator->() const { return &Value(); }
        [[nodiscard]] T*       operator->() { return &Value(); }

        /// Acces sans verification. Reserve aux chemins ou la presence vient
        /// d'etre etablie et ou le cout du test compte réellement.
        [[nodiscard]] const T& ValueUnchecked() const noexcept { return m_value; }
        [[nodiscard]] T&       ValueUnchecked() noexcept { return m_value; }

        // --- Extraction ---

        [[nodiscard]] T Unwrap() const& {
            KERNEL_REQUIRE(m_is_some, "Option::Unwrap sur un NONE");
            return m_value;
        }

        /// Extrait la valeur et laisse l'Option vide.
        [[nodiscard]] T Unwrap() && {
            KERNEL_REQUIRE(m_is_some, "Option::Unwrap sur un NONE");
            T extracted = std::move(m_value);
            Clear();
            return extracted;
        }

        [[nodiscard]] T UnwrapOr(T fallback) const& {
            return m_is_some ? m_value : std::move(fallback);
        }

        [[nodiscard]] T UnwrapOr(T fallback) && {
            return m_is_some ? std::move(m_value) : std::move(fallback);
        }

        template <typename Function>
        [[nodiscard]] T UnwrapOrElse(Function&& function) const& {
            return m_is_some ? m_value : std::invoke(std::forward<Function>(function));
        }

        template <typename Function>
        [[nodiscard]] T UnwrapOrElse(Function&& function) && {
            return m_is_some ? std::move(m_value)
                             : std::invoke(std::forward<Function>(function));
        }

        /// Extrait la valeur et laisse l'Option vide, sans exiger sa presence.
        [[nodiscard]] Option Take() {
            Option taken = std::move(*this);
            Clear();
            return taken;
        }

        /// Remplace la valeur et renvoie l'ancienne.
        [[nodiscard]] Option Replace(T replacement) {
            Option previous = std::move(*this);
            Clear();
            Construct(std::move(replacement));
            return previous;
        }

        // --- Filtrage par motif ---

        template <typename OnSome, typename OnNone>
        [[nodiscard]] auto Match(OnSome&& on_some, OnNone&& on_none) const& {
            return m_is_some ? std::invoke(std::forward<OnSome>(on_some), m_value)
                             : std::invoke(std::forward<OnNone>(on_none));
        }

        template <typename OnSome, typename OnNone>
        [[nodiscard]] auto Match(OnSome&& on_some, OnNone&& on_none) && {
            return m_is_some
                       ? std::invoke(std::forward<OnSome>(on_some), std::move(m_value))
                       : std::invoke(std::forward<OnNone>(on_none));
        }

        // --- Transformations ---

        /// Applique `function` à la valeur presente ; propage NONE sinon.
        template <typename Function>
        [[nodiscard]] auto Map(Function&& function) const&
            -> Option<std::invoke_result_t<Function, const T&>> {
            using Mapped = std::invoke_result_t<Function, const T&>;
            if (m_is_some) {
                return Option<Mapped>(
                    Some<Mapped>(std::invoke(std::forward<Function>(function), m_value)));
            }
            return NONE;
        }

        template <typename Function>
        [[nodiscard]] auto Map(Function&& function) &&
            -> Option<std::invoke_result_t<Function, T&&>> {
            using Mapped = std::invoke_result_t<Function, T&&>;
            if (m_is_some) {
                return Option<Mapped>(Some<Mapped>(
                    std::invoke(std::forward<Function>(function), std::move(m_value))));
            }
            return NONE;
        }

        /// Comme Map, mais pour une fonction qui renvoie deja un Option.
        template <typename Function>
        [[nodiscard]] auto AndThen(Function&& function) const&
            -> std::invoke_result_t<Function, const T&> {
            if (m_is_some) {
                return std::invoke(std::forward<Function>(function), m_value);
            }
            return NONE;
        }

        template <typename Function>
        [[nodiscard]] auto AndThen(Function&& function) &&
            -> std::invoke_result_t<Function, T&&> {
            if (m_is_some) {
                return std::invoke(std::forward<Function>(function), std::move(m_value));
            }
            return NONE;
        }

        /// Renvoie cet Option s'il porte une valeur, sinon celui que produit `function`.
        template <typename Function>
        [[nodiscard]] Option OrElse(Function&& function) const& {
            return m_is_some ? *this : std::invoke(std::forward<Function>(function));
        }

        /// Conserve la valeur seulement si elle satisfait le predicat.
        template <typename Predicate>
        [[nodiscard]] Option Filter(Predicate&& predicate) const& {
            if (m_is_some && std::invoke(std::forward<Predicate>(predicate), m_value)) {
                return *this;
            }
            return NONE;
        }

        // --- Conversion vers Result ---

        /// Some(v) devient Ok(v) ; NONE devient Err(error).
        template <typename E>
        [[nodiscard]] Result<T, E> OkOr(E error) const&;

        /// Comme OkOr, mais l'erreur n'est construite que si elle est necessaire.
        template <typename E, typename Function>
        [[nodiscard]] Result<T, E> OkOrElse(Function&& function) const&;

        // --- Comparaisons ---

        [[nodiscard]] bool operator==(const Option& other) const {
            if (m_is_some != other.m_is_some) {
                return false;
            }
            return !m_is_some || m_value == other.m_value;
        }

        [[nodiscard]] bool operator==(NoneType) const noexcept { return IsNone(); }

    private:
        template <typename... Arguments>
        void Construct(Arguments&&... arguments) {
            new (static_cast<void*>(&m_value)) T(std::forward<Arguments>(arguments)...);
            m_is_some = true;
        }

        void Clear() {
            if (m_is_some) {
                if constexpr (!std::is_trivially_destructible_v<T>) {
                    m_value.~T();
                }
                m_is_some = false;
            }
        }
    };

    template <typename T> Option(Some<T>) -> Option<T>;

    /// Fabriques a deduction de type.
    template <typename T>
    [[nodiscard]] Option<std::decay_t<T>> MakeSome(T&& value) {
        return Option<std::decay_t<T>>(Some<std::decay_t<T>>(std::forward<T>(value)));
    }

    template <typename T, typename... Arguments>
    [[nodiscard]] Option<T> MakeSomeInPlace(Arguments&&... arguments) {
        return Option<T>(std::in_place, std::forward<Arguments>(arguments)...);
    }

} /* namespace aura::kernel::lib */
