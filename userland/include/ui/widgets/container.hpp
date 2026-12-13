#pragma once

/**
 * @file container.hpp
 * @brief Widget `Container`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    // ========================================================================
    // CONTENEURS
    // ========================================================================

    class Container : public Widget {
    public:
        static constexpr std::size_t MAX_CHILDREN = 24;
        enum class Direction : std::uint8_t { Vertical, Horizontal };

        explicit Container(Direction direction = Direction::Vertical)
            : m_direction(direction) {
            m_style.padding = 0;
        }

        bool Add(Widget& child);
        bool AddChild(Widget& child) override { return Add(child); }
        void ClearChildren();
        void Arrange(gfx::Rect<std::int32_t> bounds) override;
        void ArrangeWithContext(gfx::Rect<std::int32_t> bounds,
                                const LayoutContext& context) override;
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        [[nodiscard]] std::size_t ChildCount() const override { return m_count; }
        [[nodiscard]] Widget* ChildAt(std::size_t index) const override {
            return index < m_count ? m_children[index] : nullptr;
        }
        void SetPadding(std::int32_t padding) {
            m_style.padding = padding;
            InvalidateLayout();
        }
        void SetGap(std::int32_t gap) {
            m_style.gap = gap;
            InvalidateLayout();
        }
        void SetDirection(Direction direction) {
            m_direction = direction;
            InvalidateLayout();
        }
        void SetScrollY(std::int32_t offset) {
            m_style.scroll_y = offset < 0 ? 0 : offset;
            InvalidateLayout();
        }
        [[nodiscard]] std::int32_t ScrollY() const { return m_style.scroll_y; }
        [[nodiscard]] std::int32_t ContentHeight() const { return m_content_height; }
        [[nodiscard]] Direction GetDirection() const { return m_direction; }

        class Builder : public ::aura::ui::Builder {
        public:
            Builder(Container& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Direction(Direction direction) {
                m_self.SetDirection(direction);
                return *this;
            }
            Builder& Add(Widget& child) {
                (void)m_self.Add(child);
                return *this;
            }
            Builder& Padding(std::int32_t value) {
                m_self.SetPadding(value);
                return *this;
            }
            Builder& Gap(std::int32_t value) {
                m_self.SetGap(value);
                return *this;
            }
        private:
            Container& m_self;
        };

    protected:
        void ArrangeChildren(gfx::Rect<std::int32_t> content);
        void ArrangeScrolled(gfx::Rect<std::int32_t> content);
        Widget* m_children[MAX_CHILDREN]{};
        std::size_t m_count = 0;
        Direction m_direction = Direction::Vertical;
        LayoutContext m_context{};
        std::int32_t m_content_height = 0;
    };

} /* namespace aura::ui */
