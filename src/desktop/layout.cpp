#include "desktop/desktop_ui.hpp"
#include "desktop/preferences.hpp"
#include "desktop/read_only_text.hpp"
#include "desktop/resource.h"
#include "desktop/text_format.hpp"

#include <windowsx.h>

#include <algorithm>
#include <utility>

namespace neurovision::desktop {

using namespace style;

namespace {

constexpr int sidebar_right = panel_side_margin + sidebar_width;
constexpr int main_panel_left = sidebar_right + panel_gap;
constexpr int content_left = main_panel_left + content_padding;
constexpr int content_top = panel_top + 16;
constexpr int sidebar_control_left = panel_side_margin + (sidebar_width - sidebar_control_width) / 2;
constexpr int header_button_center_y = header_height / 2 + 3;
constexpr int language_button_top = header_button_center_y - language_button_height / 2;
constexpr int language_label_top = language_button_top - language_label_gap - language_label_height;
constexpr int tab_group_width = 3 * tab_width + 2 * tab_gap;
constexpr int history_header_top = content_top + tab_height + 42;
constexpr int text_filter_width = 118;
constexpr int marks_filter_width = 144;
constexpr int filter_gap = 10;
constexpr int details_bottom_margin = 37;
constexpr int details_height = 98;
constexpr int details_gap = 47;
constexpr int status_dot_inset = 15;
constexpr int status_dot_size = 8;
constexpr int status_text_inset = status_dot_inset + status_dot_size + 4;

void rounded(HDC dc, RECT bounds, int radius, COLORREF fill, COLORREF outline) {
    const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto pen = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, outline);
    RoundRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom, radius, radius);
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}

void centered_caption(HDC dc, RECT bounds, const std::wstring& text, HFONT font, COLORREF color) {
    const auto previous_font = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &bounds,
              DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(dc, previous_font);
}

}  // namespace

HWND DesktopUi::control(const wchar_t* type, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
}

void DesktopUi::create_controls() {
    language_preference_ = read_language_preference(preferences_path());
    language_ = language_preference_.value_or(system_ui_language());
    title_ = control(L"STATIC", L"NeuroVision");
    subtitle_ = control(L"STATIC", L"");
    status_ = control(L"STATIC", L"", SS_OWNERDRAW);
    language_label_ = control(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE);
    language_control_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, language_id);
    source_title_ = control(L"STATIC", L"");
    monitor_ = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, monitor_id);
    read_ = control(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, read_id);
    Button_SetCheck(read_, BST_CHECKED);
    start_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, start_id);
    assistant_switch_ = control(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, assistant_id);
    connections_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, connections_id);
    resolution_ = control(L"STATIC", L"");
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        stat_labels_[row] = control(L"STATIC", L"", SS_LEFTNOWORDWRAP);
        stat_values_[row] = control(L"STATIC", L"", SS_RIGHT);
    }
    reader_status_ = control(L"STATIC", L"");
    local_status_ = control(L"STATIC", L"");
    timeline_tab_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, timeline_id);
    memory_tab_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, memory_id);
    assistant_tab_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, assistant_tab_id);
    filter_ = control(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, filter_id);
    marks_filter_ = control(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, marks_id);
    history_ = control(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | LVS_REPORT | LVS_SINGLESEL |
                                               LVS_SHOWSELALWAYS | LVS_OWNERDATA | LVS_NOSORTHEADER, history_id);
    ListView_SetExtendedListViewStyle(history_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetTextColor(history_, ink);
    ListView_SetTextBkColor(history_, white);
    ListView_SetBkColor(history_, white);
    int column = 0;
    for (const auto key : {Text::time, Text::activity, Text::event_evidence}) {
        LVCOLUMNW info{};
        info.mask = LVCF_TEXT | LVCF_WIDTH;
        info.pszText = const_cast<wchar_t*>(t(key));
        info.cx = 100;
        ListView_InsertColumn(history_, column++, &info);
    }
    details_title_ = control(L"STATIC", L"");
    constexpr DWORD read_only = WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;
    details_ = control(L"EDIT", L"", read_only);
    memory_title_ = control(L"STATIC", L"");
    memory_hint_ = control(L"STATIC", L"");
    range_label_ = control(L"STATIC", L"");
    range_ = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, range_id);
    query_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, query_id);
    report_ = control(L"EDIT", L"", read_only);
    alerts_title_ = control(L"STATIC", L"");
    provider_label_ = control(L"STATIC", L"");
    provider_control_ = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, provider_id);
    mode_label_ = control(L"STATIC", L"");
    mode_control_ = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST);
    constexpr DWORD input = WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL;
    endpoint_label_ = control(L"STATIC", L"");
    endpoint_ = control(L"EDIT", L"", input);
    model_label_ = control(L"STATIC", L"");
    model_ = control(L"EDIT", L"", input);
    key_label_ = control(L"STATIC", L"");
    key_ = control(L"EDIT", L"", input | ES_PASSWORD);
    SendMessageW(endpoint_, EM_LIMITTEXT, 768, 0);
    SendMessageW(model_, EM_LIMITTEXT, 160, 0);
    SendMessageW(key_, EM_LIMITTEXT, 640, 0);
    alerts_hint_ = control(L"STATIC", L"");
    test_button_ = control(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, test_connection_id);
    test_result_ = control(L"STATIC", L"");
    alerts_view_ = control(L"EDIT", L"", read_only);
    for (const auto pane : {details_, report_, alerts_view_}) {
        keep_dialog_keys(pane);
    }
    connections_title_ = control(L"STATIC", L"");
    connections_hint_ = control(L"STATIC", L"");
    share_ = control(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, share_id);
    share_hint_ = control(L"STATIC", L"");
    share_visual_ = control(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, visual_id);
    share_visual_hint_ = control(L"STATIC", L"");
    set_fonts();
    populate_monitors();
    refresh_labels();
    show_view(View::timeline);
    SetTimer(window_, update_timer_id, update_interval_ms, nullptr);
}

void DesktopUi::set_fonts() {
    const auto font = [&](int size, int weight) {
        return CreateFontW(-scaled(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                           OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    };
    const auto old_regular = std::exchange(regular_, font(15, FW_NORMAL));
    const auto old_heading = std::exchange(heading_, font(17, FW_SEMIBOLD));
    const auto old_display = std::exchange(display_, font(34, FW_SEMIBOLD));
    for (const auto child : {subtitle_, status_, monitor_, read_, start_, share_, share_visual_, assistant_switch_, resolution_, reader_status_,
                             filter_, marks_filter_, history_, details_, language_label_, language_control_, local_status_,
                             memory_hint_, range_label_, range_, report_, alerts_hint_, alerts_view_, provider_label_,
                             provider_control_, mode_label_, mode_control_, endpoint_label_, endpoint_, model_label_, model_, key_label_, key_,
                             connections_hint_, share_hint_, share_visual_hint_, test_result_}) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(regular_), TRUE);
    }
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        SendMessageW(stat_labels_[row], WM_SETFONT, reinterpret_cast<WPARAM>(regular_), TRUE);
        SendMessageW(stat_values_[row], WM_SETFONT, reinterpret_cast<WPARAM>(regular_), TRUE);
    }
    for (const auto child : {source_title_, timeline_tab_, memory_tab_, assistant_tab_, details_title_, memory_title_, query_, alerts_title_,
                             connections_, connections_title_, test_button_}) {
        SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(heading_), TRUE);
    }
    if (header_logo_) DestroyIcon(header_logo_);
    const auto logo_size = scaled(header_logo_size);
    header_logo_ = static_cast<HICON>(LoadImageW(instance_, MAKEINTRESOURCEW(IDI_NEUROVISION),
                                                IMAGE_ICON, logo_size, logo_size, 0));
    SendMessageW(title_, WM_SETFONT, reinterpret_cast<WPARAM>(display_), TRUE);
    for (const auto child : {report_, details_, alerts_view_}) {
        SendMessageW(child, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(scaled(9), scaled(9)));
    }
    for (const auto old : {old_regular, old_heading, old_display}) {
        if (old) {
            DeleteObject(old);
        }
    }
}

void DesktopUi::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const int width = MulDiv(client.right, base_dpi, static_cast<int>(dpi_));
    const int height = MulDiv(client.bottom, base_dpi, static_cast<int>(dpi_));
    const auto place = [&](HWND child, int x, int y, int w, int h) {
        MoveWindow(child, scaled(x), scaled(y), scaled(std::max(0, w)), scaled(std::max(0, h)), TRUE);
    };
    const int content = content_left;
    const int content_width = width - content - panel_side_margin - content_padding;
    const int language_left = width - header_right_margin - language_width;
    const int status_left = language_left - header_control_gap - status_width;
    place(title_, 85, 15, 352, 46);
    place(subtitle_, 87, 61, 332, 25);
    place(status_, status_left, header_button_center_y - status_height / 2, status_width, status_height);
    place(language_label_, language_left, language_label_top, language_width, language_label_height);
    place(language_control_, language_left, language_button_top, language_width, language_button_height);

    place(source_title_, sidebar_control_left, 137, sidebar_control_width, 25);
    place(monitor_, sidebar_control_left, 170, sidebar_control_width, 220);
    place(read_, sidebar_control_left, 211, sidebar_control_width, 26);
    place(start_, sidebar_control_left, 252, sidebar_control_width, 45);
    place(assistant_switch_, sidebar_control_left, 306, sidebar_control_width, 26);
    place(connections_, sidebar_control_left, 345, sidebar_control_width, 35);
    place(resolution_, sidebar_control_left, 395, sidebar_control_width, 44);
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        const auto y = 454 + static_cast<int>(row) * 26;
        place(stat_labels_[row], 53, y, 124, 22);
        place(stat_values_[row], 180, y, 76, 22);
    }
    place(local_status_, sidebar_control_left, height - 135, sidebar_control_width, 23);
    place(reader_status_, sidebar_control_left, height - 105, sidebar_control_width, 67);

    int tab_left = content + (content_width - tab_group_width) / 2;
    for (const auto tab : {timeline_tab_, memory_tab_, assistant_tab_}) {
        place(tab, tab_left, content_top, tab_width, tab_height);
        tab_left += tab_width + tab_gap;
    }
    constexpr int filter_height = 26;
    const int filters_y = history_header_top - filter_height - 5;
    const auto marks_filter_left = content + content_width - marks_filter_width;
    place(filter_, marks_filter_left - filter_gap - text_filter_width, filters_y, text_filter_width, filter_height);
    place(marks_filter_, marks_filter_left, filters_y, marks_filter_width, filter_height);
    const int details_y = height - details_bottom_margin - details_height;
    place(history_, content, history_header_top, content_width, details_y - details_gap - history_header_top);
    ListView_SetColumnWidth(history_, 0, scaled(104));
    ListView_SetColumnWidth(history_, 1, scaled(184));
    ListView_SetColumnWidth(history_, 2, scaled(std::max(100, content_width - 311)));
    place(details_title_, content, details_y - 30, 270, 25);
    place(details_, content, details_y, content_width, details_height);
    place(memory_title_, content, 200, content_width, 27);
    place(connections_title_, content, 200, content_width, 27);
    place(connections_hint_, content, 234, content_width, 47);
    place(share_, content, 293, content_width, 26);
    place(share_hint_, content + 20, 323, content_width - 20, 44);
    place(share_visual_, content, 384, content_width, 26);
    place(share_visual_hint_, content + 20, 414, content_width - 20, 44);
    place(memory_hint_, content, 234, content_width, 45);
    place(range_label_, content, 284, 196, 20);
    place(range_, content, 309, 203, 134);
    place(query_, content + 220, 303, 168, 36);
    place(report_, content, 357, content_width, height - 394);
    place(alerts_title_, content, 200, content_width - 205, 28);
    place(test_button_, content + content_width - 190, 192, 190, 36);
    place(provider_label_, content, 235, 225, 20);
    place(provider_control_, content, 258, 225, 148);
    place(mode_label_, content + 243, 235, 245, 20);
    place(mode_control_, content + 243, 258, 245, 108);
    const bool compatible = assistant_provider_ == AssistantProvider::compatible;
    const bool credentials = compatible || assistant_provider_ == AssistantProvider::claude;
    const int endpoint_width = content_width - 344;
    const int model_offset = compatible ? endpoint_width + 16 : 0;
    const int model_width = compatible ? 164 : 225;
    const int key_offset = model_offset + model_width + 16;
    place(endpoint_label_, content, 296, endpoint_width, 19);
    place(endpoint_, content, 319, endpoint_width, 26);
    place(model_label_, content + model_offset, 296, model_width, 19);
    place(model_, content + model_offset, 319, model_width, 26);
    place(key_label_, content + key_offset, 296, content_width - key_offset, 19);
    place(key_, content + key_offset, 319, content_width - key_offset, 26);
    const int hint_y = credentials ? 362 : 303;
    const int alerts_y = hint_y + 94;
    place(alerts_hint_, content, hint_y, content_width, 48);
    place(test_result_, content, hint_y + 50, content_width, 41);
    place(alerts_view_, content, alerts_y, content_width, height - alerts_y - 37);
    InvalidateRect(window_, nullptr, FALSE);
}

void DesktopUi::paint() {
    PAINTSTRUCT paint_state{};
    const auto dc = BeginPaint(window_, &paint_state);
    RECT client{};
    GetClientRect(window_, &client);
    FillRect(dc, &client, base_);
    const RECT title_area{0, 0, client.right, scaled(header_height)};
    const RECT sidebar{scaled(panel_side_margin), scaled(panel_top), scaled(sidebar_right), client.bottom - scaled(panel_bottom_margin)};
    const RECT main{scaled(main_panel_left), scaled(panel_top), client.right - scaled(panel_side_margin),
                    client.bottom - scaled(panel_bottom_margin)};
    FillRect(dc, &title_area, header_);
    rounded(dc, sidebar, scaled(card_radius), white, line_color);
    rounded(dc, main, scaled(card_radius), white, line_color);
    rounded(dc, {scaled(41), scaled(443), scaled(268), scaled(539)}, scaled(button_radius), stat_card_color, line_color);

    if (header_logo_) {
        DrawIconEx(dc, scaled(19), scaled((header_height - header_logo_size) / 2), header_logo_,
                   scaled(header_logo_size), scaled(header_logo_size), 0, nullptr, DI_NORMAL);
    }

    EndPaint(window_, &paint_state);
}

void DesktopUi::paint_capture_status(const DRAWITEMSTRUCT& item) {
    const bool live = state_ == CaptureState::observing;
    const auto fill = live ? pill_live : pill_idle;
    const auto dot = live ? accent : idle_indicator;
    FillRect(item.hDC, &item.rcItem, header_);
    rounded(item.hDC, item.rcItem, scaled(status_height), fill, fill);
    const auto x = item.rcItem.left + scaled(status_dot_inset);
    const auto diameter = scaled(status_dot_size);
    const auto y = (item.rcItem.top + item.rcItem.bottom - diameter) / 2;
    rounded(item.hDC, {x, y, x + diameter, y + diameter}, diameter, dot, dot);
    RECT caption = item.rcItem;
    InflateRect(&caption, -scaled(status_text_inset), 0);
    centered_caption(item.hDC, caption, control_text(status_), regular_, white);
}

void DesktopUi::paint_language_button(const DRAWITEMSTRUCT& item) {
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = (item.itemState & ODS_FOCUS) != 0;
    FillRect(item.hDC, &item.rcItem, header_);
    rounded(item.hDC, item.rcItem, scaled(button_radius), pressed ? language_button_pressed : language_button,
            focused ? accent : language_outline);

    RECT caption = item.rcItem;
    InflateRect(&caption, -scaled(24), 0);
    centered_caption(item.hDC, caption, control_text(item.hwndItem), regular_, white);

    const auto x = item.rcItem.right - scaled(16);
    const auto y = (item.rcItem.top + item.rcItem.bottom) / 2;
    const POINT chevron[]{{x - scaled(4), y - scaled(2)}, {x, y + scaled(2)}, {x + scaled(4), y - scaled(2)}};
    const auto previous_pen = SelectObject(item.hDC, GetStockObject(DC_PEN));
    SetDCPenColor(item.hDC, accent);
    Polyline(item.hDC, chevron, ARRAYSIZE(chevron));
    SelectObject(item.hDC, previous_pen);
    if (focused && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem;
        InflateRect(&focus, -scaled(4), -scaled(4));
        DrawFocusRect(item.hDC, &focus);
    }
}

void DesktopUi::paint_button(const DRAWITEMSTRUCT& item) {
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool secondary = item.hwndItem == timeline_tab_ || item.hwndItem == memory_tab_ ||
                           item.hwndItem == assistant_tab_ || item.hwndItem == connections_ || item.hwndItem == test_button_;
    const bool selected = (item.hwndItem == timeline_tab_ && view_ == View::timeline) ||
                          (item.hwndItem == memory_tab_ && view_ == View::memory) ||
                          (item.hwndItem == assistant_tab_ && view_ == View::assistant) ||
                          (item.hwndItem == connections_ && (view_ == View::connections || feed_.enabled() || visual_feed_.enabled()));
    FillRect(item.hDC, &item.rcItem, panel_);
    COLORREF fill = teal;
    if (disabled) {
        fill = disabled_button;
    } else if (secondary) {
        fill = selected ? selected_button : stat_card_color;
    } else if (item.hwndItem == start_ && observer_.joinable()) {
        fill = header_color;
    }
    if (pressed && !disabled) {
        fill = secondary ? pressed_secondary : pressed_primary;
    }
    rounded(item.hDC, item.rcItem, scaled(button_radius), fill, secondary && !selected ? line_color : fill);
    RECT bounds = item.rcItem;
    InflateRect(&bounds, -scaled(8), 0);
    centered_caption(item.hDC, bounds, control_text(item.hwndItem), heading_, disabled ? muted : (secondary ? ink : white));
    if (item.itemState & ODS_FOCUS) {
        bounds = item.rcItem;
        InflateRect(&bounds, -scaled(4), -scaled(4));
        DrawFocusRect(item.hDC, &bounds);
    }
}

void DesktopUi::show_view(View view) {
    view_ = view;
    for (const auto child : {filter_, marks_filter_, history_, details_title_, details_}) {
        ShowWindow(child, view == View::timeline ? SW_SHOW : SW_HIDE);
    }
    for (const auto child : {memory_title_, memory_hint_, range_label_, range_, query_, report_}) {
        ShowWindow(child, view == View::memory ? SW_SHOW : SW_HIDE);
    }
    for (const auto child : {connections_title_, connections_hint_, share_, share_hint_, share_visual_, share_visual_hint_}) {
        ShowWindow(child, view == View::connections ? SW_SHOW : SW_HIDE);
    }
    refresh_assistant_controls();
    InvalidateRect(timeline_tab_, nullptr, FALSE);
    InvalidateRect(memory_tab_, nullptr, FALSE);
    InvalidateRect(assistant_tab_, nullptr, FALSE);
    InvalidateRect(connections_, nullptr, FALSE);
    InvalidateRect(window_, nullptr, FALSE);
}

}  // namespace neurovision::desktop
