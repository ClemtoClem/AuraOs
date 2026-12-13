#pragma once

/**
 * @brief Result<T, E> — un succès ou une erreur, jamais rien d'autre.
 *
 * ## Pourquoi
 *
 * Le noyau est compile en -fno-exceptions : une operation qui échoué doit le
 * dire par sa valeur de retour. Les conventions habituelles — un booléen plus un
 * paramètre de sortie, ou une valeur sentinelle — laissent toutes la porte
 * ouverte a l'oubli : rien n'empêche de lire la sortie sans avoir teste le
 * booléen.
 *
 * Result rend l'erreur inevitable. La valeur n'est accessible qu'apres IsOk(),
 * Match() ou UnwrapOr(), et la marque [[nodiscard]] fait signaler par le
 * compilateur tout résultat ignore.
 *
 * ## Adaptation au noyau
 *
 * L'implementation de reference repose sur std::variant, absent d'un
 * environnement freestanding. Le stockage est ici une union anonyme dont le
 * cycle de vie est gère à la main. Le comportement observable est le meme, a
 * ceci pres qu'un accès invalide interrompt le noyau au lieu d'appeler abort().
 *
 * @code
 * Result<PhysicalPage, MemoryError> Allocate(std::size_t count);
 *
 * auto page = Allocate(1);
 * if (page.IsError()) {
 *     return Err(page.Error());
 * }
 * @endcode
 */

#include <functional>
#include <new>
#include <type_traits>
#include <utility>

#include "lib/contract.hpp"
#include "lib/option.hpp"

namespace aura::kernel::lib {

    // ------------------------------------------------------------------------
    // Ok et Err
    // ------------------------------------------------------------------------

    /// Enveloppe une valeur de succès.
    template <typename T>
    struct Ok {
        T value;

        constexpr explicit Ok(T initial) : value(std::move(initial)) {}

        template <typename... Arguments>
        constexpr explicit Ok(std::in_place_t, Arguments&&... arguments)
            : value(std::forward<Arguments>(arguments)...) {}
    };

    /// Succès sans valeur, pour Result<void, E>.
    template <>
    struct Ok<void> {
        constexpr Ok() = default;
    };

    /// Enveloppe une erreur.
    template <typename E>
    struct Err {
        E error;

        constexpr explicit Err(E initial) : error(std::move(initial)) {}

        template <typename... Arguments>
        constexpr explicit Err(std::in_place_t, Arguments&&... arguments)
            : error(std::forward<Arguments>(arguments)...) {}
    };

    template <typename T> Ok(T) -> Ok<T>;
    template <typename E> Err(E) -> Err<E>;

    // ------------------------------------------------------------------------
    // Result<T, E>
    // ------------------------------------------------------------------------

    template <typename T, typename E>
    class [[nodiscard]] Result {
        static_assert(!std::is_reference_v<T> && !std::is_reference_v<E>,
                      "Result ne porte pas de references : employer Ref<T>.");

        union {
            T m_value;
            E m_error;
        };
        bool m_is_ok;

    public:
        using ValueType = T;
        using ErrorType = E;

        // --- Construction ---

        constexpr Result(::aura::kernel::lib::Ok<T> ok)
            : m_value(std::move(ok.value)), m_is_ok(true) {}
        constexpr Result(Err<E> err) : m_error(std::move(err.error)), m_is_ok(false) {}

        /// Construit la valeur de succès sur place.
        template <typename... Arguments>
        [[nodiscard]] static Result Success(Arguments&&... arguments) {
            return Result(::aura::kernel::lib::Ok<T>(
                std::in_place, std::forward<Arguments>(arguments)...));
        }

        /// Construit l'erreur sur place.
        template <typename... Arguments>
        [[nodiscard]] static Result Failure(Arguments&&... arguments) {
            return Result(Err<E>(std::in_place, std::forward<Arguments>(arguments)...));
        }

        ~Result() { Destroy(); }

        Result(const Result& other) : m_is_ok(other.m_is_ok) {
            if (m_is_ok) {
                new (static_cast<void*>(&m_value)) T(other.m_value);
            } else {
                new (static_cast<void*>(&m_error)) E(other.m_error);
            }
        }

        Result(Result&& other) : m_is_ok(other.m_is_ok) {
            if (m_is_ok) {
                new (static_cast<void*>(&m_value)) T(std::move(other.m_value));
            } else {
                new (static_cast<void*>(&m_error)) E(std::move(other.m_error));
            }
        }

        Result& operator=(const Result& other) {
            if (this != &other) {
                Destroy();
                m_is_ok = other.m_is_ok;
                if (m_is_ok) {
                    new (static_cast<void*>(&m_value)) T(other.m_value);
                } else {
                    new (static_cast<void*>(&m_error)) E(other.m_error);
                }
            }
            return *this;
        }

        Result& operator=(Result&& other) {
            if (this != &other) {
                Destroy();
                m_is_ok = other.m_is_ok;
                if (m_is_ok) {
                    new (static_cast<void*>(&m_value)) T(std::move(other.m_value));
                } else {
                    new (static_cast<void*>(&m_error)) E(std::move(other.m_error));
                }
            }
            return *this;
        }

        // --- Inspection ---

        [[nodiscard]] constexpr bool IsOk() const noexcept { return m_is_ok; }
        [[nodiscard]] constexpr bool IsError() const noexcept { return !m_is_ok; }
        [[nodiscard]] explicit constexpr operator bool() const noexcept { return m_is_ok; }

        template <typename Predicate>
        [[nodiscard]] bool IsOkAnd(Predicate&& predicate) const {
            return m_is_ok && std::invoke(std::forward<Predicate>(predicate), m_value);
        }

        template <typename Predicate>
        [[nodiscard]] bool IsErrorAnd(Predicate&& predicate) const {
            return !m_is_ok && std::invoke(std::forward<Predicate>(predicate), m_error);
        }

        // --- Accès ---

        [[nodiscard]] const T& Value() const {
            KERNEL_REQUIRE(m_is_ok, "Result::Value sur une erreur");
            return m_value;
        }

        [[nodiscard]] T& Value() {
            KERNEL_REQUIRE(m_is_ok, "Result::Value sur une erreur");
            return m_value;
        }

        [[nodiscard]] const E& Error() const {
            KERNEL_REQUIRE(!m_is_ok, "Result::Error sur un succès");
            return m_error;
        }

        [[nodiscard]] E& Error() {
            KERNEL_REQUIRE(!m_is_ok, "Result::Error sur un succès");
            return m_error;
        }

        [[nodiscard]] const T& operator*() const { return Value(); }
        [[nodiscard]] T&       operator*() { return Value(); }
        [[nodiscard]] const T* operator->() const { return &Value(); }
        [[nodiscard]] T*       operator->() { return &Value(); }

        // --- Extraction ---

        [[nodiscard]] T Unwrap() const& { return Value(); }

        [[nodiscard]] T Unwrap() && {
            KERNEL_REQUIRE(m_is_ok, "Result::Unwrap sur une erreur");
            return std::move(m_value);
        }

        [[nodiscard]] E UnwrapError() const& { return Error(); }

        [[nodiscard]] E UnwrapError() && {
            KERNEL_REQUIRE(!m_is_ok, "Result::UnwrapError sur un succès");
            return std::move(m_error);
        }

        [[nodiscard]] T UnwrapOr(T fallback) const& {
            return m_is_ok ? m_value : std::move(fallback);
        }

        [[nodiscard]] T UnwrapOr(T fallback) && {
            return m_is_ok ? std::move(m_value) : std::move(fallback);
        }

        template <typename Function>
        [[nodiscard]] T UnwrapOrElse(Function&& function) const& {
            return m_is_ok ? m_value
                           : std::invoke(std::forward<Function>(function), m_error);
        }

        // --- Filtrage par motif ---

        template <typename OnOk, typename OnError>
        [[nodiscard]] auto Match(OnOk&& on_ok, OnError&& on_error) const& {
            return m_is_ok ? std::invoke(std::forward<OnOk>(on_ok), m_value)
                           : std::invoke(std::forward<OnError>(on_error), m_error);
        }

        template <typename OnOk, typename OnError>
        [[nodiscard]] auto Match(OnOk&& on_ok, OnError&& on_error) && {
            return m_is_ok
                       ? std::invoke(std::forward<OnOk>(on_ok), std::move(m_value))
                       : std::invoke(std::forward<OnError>(on_error), std::move(m_error));
        }

        // --- Transformations ---

        /// Applique `function` à la valeur ; propage l'erreur inchangée.
        template <typename Function>
        [[nodiscard]] auto Map(Function&& function) const&
            -> Result<std::invoke_result_t<Function, const T&>, E> {
            using Mapped = Result<std::invoke_result_t<Function, const T&>, E>;
            if (m_is_ok) {
                return Mapped(::aura::kernel::lib::Ok(
                    std::invoke(std::forward<Function>(function), m_value)));
            }
            return Mapped(Err<E>(m_error));
        }

        /// Applique `function` a l'erreur ; propage la valeur inchangée.
        template <typename Function>
        [[nodiscard]] auto MapError(Function&& function) const&
            -> Result<T, std::invoke_result_t<Function, const E&>> {
            using Mapped = Result<T, std::invoke_result_t<Function, const E&>>;
            if (!m_is_ok) {
                return Mapped(
                    Err(std::invoke(std::forward<Function>(function), m_error)));
            }
            return Mapped(::aura::kernel::lib::Ok<T>(m_value));
        }

        /// Comme Map, mais pour une fonction qui renvoie deja un Result.
        template <typename Function>
        [[nodiscard]] auto AndThen(Function&& function) const&
            -> std::invoke_result_t<Function, const T&> {
            using Chained = std::invoke_result_t<Function, const T&>;
            if (m_is_ok) {
                return std::invoke(std::forward<Function>(function), m_value);
            }
            return Chained(Err<E>(m_error));
        }

        /// Rattrape l'erreur avec une fonction qui renvoie un Result.
        template <typename Function>
        [[nodiscard]] auto OrElse(Function&& function) const&
            -> std::invoke_result_t<Function, const E&> {
            using Chained = std::invoke_result_t<Function, const E&>;
            if (!m_is_ok) {
                return std::invoke(std::forward<Function>(function), m_error);
            }
            return Chained(::aura::kernel::lib::Ok<T>(m_value));
        }

        // --- Conversion vers Option ---

        /// Ok(v) devient Some(v) ; l'erreur est perdue.
        [[nodiscard]] Option<T> Ok() const& {
            return m_is_ok ? Option<T>(Some<T>(m_value)) : Option<T>(NONE);
        }

        /// Err(e) devient Some(e) ; la valeur est perdue.
        [[nodiscard]] Option<E> ErrorOption() const& {
            return m_is_ok ? Option<E>(NONE) : Option<E>(Some<E>(m_error));
        }

        // --- Comparaison ---

        [[nodiscard]] bool operator==(const Result& other) const {
            if (m_is_ok != other.m_is_ok) {
                return false;
            }
            return m_is_ok ? (m_value == other.m_value) : (m_error == other.m_error);
        }

    private:
        void Destroy() {
            if (m_is_ok) {
                if constexpr (!std::is_trivially_destructible_v<T>) {
                    m_value.~T();
                }
            } else {
                if constexpr (!std::is_trivially_destructible_v<E>) {
                    m_error.~E();
                }
            }
        }
    };

    // ------------------------------------------------------------------------
    // Result<void, E> — une operation qui réussit ou échoué, sans valeur
    // ------------------------------------------------------------------------
    //
    // Le cas est frequent : mapper une plage, libérer une trame, initialiser un
    // périphérique. Sans cette spécialisation, il faudrait inventer un type de
    // retour factice.

    template <typename E>
    class [[nodiscard]] Result<void, E> {
        static_assert(!std::is_reference_v<E>,
                      "Result ne porte pas de references : employer Ref<E>.");

        union {
            E    m_error;
            char m_empty;
        };
        bool m_is_ok;

    public:
        using ValueType = void;
        using ErrorType = E;

        /// Succès. Permet d'écrire simplement `return {};`.
        constexpr Result() noexcept : m_empty{}, m_is_ok(true) {}
        constexpr Result(::aura::kernel::lib::Ok<void>) noexcept : m_empty{}, m_is_ok(true) {}
        constexpr Result(Err<E> err) : m_error(std::move(err.error)), m_is_ok(false) {}

        [[nodiscard]] static Result Success() { return Result{}; }

        template <typename... Arguments>
        [[nodiscard]] static Result Failure(Arguments&&... arguments) {
            return Result(Err<E>(std::in_place, std::forward<Arguments>(arguments)...));
        }

        ~Result() { Destroy(); }

        Result(const Result& other) : m_empty{}, m_is_ok(other.m_is_ok) {
            if (!m_is_ok) {
                new (static_cast<void*>(&m_error)) E(other.m_error);
            }
        }

        Result(Result&& other) : m_empty{}, m_is_ok(other.m_is_ok) {
            if (!m_is_ok) {
                new (static_cast<void*>(&m_error)) E(std::move(other.m_error));
            }
        }

        Result& operator=(const Result& other) {
            if (this != &other) {
                Destroy();
                m_is_ok = other.m_is_ok;
                if (!m_is_ok) {
                    new (static_cast<void*>(&m_error)) E(other.m_error);
                }
            }
            return *this;
        }

        Result& operator=(Result&& other) {
            if (this != &other) {
                Destroy();
                m_is_ok = other.m_is_ok;
                if (!m_is_ok) {
                    new (static_cast<void*>(&m_error)) E(std::move(other.m_error));
                }
            }
            return *this;
        }

        [[nodiscard]] constexpr bool IsOk() const noexcept { return m_is_ok; }
        [[nodiscard]] constexpr bool IsError() const noexcept { return !m_is_ok; }
        [[nodiscard]] explicit constexpr operator bool() const noexcept { return m_is_ok; }

        [[nodiscard]] const E& Error() const {
            KERNEL_REQUIRE(!m_is_ok, "Result<void>::Error sur un succès");
            return m_error;
        }

        [[nodiscard]] E UnwrapError() const& { return Error(); }

        template <typename OnOk, typename OnError>
        [[nodiscard]] auto Match(OnOk&& on_ok, OnError&& on_error) const& {
            return m_is_ok ? std::invoke(std::forward<OnOk>(on_ok))
                           : std::invoke(std::forward<OnError>(on_error), m_error);
        }

        template <typename Function>
        [[nodiscard]] auto MapError(Function&& function) const&
            -> Result<void, std::invoke_result_t<Function, const E&>> {
            using Mapped = Result<void, std::invoke_result_t<Function, const E&>>;
            if (!m_is_ok) {
                return Mapped(
                    Err(std::invoke(std::forward<Function>(function), m_error)));
            }
            return Mapped{};
        }

        /// Enchaîne une operation qui n'a lieu qu'en cas de succès.
        template <typename Function>
        [[nodiscard]] auto AndThen(Function&& function) const&
            -> std::invoke_result_t<Function> {
            using Chained = std::invoke_result_t<Function>;
            if (m_is_ok) {
                return std::invoke(std::forward<Function>(function));
            }
            return Chained(Err<E>(m_error));
        }

        [[nodiscard]] Option<E> ErrorOption() const& {
            return m_is_ok ? Option<E>(NONE) : Option<E>(Some<E>(m_error));
        }

        [[nodiscard]] bool operator==(const Result& other) const {
            if (m_is_ok != other.m_is_ok) {
                return false;
            }
            return m_is_ok || m_error == other.m_error;
        }

    private:
        void Destroy() {
            if (!m_is_ok) {
                if constexpr (!std::is_trivially_destructible_v<E>) {
                    m_error.~E();
                }
            }
        }
    };

    // ------------------------------------------------------------------------
    // Conversions Option -> Result
    // ------------------------------------------------------------------------
    //
    // Définies ici, ou les deux types sont complets.

    template <typename T>
    template <typename E>
    Result<T, E> Option<T>::OkOr(E error) const& {
        if (m_is_some) {
            return Result<T, E>(Ok<T>(m_value));
        }
        return Result<T, E>(Err<E>(std::move(error)));
    }

    template <typename T>
    template <typename E, typename Function>
    Result<T, E> Option<T>::OkOrElse(Function&& function) const& {
        if (m_is_some) {
            return Result<T, E>(Ok<T>(m_value));
        }
        return Result<T, E>(Err<E>(std::invoke(std::forward<Function>(function))));
    }

} /* namespace aura::kernel::lib */
