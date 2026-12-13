#pragma once

/**
 * @file image.hpp
 * @brief Widget `Image`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Image : public Widget {
    public:
        void SetFile(aura::kernel::lib::StringView path) { m_path.Assign(path); }
        void SetFit(ImageFit fit) { m_fit = fit; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Image);
    private:
        aura::kernel::lib::BasicText<128> m_path{};
        ImageFit m_fit = ImageFit::Contain;
    };

} /* namespace aura::ui */
