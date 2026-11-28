#include "desktop/ui/controls.hpp"
#include "desktop/ui/read_only_text.hpp"

#include <commctrl.h>

#include <algorithm>

namespace neurovision::desktop {

HWND Controls::create(const wchar_t* type, const wchar_t* text, DWORD style, int id, Entry entry) {
    const auto control = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, parent_,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
    entries_[control] = entry;
    return control;
}

HWND Controls::label(Tone tone, FontRole font, DWORD style, const wchar_t* text) {
    return create(L"STATIC", text, style, 0, {.font = font, .tone = tone});
}

HWND Controls::checkbox(int id) {
    return create(L"BUTTON", L"", WS_TABSTOP | BS_AUTOCHECKBOX, id, {});
}

HWND Controls::drop_list(int id, DWORD style) {
    return create(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | style, id, {});
}

HWND Controls::button(Look look, int id) {
    return create(L"BUTTON", L"", WS_TABSTOP | BS_OWNERDRAW, id, {.font = FontRole::heading, .look = look});
}

HWND Controls::status_pill() {
    return create(L"STATIC", L"", SS_OWNERDRAW, 0, {.look = Look::status});
}

HWND Controls::text_box(UINT limit, DWORD style) {
    const auto control = create(L"EDIT", L"", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL | style, 0, {});
    SendMessageW(control, EM_LIMITTEXT, limit, 0);
    return control;
}

HWND Controls::text_view() {
    constexpr DWORD read_only = WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL;
    const auto control = create(L"EDIT", L"", read_only, 0, {.padded = true});
    keep_dialog_keys(control);
    return control;
}

HWND Controls::list_view(int id, DWORD style) {
    return create(WC_LISTVIEWW, L"", WS_TABSTOP | WS_BORDER | style, id, {});
}

Controls::Entry* Controls::find(HWND control) {
    const auto entry = entries_.find(control);
    return entry == entries_.end() ? nullptr : &entry->second;
}

const Controls::Entry* Controls::find(HWND control) const {
    const auto entry = entries_.find(control);
    return entry == entries_.end() ? nullptr : &entry->second;
}

void Controls::set_tone(HWND control, Tone tone) {
    if (auto* entry = find(control)) entry->tone = tone;
}

Tone Controls::tone(HWND control) const {
    const auto* entry = find(control);
    return entry ? entry->tone : Tone::body;
}

std::optional<Look> Controls::look(HWND control) const {
    const auto* entry = find(control);
    return entry ? entry->look : std::nullopt;
}

ButtonState Controls::state(HWND control) const {
    const auto* entry = find(control);
    return entry ? entry->state : ButtonState{};
}

void Controls::set_selected(HWND control, bool selected) {
    if (auto* entry = find(control); entry && entry->state.selected != selected) {
        entry->state.selected = selected;
        InvalidateRect(control, nullptr, FALSE);
    }
}

void Controls::set_active(HWND control, bool active) {
    if (auto* entry = find(control); entry && entry->state.active != active) {
        entry->state.active = active;
        InvalidateRect(control, nullptr, FALSE);
    }
}

void Controls::apply_fonts(const Theme& theme) const {
    const auto margin = theme.scale()(style::text_view_margin);
    for (const auto& [control, entry] : entries_) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(theme.font(entry.font)), TRUE);
        if (entry.padded) {
            SendMessageW(control, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
        }
    }
}

void Placer::operator()(HWND control, int x, int y, int width, int height) const {
    MoveWindow(control, scale_(x), scale_(y), scale_(std::max(0, width)), scale_(std::max(0, height)), TRUE);
}

void show_controls(std::initializer_list<HWND> controls, bool visible) {
    for (const auto control : controls) {
        ShowWindow(control, visible ? SW_SHOW : SW_HIDE);
    }
}

}  // namespace neurovision::desktop
