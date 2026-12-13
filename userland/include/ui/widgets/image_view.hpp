#pragma once

/**
 * @file image_view.hpp
 * @brief Widget `ImageView`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class ImageView : public Widget {
    public:
        enum class State : std::uint8_t { Empty, Loading, Ready, Error };
        void Load(aura::kernel::lib::StringView path) {
            m_path.Assign(path);
            m_state = path.Empty() ? State::Empty : State::Error;
        }
        [[nodiscard]] State GetState() const { return m_state; }
        void Fit() { m_scale = 1; }
        void SetScale(std::int32_t scale) { m_scale = scale < 10 ? 10 : scale; }
        void Rotate(std::int32_t quarters) { m_rotation = quarters & 3; }
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;

        AURA_DEFAULT_WIDGET_BUILDER(ImageView);
    private:
        aura::kernel::lib::BasicText<128> m_path{};
        State m_state = State::Empty;
        std::int32_t m_scale = 100;
        std::int32_t m_rotation = 0;
    };

} /* namespace aura::ui */
