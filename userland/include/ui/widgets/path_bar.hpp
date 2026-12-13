#pragma once

/**
 * @file path_bar.hpp
 * @brief Widget `PathBar`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class PathBar : public Widget {
    public:
        using Callback = void (*)(void* context, aura::kernel::lib::StringView path);
        void SetPath(aura::kernel::lib::StringView path) { m_path.Assign(path); }
        [[nodiscard]] aura::kernel::lib::StringView Path() const { return m_path.View(); }
        void SetCallback(Callback callback, void* context) {
            m_callback = callback;
            m_context = context;
        }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        bool OnEvent(const Event& event) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(PathBar);
    private:
        aura::kernel::lib::BasicText<256> m_path{"/"};
        Callback m_callback = nullptr;
        void* m_context = nullptr;
    };

} /* namespace aura::ui */
