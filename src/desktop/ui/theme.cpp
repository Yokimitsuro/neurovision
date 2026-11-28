#include "desktop/ui/theme.hpp"
#include "desktop/resources/resource.h"

#include <utility>

namespace neurovision::desktop {

Theme::Theme(HINSTANCE instance)
    : instance_(instance),
      background_(CreateSolidBrush(style::background)),
      header_(CreateSolidBrush(style::header_color)),
      panel_(CreateSolidBrush(style::white)),
      card_(CreateSolidBrush(style::stat_card_color)) {}

void Theme::set_dpi(UINT dpi) {
    scale_ = Scale(dpi);
    const auto font = [&](int size, int weight) {
        return Owned<HFONT>(CreateFontW(-scale_(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                                        L"Segoe UI"));
    };
    retired_fonts_ = std::exchange(fonts_, Fonts{font(style::regular_font_size, FW_NORMAL),
                                                 font(style::heading_font_size, FW_SEMIBOLD),
                                                 font(style::display_font_size, FW_SEMIBOLD)});
    const auto logo_size = scale_(style::header_logo_size);
    logo_.reset(static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(IDI_NEUROVISION), IMAGE_ICON,
                                              logo_size, logo_size, 0)));
}

HFONT Theme::font(FontRole role) const {
    switch (role) {
    case FontRole::heading: return fonts_.heading.get();
    case FontRole::display: return fonts_.display.get();
    case FontRole::regular: break;
    }
    return fonts_.regular.get();
}

}  // namespace neurovision::desktop
