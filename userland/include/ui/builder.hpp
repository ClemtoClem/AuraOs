#pragma once

/**
 * @file builder.hpp
 * @brief Base des factories de widgets.
 *
 * Un builder ne possede pas le widget : il applique une configuration lisible
 * en chaine, puis rend une reference. Cette separation permet aux widgets
 * d'etre stockes dans des arenas statiques tout en gardant une syntaxe
 * declarative proche de SDL-UI.
 *
 * Les methodes `ApplyStyle` et `Build` sont virtuelles. Chaque widget peut donc
 * ajouter ses proprietes et surcharger la maniere dont elles sont appliquees.
 */

#include <cstdint>

#include "lib/text.hpp"
#include "gfx/geometry.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace aura::ui {

    class Builder {
    public:
        /// Fonction personnalisee appliquee apres le style standard.
        using Customizer = void (*)(Widget& widget, const Theme& theme);

        Builder(Widget& widget, const Theme& theme) : m_widget(widget), m_theme(theme) {}
        virtual ~Builder() = default;

        Builder& Name(aura::kernel::lib::StringView name) {
            m_widget.SetName(name);
            return *this;
        }
        Builder& Size(std::int32_t width, std::int32_t height) {
            m_width = width;
            m_height = height;
            return *this;
        }
        Builder& Width(std::int32_t width) {
            m_width = width;
            return *this;
        }
        Builder& Height(std::int32_t height) {
            m_height = height;
            return *this;
        }
        Builder& Flex(std::int32_t flex) {
            m_widget.SetFlex(flex);
            return *this;
        }
        Builder& Padding(std::int32_t padding) {
            m_widget.SetPadding(padding);
            return *this;
        }
        Builder& Margin(std::int32_t margin) {
            m_widget.SetMargin(margin);
            return *this;
        }
        Builder& MinWidth(std::int32_t value) {
            m_widget.SetMinWidth(value);
            return *this;
        }
        Builder& MinHeight(std::int32_t value) {
            m_widget.SetMinHeight(value);
            return *this;
        }
        Builder& MaxWidth(std::int32_t value) {
            m_widget.SetMaxWidth(value);
            return *this;
        }
        Builder& MaxHeight(std::int32_t value) {
            m_widget.SetMaxHeight(value);
            return *this;
        }
        Builder& Gap(std::int32_t gap) {
            m_widget.SetGap(gap);
            return *this;
        }
        Builder& Background(gfx::Color color) {
            m_widget.SetBackground(color);
            return *this;
        }
        Builder& Foreground(gfx::Color color) {
            m_widget.SetForeground(color);
            return *this;
        }
        Builder& Accent(gfx::Color color) {
            m_widget.SetAccent(color);
            return *this;
        }
        Builder& Border(gfx::Color color, std::int32_t thickness = 1) {
            m_widget.SetBorder(color, thickness);
            return *this;
        }
        Builder& Radius(std::int32_t radius) {
            m_widget.SetRadius(radius);
            return *this;
        }
        Builder& Align(Alignment align) {
            m_widget.SetAlignment(align);
            return *this;
        }
        Builder& Wrap(bool wrap = true) {
            m_widget.SetWrap(wrap);
            return *this;
        }
        Builder& Visible(bool visible = true) {
            m_widget.SetVisible(visible);
            return *this;
        }
        Builder& Enabled(bool enabled = true) {
            m_widget.SetEnabled(enabled);
            return *this;
        }
        Builder& OnClick(Widget::Action action, void* context = nullptr) {
            m_widget.SetOnClick(action, context);
            return *this;
        }
        Builder& OnChange(Widget::Action action, void* context = nullptr) {
            m_widget.SetOnChange(action, context);
            return *this;
        }
        Builder& PreferredSize(std::int32_t width, std::int32_t height) {
            m_width = width;
            m_height = height;
            return *this;
        }

        /// Ajoute une fonction de personnalisation propre a l'application.
        Builder& Configure(Customizer customizer) {
            m_customizer = customizer;
            return *this;
        }

        /**
         * @brief Applique le style puis rend le widget.
         *
         * Une sous-classe peut surcharger pour appliquer ses invariants
         * (valeur bornee, contenu par defaut, etc.).
         */
        [[nodiscard]] virtual Widget& Build() {
            ApplyStyle();
            if (m_customizer != nullptr) {
                m_customizer(m_widget, m_theme);
            }
            if (m_width > 0 && m_height > 0) {
                m_widget.Arrange(gfx::Rect<std::int32_t>{m_widget.Bounds().x, m_widget.Bounds().y,
                                           m_width, m_height});
            }
            return m_widget;
        }

        [[nodiscard]] Widget& Target() { return m_widget; }
        [[nodiscard]] const Theme& GetTheme() const { return m_theme; }

    protected:
        virtual void ApplyStyle() {}

        Widget& m_widget;
        const Theme& m_theme;
        Customizer m_customizer = nullptr;
        std::int32_t m_width = 0;
        std::int32_t m_height = 0;
    };

} /* namespace aura::ui */
