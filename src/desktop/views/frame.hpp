#pragma once

#include "desktop/ui/style.hpp"

namespace neurovision::desktop {

// The window grid in 96-DPI units: a dark header across the top, a sidebar card on the left and a
// content card on the right. Views place their controls relative to these lines.
namespace grid {

using namespace style;

inline constexpr int sidebar_right = panel_side_margin + sidebar_width;
inline constexpr int content_card_left = sidebar_right + panel_gap;
inline constexpr int content_left = content_card_left + content_padding;
inline constexpr int content_top = panel_top + 16;
inline constexpr int sidebar_control_left = panel_side_margin + (sidebar_width - sidebar_control_width) / 2;
inline constexpr int header_center_y = header_height / 2 + 3;

}  // namespace grid

// The size of the client area, in 96-DPI units, when the views lay themselves out.
struct Frame {
    int width;
    int height;

    int content_width() const { return width - grid::content_left - style::panel_side_margin - style::content_padding; }
};

}  // namespace neurovision::desktop
