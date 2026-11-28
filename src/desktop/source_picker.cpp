#include "desktop/source_picker.hpp"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <vector>

namespace neurovision {
namespace {

constexpr int source_list = 101;

BOOL CALLBACK collect_window(HWND window, LPARAM data) {
    DWORD process = 0;
    DWORD cloaked = 0;
    GetWindowThreadProcessId(window, &process);
    DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
    const auto length = GetWindowTextLengthW(window);
    if (!process || process == GetCurrentProcessId() || cloaked || !IsWindowVisible(window) ||
        (style & WS_EX_TOOLWINDOW) || length <= 0) {
        return TRUE;
    }
    std::wstring title(static_cast<std::size_t>(length) + 1, L'\0');
    title.resize(GetWindowTextW(window, title.data(), length + 1));
    if (!title.empty()) {
        reinterpret_cast<std::vector<WindowTarget>*>(data)->push_back({window, process, std::move(title)});
    }
    return TRUE;
}

struct SourcePicker {
    Language language;
    Text title, hint, empty;
    std::vector<std::wstring> names;
    std::optional<std::size_t> selected;
};

INT_PTR CALLBACK source_dialog(HWND dialog, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_INITDIALOG) {
        auto& picker = *reinterpret_cast<SourcePicker*>(lparam);
        SetWindowLongPtrW(dialog, DWLP_USER, lparam);
        SetWindowTextW(dialog, translate(picker.language, picker.title));
        RECT bounds{};
        GetClientRect(dialog, &bounds);
        const auto scale = [dpi = GetDpiForWindow(dialog)](int value) { return MulDiv(value, dpi, 96); };
        const auto margin = scale(16);
        const auto width = bounds.right - 2 * margin;
        const auto buttons_y = bounds.bottom - scale(52);
        const auto top = scale(57);
        const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(dialog, GWLP_HINSTANCE));
        const auto make = [&](const wchar_t* type, const wchar_t* caption, DWORD style, int id,
                              int x, int y, int w, int h) {
            const auto control = CreateWindowExW(0, type, caption, WS_CHILD | WS_VISIBLE | style, x, y, w, h, dialog,
                                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance, nullptr);
            SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            return control;
        };
        make(L"STATIC", translate(picker.language, picker.names.empty() ? picker.empty : picker.hint),
             SS_LEFT, 0, margin, margin, width, top - margin);
        const auto list = make(L"LISTBOX", L"", WS_BORDER | WS_TABSTOP | WS_VSCROLL | WS_HSCROLL | LBS_NOTIFY |
                               LBS_NOINTEGRALHEIGHT, source_list, margin, top, width, buttons_y - top - margin);
        const auto dc = list ? GetDC(list) : nullptr;
        const auto previous_font = dc ? SelectObject(dc, GetStockObject(DEFAULT_GUI_FONT)) : nullptr;
        LONG max_title = 0;
        for (const auto& name : picker.names) {
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
            SIZE title{};
            if (dc && GetTextExtentPoint32W(dc, name.data(), static_cast<int>(name.size()), &title)) {
                max_title = std::max(max_title, title.cx);
            }
        }
        if (dc) {
            if (previous_font) SelectObject(dc, previous_font);
            ReleaseDC(list, dc);
        }
        SendMessageW(list, LB_SETHORIZONTALEXTENT, max_title + scale(12), 0);
        const auto button_width = scale(110);
        const auto button_height = scale(30);
        const auto button_left = (bounds.right - 2 * button_width - margin) / 2;
        const auto okay = make(L"BUTTON", translate(picker.language, Text::select_source), WS_TABSTOP | BS_DEFPUSHBUTTON,
                               IDOK, button_left, buttons_y, button_width, button_height);
        const auto cancel = make(L"BUTTON", translate(picker.language, Text::cancel_selection), WS_TABSTOP | BS_PUSHBUTTON,
                                 IDCANCEL, button_left + button_width + margin, buttons_y, button_width, button_height);
        if (!picker.names.empty() && list) {
            SendMessageW(list, LB_SETCURSEL, 0, 0);
            SetFocus(list);
        } else {
            EnableWindow(okay, FALSE);
            SetFocus(cancel);
        }
        return FALSE;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wparam) == IDCANCEL) {
            EndDialog(dialog, IDCANCEL);
            return TRUE;
        }
        if (LOWORD(wparam) == IDOK || (LOWORD(wparam) == source_list && HIWORD(wparam) == LBN_DBLCLK)) {
            auto& picker = *reinterpret_cast<SourcePicker*>(GetWindowLongPtrW(dialog, DWLP_USER));
            const auto selection = SendDlgItemMessageW(dialog, source_list, LB_GETCURSEL, 0, 0);
            if (selection >= 0 && static_cast<std::size_t>(selection) < picker.names.size()) {
                picker.selected = static_cast<std::size_t>(selection);
                EndDialog(dialog, IDOK);
            }
            return TRUE;
        }
    }
    return FALSE;
}

void show_sources(HWND owner, SourcePicker& picker) {
    struct alignas(DWORD) {
        DLGTEMPLATE dialog;
        WORD menu, dialog_class, caption;
    } const layout{{WS_POPUP | WS_CAPTION | WS_SYSMENU | DS_MODALFRAME | DS_CENTER, 0, 0, 0, 0, 320, 205}, 0, 0, 0};
    DialogBoxIndirectParamW(reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE)), &layout.dialog,
                            owner, source_dialog, reinterpret_cast<LPARAM>(&picker));
}

constexpr COLORREF transparent_pixel = RGB(1, 3, 7);
constexpr wchar_t overlay_class[] = L"NeuroVisionZonePicker";

struct RegionPicker {
    Language language;
    std::vector<RegionTarget> displays;
    std::vector<HWND> overlays;
    std::optional<RegionTarget> selected;
    HWND drag{};
    POINT start{};
    RECT area{};
    bool finished = false;
};

BOOL CALLBACK collect_display(HMONITOR monitor, HDC, RECT*, LPARAM data) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (GetMonitorInfoW(monitor, &info)) {
        reinterpret_cast<RegionPicker*>(data)->displays.push_back({monitor, info.rcMonitor, {}, info.szDevice});
    }
    return TRUE;
}

RECT drag_area(HWND overlay, const POINT& start) {
    RECT client{};
    POINT cursor{};
    GetClientRect(overlay, &client);
    GetCursorPos(&cursor);
    ScreenToClient(overlay, &cursor);
    cursor.x = std::clamp(cursor.x, 0L, client.right);
    cursor.y = std::clamp(cursor.y, 0L, client.bottom);
    return {std::min(start.x, cursor.x), std::min(start.y, cursor.y),
            std::max(start.x, cursor.x), std::max(start.y, cursor.y)};
}

void paint_overlay(HWND overlay, const RegionPicker& picker) {
    PAINTSTRUCT paint{};
    const auto dc = BeginPaint(overlay, &paint);
    RECT client{};
    GetClientRect(overlay, &client);
    SetDCBrushColor(dc, RGB(12, 26, 44));
    const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    FillRect(dc, &client, brush);
    if (picker.drag == overlay) {
        SetDCBrushColor(dc, transparent_pixel);
        FillRect(dc, &picker.area, brush);
        auto border = picker.area;
        InflateRect(&border, 1, 1);
        SetDCBrushColor(dc, RGB(100, 238, 190));
        FrameRect(dc, &border, brush);
    }
    const auto scale = [dpi = GetDpiForWindow(overlay)](int value) { return MulDiv(value, dpi, 96); };
    RECT banner{client.right / 2 - scale(300), scale(28), client.right / 2 + scale(300), scale(78)};
    SetDCBrushColor(dc, RGB(12, 26, 44));
    FillRect(dc, &banner, brush);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    const auto font = CreateFontW(-scale(20), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                  OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto previous = SelectObject(dc, font);
    DrawTextW(dc, translate(picker.language, Text::region_hint), -1, &banner, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    SelectObject(dc, previous);
    DeleteObject(font);
    EndPaint(overlay, &paint);
}

LRESULT CALLBACK overlay_proc(HWND overlay, UINT message, WPARAM wparam, LPARAM lparam) {
    if (message == WM_NCCREATE) {
        const auto parameters = reinterpret_cast<const CREATESTRUCTW*>(lparam)->lpCreateParams;
        SetWindowLongPtrW(overlay, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(parameters));
    }
    auto* picker = reinterpret_cast<RegionPicker*>(GetWindowLongPtrW(overlay, GWLP_USERDATA));
    if (!picker) return DefWindowProcW(overlay, message, wparam, lparam);
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint_overlay(overlay, *picker);
        return 0;
    case WM_LBUTTONDOWN:
        picker->drag = overlay;
        picker->start = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        picker->area = drag_area(overlay, picker->start);
        SetCapture(overlay);
        return 0;
    case WM_MOUSEMOVE:
        if (picker->drag == overlay) {
            picker->area = drag_area(overlay, picker->start);
            InvalidateRect(overlay, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (picker->drag == overlay) {
            auto area = drag_area(overlay, picker->start);
            picker->drag = nullptr;
            ReleaseCapture();
            if (area.right - area.left >= 8 && area.bottom - area.top >= 8) {
                const auto display = MonitorFromWindow(overlay, MONITOR_DEFAULTTONULL);
                for (const auto& target : picker->displays) {
                    if (target.monitor == display) {
                        OffsetRect(&area, target.display.left, target.display.top);
                        picker->selected = target;
                        picker->selected->selection = area;
                        picker->finished = true;
                        break;
                    }
                }
            }
            InvalidateRect(overlay, nullptr, FALSE);
        }
        return 0;
    case WM_CAPTURECHANGED:
        if (picker->drag == overlay) {
            picker->drag = nullptr;
            InvalidateRect(overlay, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) picker->finished = true;
        return 0;
    case WM_RBUTTONDOWN:
    case WM_CLOSE:
    case WM_DISPLAYCHANGE:
        picker->finished = true;
        return 0;
    }
    return DefWindowProcW(overlay, message, wparam, lparam);
}

}  // namespace

std::optional<WindowTarget> choose_window(HWND owner, Language language) {
    std::vector<WindowTarget> windows;
    EnumWindows(collect_window, reinterpret_cast<LPARAM>(&windows));
    std::ranges::sort(windows, [](const auto& a, const auto& b) {
        return CompareStringOrdinal(a.title.c_str(), -1, b.title.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    SourcePicker picker{language, Text::choose_window, Text::window_hint, Text::no_windows, {}, {}};
    for (const auto& window : windows) picker.names.push_back(window.title);
    show_sources(owner, picker);
    if (picker.selected) return std::move(windows[*picker.selected]);
    return {};
}

std::optional<CameraDevice> choose_camera(HWND owner, Language language) {
    SourcePicker picker{language, Text::choose_camera, Text::camera_hint, Text::no_cameras, {}, {}};
    std::vector<CameraDevice> cameras;
    try {
        cameras = camera_devices();
    } catch (const GraphicsError& error) {
        picker.empty = error.code() == E_ACCESSDENIED ? Text::camera_denied : Text::camera_failed;
    }
    for (std::size_t i = 0; i < cameras.size(); ++i) {
        auto& camera = cameras[i];
        if (camera.name.empty()) camera.name = translate(language, Text::camera_source) + std::wstring(L" ") + std::to_wstring(i + 1);
        picker.names.push_back(camera.name);
    }
    show_sources(owner, picker);
    if (picker.selected) return std::move(cameras[*picker.selected]);
    return {};
}

std::optional<RegionTarget> choose_region(HWND owner, Language language) {
    RegionPicker picker{language, {}, {}, {}};
    EnumDisplayMonitors(nullptr, nullptr, collect_display, reinterpret_cast<LPARAM>(&picker));
    const auto instance = reinterpret_cast<HINSTANCE>(GetWindowLongPtrW(owner, GWLP_HINSTANCE));
    WNDCLASSW type{};
    type.lpfnWndProc = overlay_proc;
    type.hInstance = instance;
    type.lpszClassName = overlay_class;
    type.hCursor = LoadCursorW(nullptr, IDC_CROSS);
    if (!RegisterClassW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return {};
    POINT cursor{};
    GetCursorPos(&cursor);
    HWND focus{};
    for (const auto& target : picker.displays) {
        const auto& area = target.display;
        const auto overlay = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, overlay_class,
                                             translate(language, Text::choose_region), WS_POPUP,
                                             area.left, area.top, area.right - area.left, area.bottom - area.top,
                                             owner, nullptr, instance, &picker);
        if (!overlay) continue;
        picker.overlays.push_back(overlay);
        SetLayeredWindowAttributes(overlay, transparent_pixel, 155, LWA_COLORKEY | LWA_ALPHA);
        if (PtInRect(&area, cursor)) focus = overlay;
    }
    if (picker.overlays.empty()) return {};
    EnableWindow(owner, FALSE);
    for (const auto overlay : picker.overlays) {
        ShowWindow(overlay, SW_SHOWNOACTIVATE);
    }
    SetForegroundWindow(focus ? focus : picker.overlays.front());
    MSG message{};
    while (!picker.finished) {
        const auto result = GetMessageW(&message, nullptr, 0, 0);
        if (result <= 0) {
            if (result == 0) PostQuitMessage(static_cast<int>(message.wParam));
            break;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    for (const auto overlay : picker.overlays) {
        DestroyWindow(overlay);
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    DwmFlush();
    return picker.selected;
}

}  // namespace neurovision
