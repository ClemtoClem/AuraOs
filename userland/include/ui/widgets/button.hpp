#pragma once

/**
 * @file button.hpp
 * @brief Widget `Button`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Button : public Widget {
    public:
        using Callback = void (*)(void* context);
        Button() { m_focusable = true; }
        explicit Button(aura::kernel::lib::StringView text) : Button() { SetText(text); }
        void SetText(aura::kernel::lib::StringView text) { m_text.Assign(text); }
        [[nodiscard]] aura::kernel::lib::StringView Text() const { return m_text.View(); }
        void SetCallback(Callback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetPrimary(bool primary) { m_primary = primary; }
        /// Pictogramme a gauche du texte ; seul si le texte est vide.
        void SetGlyph(Glyph glyph) { m_glyph = glyph; }
        [[nodiscard]] Glyph GetGlyph() const { return m_glyph; }
        /// Bouton discret : pas de fond tant qu'il n'est pas survole.
        void SetFlat(bool flat) { m_flat = flat; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        void SetFocus(bool focused) override;
        [[nodiscard]] bool Hovered() const { return m_hovered; }
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Button& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Text(aura::kernel::lib::StringView text) {
                m_self.SetText(text);
                return *this;
            }
            Builder& Primary(bool primary = true) {
                m_self.SetPrimary(primary);
                return *this;
            }
            Builder& OnActivate(Button::Callback callback, void* context) {
                m_self.SetCallback(callback, context);
                return *this;
            }
            Builder& Align(Alignment alignment) {
                m_self.SetAlignment(alignment);
                return *this;
            }
        private:
            Button& m_self;
        };
    private:
        void Activate();
        aura::kernel::lib::BasicText<96> m_text{};
        Callback m_callback = nullptr;
        void* m_context = nullptr;
        Glyph m_glyph = Glyph::None;
        bool m_flat = false;
        bool m_hovered = false;
        bool m_pressed = false;
        bool m_primary = false;
    };

} /* namespace aura::ui */
