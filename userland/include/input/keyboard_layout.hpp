#pragma once

/**
 * @file keyboard_layout.hpp
 * @brief Traduction des scancodes physiques en touches logiques et Unicode.
 *
 * Le noyau publie une identité **physique** (`Scancode`) ; le gestionnaire
 * d'entrée (`input/manager.hpp`) suit les modificateurs. Cette couche applique
 * la disposition choisie dans les paramètres — AZERTY par défaut, QWERTY en
 * option — puis produit :
 * - une touche logique `ui::Key`, pour la navigation et les raccourcis ;
 * - un point de code Unicode, quand la touche produit un caractère.
 *
 * Elle gère également les touches mortes (`^`, `¨`, `` ` ``, `~`), les niveaux
 * AltGr et Shift, le verrouillage numérique, et la composition Unicode par
 * `Alt + pavé numérique`, comme le fait un système de bureau.
 */

#include <cstdint>

#include "input/scancode.hpp"
#include "ui/event.hpp"

namespace aura::input {

    using Scancode = aura::kernel::input::Scancode;

    /// Modificateurs et verrous suivis par le gestionnaire d'entree.
    struct Modifiers {
        bool shift     = false;
        bool control   = false;
        bool alt       = false;
        bool altgr     = false;  ///< Alt droite : niveau 3 des dispositions.
        bool gui       = false;  ///< Touche Super / Windows.
        bool caps_lock = false;
        bool num_lock  = false;
    };

    enum class Layout : std::uint8_t {
        Qwerty,
        Azerty,
    };

    struct Translation {
        ui::Key key = ui::Key::Unknown;
        std::uint32_t      codepoint = 0;
        bool               has_text  = false;
        bool               dead      = false;
    };

    class KeyboardLayout {
    public:
        void SetLayout(Layout layout) {
            m_layout = layout;
            Reset();
        }
        [[nodiscard]] Layout Current() const { return m_layout; }

        /// Oublie une touche morte ou une composition Alt en cours.
        void Reset() {
            m_dead_active = false;
            m_dead        = 0;
            m_alt_active  = false;
            m_alt_value   = 0;
        }

        /**
         * @brief Traduit une pression de touche.
         *
         * Le résultat porte toujours la touche logique. `has_text` indique
         * qu'un point de code doit être livré au champ de saisie ; `dead`
         * indique qu'une touche morte attend la suivante.
         */
        [[nodiscard]] Translation OnKeyDown(Scancode scancode,
                                            const Modifiers& modifiers);

        /**
         * @brief Traduit un relâchement.
         *
         * Seul le relâchement d'Alt peut produire du texte : c'est là que se
         * termine une composition `Alt + pavé numérique`.
         */
        [[nodiscard]] Translation OnKeyUp(Scancode scancode,
                                          const Modifiers& modifiers);

    private:
        [[nodiscard]] ui::Key KeyFor(Scancode scancode) const;
        [[nodiscard]] bool CharacterFor(Scancode scancode,
                                        const Modifiers& modifiers,
                                        std::uint32_t& codepoint) const;
        [[nodiscard]] bool DeadFor(Scancode scancode,
                                   const Modifiers& modifiers,
                                   std::uint32_t& codepoint) const;
        [[nodiscard]] std::uint32_t Compose(std::uint32_t dead,
                                            std::uint32_t base) const;

        Layout   m_layout = Layout::Azerty;
        bool     m_dead_active = false;
        std::uint32_t m_dead = 0;
        bool     m_alt_active = false;
        std::uint32_t m_alt_value = 0;
    };

    /// Nom lisible d'une disposition, pour les diagnostics.
    [[nodiscard]] const char* Describe(Layout layout);

    /// Nom stable d'une touche physique, pour les diagnostics.
    [[nodiscard]] const char* Describe(Scancode scancode);

} // namespace aura::input
