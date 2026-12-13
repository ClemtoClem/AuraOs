#pragma once

/**
 * @file digits.hpp
 * @brief Widget `Digits`.
 */

#include "ui/widgets/base.hpp"

namespace aura::ui {

    class Digits : public Widget {
    public:
        void SetFormat(aura::kernel::lib::StringView format) { m_format.Assign(format); }
        void SetText(aura::kernel::lib::StringView text) { m_text.Assign(text); }
        void SetInt(std::int64_t value);
        void SetMilli(std::int32_t value);
        void SetScroll(bool) {}
        void SetAutoPoint(bool) {}
        void Draw(gfx::Canvas& canvas, const Theme& theme) override;
        [[nodiscard]] gfx::Size<std::int32_t> Measure(gfx::Size<std::int32_t> available) const override;

        AURA_DEFAULT_WIDGET_BUILDER(Digits);
    private:
        aura::kernel::lib::BasicText<32> m_format{"----"};
        aura::kernel::lib::BasicText<32> m_text{};
    };

} /* namespace aura::ui */
