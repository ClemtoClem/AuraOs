#pragma once

/**
 * @file list_view.hpp
 * @brief Widget `ListView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class ListView : public Widget {
    public:
        static constexpr std::size_t MAX_ITEMS = 32;
        using SelectionCallback = void (*)(void* context, std::size_t index,
                                           aura::kernel::lib::StringView value);
        ListView() { m_focusable = true; }
        bool AddItem(aura::kernel::lib::StringView text);
        void Clear();
        [[nodiscard]] std::size_t Count() const { return m_count; }
        [[nodiscard]] std::size_t Selected() const { return m_selected; }
        void SetSelectionCallback(SelectionCallback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void SetScroll(std::int32_t offset) { m_scroll = offset; }
        [[nodiscard]] std::int32_t Scroll() const { return m_scroll; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;
        class Builder : public ::aura::ui::Builder {
        public:
            Builder(ListView& widget, const Theme& theme)
                : ::aura::ui::Builder(widget, theme), m_self(widget) {}
            Builder& Add(aura::kernel::lib::StringView item) {
                (void)m_self.AddItem(item);
                return *this;
            }
            Builder& OnSelect(ListView::SelectionCallback callback, void* context) {
                m_self.SetSelectionCallback(callback, context);
                return *this;
            }
        private:
            ListView& m_self;
        };
    private:
        [[nodiscard]] std::size_t VisibleRows() const;
        void EnsureSelectionVisible();
        aura::kernel::lib::BasicText<96> m_items[MAX_ITEMS]{};
        std::size_t m_count = 0;
        std::size_t m_selected = 0;
        std::int32_t m_scroll = 0;
        SelectionCallback m_callback = nullptr;
        void* m_context = nullptr;
    };

    using List = ListView;

} /* namespace aura::ui */
