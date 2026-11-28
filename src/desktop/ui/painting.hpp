#pragma once

#include "desktop/ui/controls.hpp"

#include <windows.h>

#include <string>

namespace neurovision::desktop {

void fill_rounded(HDC dc, RECT bounds, int radius, COLORREF fill, COLORREF outline);
void draw_centered(HDC dc, RECT bounds, const std::wstring& text, HFONT font, COLORREF color);

// Draws an owner-drawn button or the status pill in its look and state.
void paint_control(const DRAWITEMSTRUCT& item, Look look, ButtonState state, const Theme& theme);

// Prepares a label's device context for its tone and returns the brush for its background.
HBRUSH color_label(HDC dc, Tone tone, const Theme& theme);

}  // namespace neurovision::desktop
