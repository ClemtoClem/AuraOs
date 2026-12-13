#pragma once

/**
 * @file text_input.hpp
 * @brief Widget `TextInput` : champ de saisie d'une ligne.
 *
 * L'edition est celle de `EditBuffer`, partagee avec le terminal : fleches,
 * Debut/Fin, Ctrl+fleches (mot), selection a la souris (glisser, double
 * clic) ou avec Maj, Ctrl+A/C/X/V. Le texte defile horizontalement pour
 * garder le curseur visible. En mode mot de passe, le tampon est reserve d'un
 * bloc et efface a la destruction, et la copie est desactivee.
 */

#include "ui/edit_buffer.hpp"
#include "ui/widgets/base.hpp"

namespace aura::ui {

    class TextInput : public Widget {
    public:
        using SubmitCallback = void (*)(void* context, aura::kernel::lib::StringView value);
        TextInput();
        void SetText(aura::kernel::lib::StringView text);
        [[nodiscard]] aura::kernel::lib::StringView Text() const { return m_buffer.Text(); }
        void SetPlaceholder(aura::kernel::lib::StringView text) { m_placeholder.Assign(text); }
        void SetSubmitCallback(SubmitCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetPassword(bool password);
        void SetMaxLength(std::size_t length) { m_buffer.SetMaxLength(length); }
        [[nodiscard]] EditBuffer& Buffer() { return m_buffer; }
        void Clear();
        /// Efface aussi les octets du tampon (mot de passe) avant destruction.
        void Wipe();
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        void SetFocus(bool focused) override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(TextInput& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Text(aura::kernel::lib::StringView text) {
                m_self.SetText(text);
                return *this;
            }
            Builder& Placeholder(aura::kernel::lib::StringView text) {
                m_self.SetPlaceholder(text);
                return *this;
            }
            Builder& Password(bool password = true) {
                m_self.SetPassword(password);
                return *this;
            }
            Builder& OnSubmit(TextInput::SubmitCallback callback, void* context) {
                m_self.SetSubmitCallback(callback, context);
                return *this;
            }
        private:
            TextInput& m_self;
        };
    private:
        /// Texte affiche (etoiles en mode mot de passe) et position d'octet
        /// correspondante a `offset` du texte reel.
        [[nodiscard]] std::size_t ShownOffset(std::size_t offset) const;
        [[nodiscard]] std::size_t OffsetAt(std::int32_t x) const;
        void BuildShown(aura::kernel::lib::String& shown) const;

        EditBuffer m_buffer{};
        aura::kernel::lib::BasicText<96> m_placeholder{};
        SubmitCallback m_callback = nullptr;
        void* m_context = nullptr;
        bool m_password = false;
        bool m_dragging = false;
        std::int32_t m_scroll = 0;        ///< decalage horizontal en pixels
        std::int32_t m_text_x = 0;        ///< abscisse du texte au dernier dessin
        std::uint64_t m_last_click_ms = 0;
    };

} /* namespace aura::ui */
