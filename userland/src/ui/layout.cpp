#include "ui/layout.hpp"

#include "ui/widgets.hpp"

namespace aura::ui {

void ResolveFonts(Widget& root, std::int32_t base_font) {
    const auto resolve = [&](Widget& widget, std::int32_t parent_font,
                             const auto& self) -> void {
        WidgetStyle& style = widget.MutableStyle();
        LayoutContext context{};
        context.parent_font = parent_font;
        context.root_font = base_font;
        std::int32_t resolved = Resolve(style.font_size, context, parent_font);
        if (resolved <= 0) resolved = parent_font;
        const std::int32_t minimum =
            style.min_font_size.IsSet()
                ? Resolve(style.min_font_size, context, resolved)
                : 0;
        const std::int32_t maximum =
            style.max_font_size.IsSet()
                ? Resolve(style.max_font_size, context, resolved)
                : 0;
        if (minimum > 0 && resolved < minimum) resolved = minimum;
        if (maximum > 0 && resolved > maximum) resolved = maximum;
        style.resolved_font_size = resolved;
        widget.SetFontSize(resolved);
        for (std::size_t index = 0; index < widget.ChildCount(); ++index) {
            Widget* child = widget.ChildAt(index);
            if (child != nullptr) self(*child, resolved, self);
        }
    };
    resolve(root, base_font, resolve);
}

} /* namespace aura::ui */
