#pragma once

#include <windows.h>

namespace neurovision::desktop::style {

// Dimensions are expressed in 96 DPI units and scaled by the window.
inline constexpr UINT base_dpi = 96;
inline constexpr int window_width = 1110;
inline constexpr int window_height = 775;
inline constexpr int minimum_window_width = 1030;
inline constexpr int minimum_window_height = 738;
inline constexpr int header_height = 99;
inline constexpr int header_right_margin = 32;
inline constexpr int header_control_gap = 18;
inline constexpr int status_width = 176;
inline constexpr int status_height = 36;
inline constexpr int language_width = 180;
inline constexpr int language_label_height = 18;
inline constexpr int language_button_height = 34;
inline constexpr int language_label_gap = 4;
inline constexpr int header_logo_size = 56;
inline constexpr int panel_top = 117;
inline constexpr int panel_side_margin = 22;
inline constexpr int panel_bottom_margin = 19;
inline constexpr int sidebar_width = 264;
inline constexpr int sidebar_control_width = 223;
inline constexpr int panel_gap = 15;
inline constexpr int content_padding = 21;
inline constexpr int tab_width = 129;
inline constexpr int tab_gap = 10;
inline constexpr int tab_height = 39;
inline constexpr int button_radius = 13;
inline constexpr int card_radius = 18;
inline constexpr int regular_font_size = 15;
inline constexpr int heading_font_size = 17;
inline constexpr int display_font_size = 34;
inline constexpr int text_view_margin = 9;  // Inner padding of the read-only text panes.

inline constexpr COLORREF background = RGB(235, 241, 247);
inline constexpr COLORREF header_color = RGB(15, 27, 48);
inline constexpr COLORREF ink = RGB(18, 34, 55);
inline constexpr COLORREF muted = RGB(72, 92, 114);
inline constexpr COLORREF teal = RGB(0, 100, 83);
inline constexpr COLORREF white = RGB(255, 255, 255);
inline constexpr COLORREF line_color = RGB(207, 219, 230);
inline constexpr COLORREF stat_card_color = RGB(244, 248, 252);
inline constexpr COLORREF accent = RGB(125, 231, 204);
inline constexpr COLORREF pill_idle = RGB(38, 57, 82);
inline constexpr COLORREF pill_live = RGB(18, 74, 67);
inline constexpr COLORREF idle_indicator = RGB(158, 177, 200);
inline constexpr COLORREF language_button = RGB(29, 47, 71);
inline constexpr COLORREF language_button_pressed = RGB(38, 64, 89);
inline constexpr COLORREF language_outline = RGB(66, 87, 112);
inline constexpr COLORREF disabled_button = RGB(225, 235, 241);
inline constexpr COLORREF selected_button = RGB(215, 243, 236);
inline constexpr COLORREF pressed_secondary = RGB(202, 232, 226);
inline constexpr COLORREF pressed_primary = RGB(22, 68, 72);

}  // namespace neurovision::desktop::style
