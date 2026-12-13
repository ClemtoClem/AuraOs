#pragma once

/**
 * @file box.hpp
 * @brief Box<T> — un objet sur le tas, et son unique propriétaire.
 *
 * ## Pourquoi pas `new` et `delete`
 * Un pointeur nu ne dit pas qui doit le libérer, et chaque chemin de retour
 * est une occasion de l'oublier. `Box<T>` détruit son objet quand il sort de
 * portée ; se déplacer transfère la propriété, se copier est impossible.
 *
 * ## Faillible, jamais fatale
 * Les conteneurs de `lib/` arrêtent le noyau quand le tas est épuisé. Un
 * pilote, lui, doit pouvoir **refuser** un périphérique faute de mémoire :
 * `TryMake` rend donc `NONE` plutôt que de s'arrêter, par `malloc` dont
 * l'échec se vérifie — le même choix que le tmpfs.
 *
 * ## Construction en deux temps
 * Sans exceptions, un constructeur ne peut pas échouer. Un objet dont la mise
 * en service peut rater se bâtit donc par une fabrique statique :
 * `TryMake` alloue et construit ce qui ne peut pas échouer, la fabrique fait
 * le reste et rend l'erreur — le `Box` détruit alors l'objet à moitié prêt,
 * et son destructeur rend exactement ce qui avait été pris.
 */

#include <cstddef>
#include <new>
#include <type_traits>
#include <utility>

#include "kernel/memory.hpp"
#include "lib/contract.hpp"
#include "lib/option.hpp"

namespace aura::kernel::lib {

    template <typename T>
    class Box {
        static_assert(!std::is_array_v<T>, "Box<T[]> n'existe pas : employer Vector<T>.");

    public:
        constexpr Box() = default;

        Box(const Box&)            = delete;
        Box& operator=(const Box&) = delete;

        Box(Box&& other) noexcept : m_object(other.m_object) { other.m_object = nullptr; }

        Box& operator=(Box&& other) noexcept {
            if (this != &other) {
                Reset();
                m_object       = other.m_object;
                other.m_object = nullptr;
            }
            return *this;
        }

        ~Box() { Reset(); }

        /// Alloue et construit. @returns `NONE` si le tas est épuisé.
        template <typename... Arguments>
        [[nodiscard]] static Option<Box> TryMake(Arguments&&... arguments) {
            void* block = malloc(sizeof(T));
            if (block == nullptr) {
                return NONE;
            }
            return Some{Box{new (block) T(std::forward<Arguments>(arguments)...)}};
        }

        /**
         * @brief Reprend la propriété d'un objet cédé par `Leak`.
         *
         * Le seul usage légitime est l'aller-retour à travers une interface
         * qui ne transporte qu'un `void*` — l'état privé d'un `Device`.
         */
        [[nodiscard]] static Box Adopt(T* object) { return Box{object}; }

        /// Cède la propriété : plus rien ne détruira l'objet automatiquement.
        [[nodiscard]] T* Leak() {
            T* object = m_object;
            m_object  = nullptr;
            return object;
        }

        /// Détruit l'objet maintenant.
        void Reset() {
            if (m_object != nullptr) {
                T* object = m_object;
                m_object  = nullptr;
                object->~T();
                free(object);
            }
        }

        [[nodiscard]] bool IsValid() const { return m_object != nullptr; }
        [[nodiscard]] T*   Get() const { return m_object; }

        T* operator->() const {
            KERNEL_REQUIRE(m_object != nullptr, "Box : accès à une boîte vide");
            return m_object;
        }

        T& operator*() const {
            KERNEL_REQUIRE(m_object != nullptr, "Box : accès à une boîte vide");
            return *m_object;
        }

    private:
        explicit Box(T* object) : m_object(object) {}

        T* m_object = nullptr;
    };

} // namespace aura::kernel::lib
