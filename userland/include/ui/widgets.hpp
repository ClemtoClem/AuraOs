#pragma once

/**
 * @file widgets.hpp
 * @brief Composants de base : conteneur, libelle, bouton, saisie, liste.
 *
 * Chaque widget est autonome et sans allocation. Les textes sont copies dans
 * des tampons bornes ; un libelle trop long est tronque, jamais tronque au
 * milieu d'un octet UTF-8 grace a la police qui ignore un caractere invalide.
 */

#include <cstdint>

#include "core/text.hpp"
#include "gfx/canvas.hpp"
#include "ui/theme.hpp"
#include "ui/widget.hpp"

namespace aura::ui {

    /// Conteneur simple : repartit ses enfants en lignes ou en colonnes.
    class Container final : public Widget {
    public:
        enum class Direction : std::uint8_t { Vertical, Horizontal };
        static constexpr std::size_t MAX_CHILDREN = 16;

        explicit Container(Direction direction = Direction::Vertical)
            : m_direction(direction) {}

        bool Add(Widget& child);
        void Arrange(gfx::Rect bounds) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;

        [[nodiscard]] std::size_t ChildCount() const { return m_count; }
        [[nodiscard]] Widget* ChildAt(std::size_t index) const {
            return index < m_count ? m_children[index] : nullptr;
        }
        void SetPadding(std::int32_t padding) { m_padding = padding; }
        void SetGap(std::int32_t gap) { m_gap = gap; }

    protected:
        void ArrangeChildren(gfx::Rect content);

        Widget* m_children[MAX_CHILDREN]{};
        std::size_t m_count = 0;
        Direction m_direction = Direction::Vertical;
        std::int32_t m_padding = 0;
        std::int32_t m_gap = 0;
    };

    /// Texte fixe, avec une couleur choisie dans la palette.
    class Label final : public Widget {
    public:
        enum class Role : std::uint8_t { Normal, Dim, Accent, Success, Danger, Warning };

        explicit Label(core::StringView text = core::StringView{}) { SetText(text); }

        void SetText(core::StringView text) { m_text.Assign(text); }
        [[nodiscard]] core::StringView Text() const { return m_text.View(); }
        void SetRole(Role role) { m_role = role; }
        void SetCentered(bool centered) { m_centered = centered; }
        void SetScale(std::int32_t scale) { m_scale = scale; }

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size Measure(gfx::Size available) const override;

    private:
        [[nodiscard]] gfx::Color ColorFor(const Theme& theme) const;

        core::BasicText<192> m_text{};
        Role m_role = Role::Normal;
        bool m_centered = false;
        std::int32_t m_scale = 1;
    };

    /// Bouton poussoir avec action.
    class Button final : public Widget {
    public:
        using Callback = void (*)(void* context);

        Button() { m_focusable = true; }
        explicit Button(core::StringView text) : Button() { SetText(text); }

        void SetText(core::StringView text) { m_text.Assign(text); }
        void SetCallback(Callback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetPrimary(bool primary) { m_primary = primary; }
        [[nodiscard]] bool Pressed() const { return m_pressed; }

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size Measure(gfx::Size available) const override;
        void SetFocus(bool focused) override;

    private:
        void Activate();

        core::BasicText<48> m_text{};
        Callback m_callback = nullptr;
        void* m_context = nullptr;
        bool m_hovered = false;
        bool m_pressed = false;
        bool m_primary = false;
    };

    /// Champ de saisie une ligne.
    class TextInput final : public Widget {
    public:
        using SubmitCallback = void (*)(void* context, core::StringView value);

        TextInput() { m_focusable = true; }

        void SetText(core::StringView text);
        [[nodiscard]] core::StringView Text() const { return m_text.View(); }
        void SetPlaceholder(core::StringView text) { m_placeholder.Assign(text); }
        void SetSubmitCallback(SubmitCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void Clear();

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size Measure(gfx::Size available) const override;
        void SetFocus(bool focused) override;

    private:
        core::BasicText<192> m_text{};
        core::BasicText<96> m_placeholder{};
        SubmitCallback m_callback = nullptr;
        void* m_context = nullptr;
        std::size_t m_cursor = 0;
    };

    /// Barre de progression 0..100.
    class ProgressBar final : public Widget {
    public:
        void SetValue(std::uint32_t value) { m_value = value > 100 ? 100 : value; }
        [[nodiscard]] std::uint32_t Value() const { return m_value; }

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size Measure(gfx::Size available) const override;

    private:
        std::uint32_t m_value = 0;
    };

    /// Liste selectionnable, avec defilement entier.
    class ListView final : public Widget {
    public:
        static constexpr std::size_t MAX_ITEMS = 32;
        using SelectionCallback = void (*)(void* context, std::size_t index,
                                           core::StringView value);

        ListView() { m_focusable = true; }

        bool AddItem(core::StringView text);
        void Clear();
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] std::size_t Selected() const { return m_selected; }
        void SetSelectionCallback(SelectionCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }

        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size Measure(gfx::Size available) const override;

    private:
        [[nodiscard]] std::size_t VisibleRows() const;
        void EnsureSelectionVisible();

        core::BasicText<80> m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::size_t m_scroll = 0;
        SelectionCallback m_callback = nullptr;
        void* m_context = nullptr;
    };

} /* namespace aura::ui */
