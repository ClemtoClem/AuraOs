#pragma once

/**
 * @file label.hpp
 * @brief Widget `Label`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    // ========================================================================
    // TEXTE ET ACTIONS
    // ========================================================================

    class Label : public Widget {
    public:
        Label() = default;
        explicit Label(aura::kernel::lib::StringView text) { SetText(text); }
        void SetText(aura::kernel::lib::StringView text) { m_text.Assign(text); }
        [[nodiscard]] aura::kernel::lib::StringView Text() const { return m_text.View(); }
        [[nodiscard]] std::int32_t Scale() const { return m_scale; }
        void SetRole(Role role) { m_role = role; }
        void SetCentered(bool centered) { m_centered = centered; }
        void SetScale(std::int32_t scale) { m_scale = scale < 1 ? 1 : scale; }
        void SetBold(bool bold) override { m_bold = bold; }
        void SetFontSize(std::int32_t pixels) override {
            m_scale = (pixels + 15) / 16;
            if (m_scale < 1) m_scale = 1;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Label& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Text(aura::kernel::lib::StringView text) {
                m_self.SetText(text);
                return *this;
            }
            Builder& Role(Role role) {
                m_self.SetRole(role);
                return *this;
            }
            Builder& Scale(std::int32_t scale) {
                m_self.SetScale(scale);
                return *this;
            }
            Builder& Center() {
                m_self.SetCentered(true);
                return *this;
            }
        private:
            Label& m_self;
    };
    private:
        [[nodiscard]] gfx::Color ColorFor(const Theme& theme) const;
        aura::kernel::lib::BasicText<384> m_text{};
        Role m_role = Role::Normal;
        bool m_centered = false;
        bool m_bold = false;
        std::int32_t m_scale = 1;
    };

} /* namespace aura::ui */
