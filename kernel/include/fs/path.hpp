#pragma once

/**
 * @brief Chemins, decoupes sans jamais allouer.
 *
 * ## Pourquoi l'allocation est interdite ici
 *
 * Une resolution de chemin a lieu à chaque ouverture, et le système de fichiers
 * doit pouvoir rapporter « plus de place » plutot que de mourir. Or les
 * conteneurs de lib/ sont infaillibles : ils arretent le noyau quand le tas est
 * epuise (voir lib/storage.hpp). Ils sont donc precisement ce qu'il ne faut pas
 * employer ici — c'est la limite de leur contrat, pas un defaut.
 *
 * Tout ce fichier travaille donc sur des vues de la chaine d'origine, et sur des
 * tableaux de taille fixe. La profondeur et la longueur d'un nom sont bornees,
 * et le depassement est une erreur rapportee, jamais un debordement.
 */

#include <cstddef>

#include "fs/error.hpp"
#include "lib/string.hpp"

namespace kernel::fs {

    /// Separateur, unique et non configurable.
    inline constexpr char SEPARATOR = '/';

    /// Profondeur maximale d'un chemin, une fois normalise.
    inline constexpr std::size_t MAX_DEPTH = 16;

    /// Longueur maximale d'un composant.
    inline constexpr std::size_t MAX_NAME = 60;

    /// Longueur maximale d'un chemin complet, cible de lien comprise.
    inline constexpr std::size_t MAX_PATH = 256;

    /**
     * @brief Nombre maximal de liens symboliques traverses pour un seul chemin.
     *
     * Sans plafond, deux liens qui se designent l'un l'autre — `/a` vers `/b` et
     * `/b` vers `/a` — feraient tourner la resolution indéfiniment, dans le
     * noyau, verrou tenu. Ce n'est pas une precaution theorique : c'est la
     * premiere chose qu'un lien symbolique rend possible.
     */
    inline constexpr std::size_t MAX_SYMLINK_HOPS = 8;

    /**
     * @brief Vue sur un chemin, avec parcours de ses composants.
     *
     * Ne possede rien : la chaine visee doit vivre plus longtemps que la vue.
     * Les composants vides et les `.` sont ignores par le parcours ; les `..`
     * sont rendus tels quels, car seule la normalisation sait les resoudre.
     */
    class PathView {
    public:
        constexpr PathView() = default;
        constexpr explicit PathView(lib::StringView text) : m_text(text) {}
        constexpr PathView(const char* text) : m_text(text) {}

        [[nodiscard]] constexpr lib::StringView Text() const { return m_text; }
        [[nodiscard]] constexpr bool IsEmpty() const { return m_text.IsEmpty(); }

        /// Un chemin absolu part de la racine ; un chemin relatif du repertoire
        /// courant, notion que le noyau n'a pas encore.
        [[nodiscard]] constexpr bool IsAbsolute() const {
            return !m_text.IsEmpty() && m_text[0] == SEPARATOR;
        }

        /// Parcours des composants, `.` et separateurs vides exclus.
        class Iterator {
        public:
            constexpr Iterator(lib::StringView text, std::size_t position)
                : m_text(text), m_start(position), m_end(position) {
                Advance();
            }

            [[nodiscard]] constexpr lib::StringView operator*() const {
                return lib::StringView{m_text.GetData() + m_start, m_end - m_start};
            }

            constexpr Iterator& operator++() {
                m_start = m_end;
                Advance();
                return *this;
            }

            [[nodiscard]] constexpr bool operator!=(const Iterator& other) const {
                return m_start != other.m_start || m_end != other.m_end;
            }

        private:
            /// Positionne [m_start, m_end) sur le prochain composant significatif.
            constexpr void Advance() {
                const std::size_t length = m_text.GetLength();

                for (;;) {
                    while (m_start < length && m_text[m_start] == SEPARATOR) {
                        ++m_start;
                    }

                    m_end = m_start;
                    while (m_end < length && m_text[m_end] != SEPARATOR) {
                        ++m_end;
                    }

                    // « . » designe le repertoire courant : le traverser ne mene
                    // nulle part, et le rendre obligerait chaque appelant à le
                    // filtrer lui-meme.
                    const bool point = (m_end - m_start) == 1 && m_text[m_start] == '.';
                    if (!point || m_start >= length) {
                        return;
                    }
                    m_start = m_end;
                }
            }

            lib::StringView m_text;
            std::size_t     m_start = 0;
            std::size_t     m_end   = 0;
        };

        [[nodiscard]] constexpr Iterator begin() const { return Iterator{m_text, 0}; }
        [[nodiscard]] constexpr Iterator end() const {
            return Iterator{m_text, m_text.GetLength()};
        }

        /// Nombre de composants significatifs, `..` compris.
        [[nodiscard]] constexpr std::size_t ComponentCount() const {
            std::size_t count = 0;
            for (auto component : *this) {
                (void)component;
                ++count;
            }
            return count;
        }

        /// Dernier composant : le nom du fichier ou du repertoire vise.
        [[nodiscard]] constexpr lib::StringView Name() const {
            lib::StringView last{};
            for (auto component : *this) {
                last = component;
            }
            return last;
        }

    private:
        lib::StringView m_text{};
    };

    /**
     * @brief Chemin normalise : une suite de composants, sans `.` ni `..`.
     *
     * Capacite fixe : un chemin plus profond que MAX_DEPTH est refuse, jamais
     * tronque en silence.
     */
    class NormalisedPath {
    public:
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] bool IsEmpty() const { return m_count == 0; }

        [[nodiscard]] lib::StringView operator[](std::size_t index) const {
            KERNEL_REQUIRE(index < m_count, "NormalisedPath : index hors bornes");
            return m_components[index];
        }

        [[nodiscard]] lib::StringView Name() const {
            return m_count == 0 ? lib::StringView{} : m_components[m_count - 1];
        }

        /// Le chemin prive de son dernier composant : le repertoire parent.
        [[nodiscard]] NormalisedPath Parent() const {
            NormalisedPath parent;
            for (std::size_t index = 0; index + 1 < m_count; ++index) {
                parent.m_components[parent.m_count++] = m_components[index];
            }
            return parent;
        }

        [[nodiscard]] const lib::StringView* begin() const { return m_components; }
        [[nodiscard]] const lib::StringView* end() const { return m_components + m_count; }

        friend FsStatus Normalise(PathView path, NormalisedPath& result);

    private:
        lib::StringView m_components[MAX_DEPTH]{};
        std::size_t     m_count = 0;
    };

    /**
     * @brief Resout les `..` et supprime les `.` d'un chemin.
     *
     * @returns InvalidPath si le chemin depasse MAX_DEPTH composants ou si l'un
     *          d'eux depasse MAX_NAME caracteres.
     *
     * @note Un `..` à la racine reste à la racine, comme sur tout système Unix.
     *       Sans cela, un chemin fabrique — `/../../etc` — permettrait de sortir
     *       du montage, ce qui est exactement l'attaque que cette regle ferme.
     */
    FsStatus Normalise(PathView path, NormalisedPath& result);

} /* namespace kernel::fs */
