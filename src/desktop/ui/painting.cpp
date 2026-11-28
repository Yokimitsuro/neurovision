#include "desktop/ui/painting.hpp"
#include "desktop/text/text_format.hpp"

namespace neurovision::desktop {
namespace {

using namespace style;

constexpr int status_dot_inset = 15;
constexpr int status_dot_size = 8;
constexpr int status_text_inset = status_dot_inset + status_dot_size + 4;
constexpr int button_text_inset = 8;
constexpr int language_text_inset = 24;
constexpr int chevron_offset = 16;
constexpr int chevron_half_width = 4;
constexpr int chevron_half_height = 2;
constexpr int focus_inset = 4;

void draw_focus(HDC dc, RECT bounds, const Scale& scale) {
    InflateRect(&bounds, -scale(focus_inset), -scale(focus_inset));
    DrawFocusRect(dc, &bounds);
}

// Filled buttons start actions; outlined secondary buttons switch views and options.
void paint_button(const DRAWITEMSTRUCT& item, bool secondary, ButtonState state, const Theme& theme) {
    const auto& scale = theme.scale();
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    FillRect(item.hDC, &item.rcItem, theme.panel());
    COLORREF fill = teal;
    if (disabled) {
        fill = disabled_button;
    } else if (secondary) {
        fill = state.selected ? selected_button : stat_card_color;
    } else if (state.active) {
        fill = header_color;
    }
    if (pressed && !disabled) {
        fill = secondary ? pressed_secondary : pressed_primary;
    }
    fill_rounded(item.hDC, item.rcItem, scale(button_radius), fill, secondary && !state.selected ? line_color : fill);
    RECT caption = item.rcItem;
    InflateRect(&caption, -scale(button_text_inset), 0);
    const auto color = disabled ? muted : (secondary ? ink : white);
    draw_centered(item.hDC, caption, control_text(item.hwndItem), theme.font(FontRole::heading), color);
    if (item.itemState & ODS_FOCUS) {
        draw_focus(item.hDC, item.rcItem, scale);
    }
}

// The language menu button sits on the dark header and shows a small chevron.
void paint_language_button(const DRAWITEMSTRUCT& item, const Theme& theme) {
    const auto& scale = theme.scale();
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    FillRect(item.hDC, &item.rcItem, theme.header());
    fill_rounded(item.hDC, item.rcItem, scale(button_radius), pressed ? language_button_pressed : language_button,
                 focused ? accent : language_outline);

    RECT caption = item.rcItem;
    InflateRect(&caption, -scale(language_text_inset), 0);
    draw_centered(item.hDC, caption, control_text(item.hwndItem), theme.font(FontRole::regular), white);

    const auto x = item.rcItem.right - scale(chevron_offset);
    const auto y = (item.rcItem.top + item.rcItem.bottom) / 2;
    const POINT chevron[]{{x - scale(chevron_half_width), y - scale(chevron_half_height)},
                          {x, y + scale(chevron_half_height)},
                          {x + scale(chevron_half_width), y - scale(chevron_half_height)}};
    const auto previous_pen = SelectObject(item.hDC, GetStockObject(DC_PEN));
    SetDCPenColor(item.hDC, accent);
    Polyline(item.hDC, chevron, ARRAYSIZE(chevron));
    SelectObject(item.hDC, previous_pen);
    if (focused && !(item.itemState & ODS_NOFOCUSRECT)) {
        draw_focus(item.hDC, item.rcItem, scale);
    }
}

// A rounded pill with a dot that lights up while a source is being observed.
void paint_status_pill(const DRAWITEMSTRUCT& item, bool live, const Theme& theme) {
    const auto& scale = theme.scale();
    const auto fill = live ? pill_live : pill_idle;
    const auto dot = live ? accent : idle_indicator;
    FillRect(item.hDC, &item.rcItem, theme.header());
    fill_rounded(item.hDC, item.rcItem, scale(status_height), fill, fill);
    const auto x = item.rcItem.left + scale(status_dot_inset);
    const auto diameter = scale(status_dot_size);
    const auto y = (item.rcItem.top + item.rcItem.bottom - diameter) / 2;
    fill_rounded(item.hDC, {x, y, x + diameter, y + diameter}, diameter, dot, dot);
    RECT caption = item.rcItem;
    InflateRect(&caption, -scale(status_text_inset), 0);
    draw_centered(item.hDC, caption, control_text(item.hwndItem), theme.font(FontRole::regular), white);
}

}  // namespace

void fill_rounded(HDC dc, RECT bounds, int radius, COLORREF fill, COLORREF outline) {
    const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, outline);
    RoundRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom, radius, radius);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}

void draw_centered(HDC dc, RECT bounds, const std::wstring& text, HFONT font, COLORREF color) {
    const auto previous_font = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &bounds,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, previous_font);
}

HBRUSH color_label(HDC dc, Tone tone, const Theme& theme) {
    struct Colors {
        COLORREF text, background;
        HBRUSH brush;
    };
    const auto colors = [&]() -> Colors {
        switch (tone) {
        case Tone::header: return {white, header_color, theme.header()};
        case Tone::muted: return {muted, white, theme.panel()};
        case Tone::positive: return {teal, white, theme.panel()};
        case Tone::card_label: return {muted, stat_card_color, theme.card()};
        case Tone::card_value: return {ink, stat_card_color, theme.card()};
        case Tone::body: break;
        }
        return {ink, white, theme.panel()};
    }();
    SetTextColor(dc, colors.text);
    SetBkColor(dc, colors.background);
    return colors.brush;
}

void paint_control(const DRAWITEMSTRUCT& item, Look look, ButtonState state, const Theme& theme) {
    switch (look) {
    case Look::status: paint_status_pill(item, state.active, theme); break;
    case Look::language: paint_language_button(item, theme); break;
    case Look::secondary: paint_button(item, true, state, theme); break;
    case Look::primary: paint_button(item, false, state, theme); break;
    }
}

}  // namespace neurovision::desktop
