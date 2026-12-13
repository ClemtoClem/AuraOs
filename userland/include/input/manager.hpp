#pragma once

/**
 * @file manager.hpp
 * @brief Gestionnaire d'entree central du userland.
 *
 * Le noyau ne publie que des evenements bruts (`aura::kernel::input::RawEvent`) :
 * une touche physique appuyee ou relachee, un deplacement relatif du pointeur.
 * Ce gestionnaire est l'unique endroit du systeme qui leur donne un sens :
 *
 * - suivi des modificateurs (Maj, Ctrl, Alt, AltGr, Super) et des verrous ;
 * - detection de la repetition automatique ;
 * - disposition du clavier (AZERTY/QWERTY, touches mortes, Alt+pave) ;
 * - texte Unicode, filtre pour les raccourcis (Ctrl, Alt, Super) ;
 * - position absolue du curseur, bornee a l'ecran logique du compositeur ;
 * - transitions de boutons et molette.
 *
 * Il produit directement des `ui::Event`, le vocabulaire du compositeur et
 * des applications : aucune autre traduction n'existe plus entre le pilote
 * et le widget qui recoit l'evenement.
 */

#include <cstddef>
#include <cstdint>

#include "gfx/geometry.hpp"
#include "input/keyboard_layout.hpp"
#include "input/raw.hpp"
#include "ui/event.hpp"

namespace aura::input {

    class Manager {
    public:
        static constexpr std::size_t MAX_EVENTS = 6;

        /// Evenements produits par un enregistrement brut.
        struct Batch {
            ui::Event events[MAX_EVENTS]{};
            std::size_t count = 0;

            void Push(const ui::Event& event) {
                if (count < MAX_EVENTS) events[count++] = event;
            }
        };

        void SetLayout(Layout layout) { m_layout.SetLayout(layout); }
        [[nodiscard]] Layout CurrentLayout() const { return m_layout.Current(); }

        /// Bornes de l'espace logique du curseur ; le curseur y est ramene.
        void SetBounds(std::int32_t width, std::int32_t height);
        void SetRotation(std::uint8_t rotation) { m_rotation = rotation & 3u; }
        [[nodiscard]] gfx::Size<std::int32_t> Bounds() const { return m_bounds; }

        [[nodiscard]] Batch Translate(const aura::kernel::input::RawEvent& raw);

        /// Mouvements continus (stick de manette) : a appeler regulierement.
        [[nodiscard]] Batch Tick(std::uint64_t now_ms);

        [[nodiscard]] gfx::Point<std::int32_t> Cursor() const { return m_cursor; }
        [[nodiscard]] std::uint8_t Buttons() const { return m_buttons; }
        [[nodiscard]] const Modifiers& CurrentModifiers() const { return m_modifiers; }
        [[nodiscard]] ui::Key LastKey() const { return m_last_logical; }

    private:
        void TranslateKey(const aura::kernel::input::RawEvent& raw, Batch& batch);
        void TranslatePointer(const aura::kernel::input::RawEvent& raw, Batch& batch);
        void TranslateAbsolute(const aura::kernel::input::RawEvent& raw, Batch& batch);
        void TranslateTouchpad(const aura::kernel::input::RawEvent& raw, Batch& batch);
        void TranslateGamepad(const aura::kernel::input::RawEvent& raw, Batch& batch);
        void MoveTo(std::int32_t x, std::int32_t y, Batch& batch);
        void SetButtons(std::uint8_t buttons, Batch& batch);
        void PushKey(ui::Key key, bool down, Batch& batch);
        void UpdateModifiers(Scancode code, bool pressed);
        [[nodiscard]] ui::Event MouseEvent(ui::EventType type) const;

        ui::InputSource m_source = ui::InputSource::Mouse;
        std::uint16_t m_pressure = 0;
        // Pave tactile : dernier contact, pour en deduire des deplacements.
        bool m_pad_active = false;
        std::uint8_t m_pad_contacts = 0;
        std::int32_t m_pad_x = 0;
        std::int32_t m_pad_y = 0;
        std::int32_t m_pad_travel = 0;
        std::int32_t m_pad_scroll = 0;
        std::uint64_t m_pad_since = 0;
        // Manette : deflexion des sticks, appliquee par Tick.
        std::int32_t m_stick_x = 0;
        std::int32_t m_stick_y = 0;
        std::int32_t m_stick_scroll = 0;
        std::int32_t m_carry_x = 0;
        std::int32_t m_carry_y = 0;
        std::int32_t m_carry_scroll = 0;
        std::uint64_t m_last_tick = 0;
        KeyboardLayout m_layout{};
        /// Verrouillage numerique actif au demarrage, comme sur un PC : le
        /// pave produit des chiffres.
        Modifiers m_modifiers{.num_lock = true};
        Scancode m_last_scancode = Scancode::Unknown;
        bool m_last_pressed = false;
        ui::Key m_last_logical = ui::Key::Unknown;

        gfx::Size<std::int32_t> m_bounds{800, 600};
        std::uint8_t m_rotation = 0;
        gfx::Point<std::int32_t> m_cursor{400, 300};
        std::uint8_t m_buttons = 0;
    };

    /// Le compositeur publie ici la taille logique de l'ecran ; le service
    /// d'entree la lit pour borner le curseur. Lecture et ecriture atomiques.
    void PublishScreenBounds(std::int32_t width, std::int32_t height);
    [[nodiscard]] gfx::Size<std::int32_t> ScreenBounds();
    /// Orientation de l'ecran (0 normal, 1 droite, 2 inverse, 3 gauche) : les
    /// positions absolues (tablette, tactile, stylet) se rapportent a l'ecran
    /// physique et doivent etre ramenees dans le bureau tourne.
    void PublishScreenRotation(std::uint8_t rotation);
    [[nodiscard]] std::uint8_t ScreenRotation();

} /* namespace aura::input */
