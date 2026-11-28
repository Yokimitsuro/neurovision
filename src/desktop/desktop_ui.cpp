#include "desktop/desktop_ui.hpp"
#include "desktop/choices.hpp"
#include "desktop/resource.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <memory>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace neurovision::desktop {

using namespace style;

LRESULT DesktopUi::handle(UINT message, WPARAM wparam, LPARAM lparam) {
    // Explorer broadcasts this after it restarts; its notification area forgot every icon.
    static const UINT taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (message == taskbar_created && taskbar_created) {
        if (tray_present_) {
            add_tray_icon();
        }
        return 0;
    }
    switch (message) {
    case WM_DISPLAYCHANGE:
        // A running session keeps its monitor; the list is refreshed once it ends.
        monitors_changed_ = true;
        if (!observer_.joinable()) {
            refresh_monitors();
        }
        return 0;
    case WM_CREATE:
        dpi_ = GetDpiForWindow(window_);
        create_controls();
        return 0;
    case WM_SIZE:
        if (history_) {
            layout();
        }
        return 0;
    case WM_GETMINMAXINFO: {
        auto& bounds = *reinterpret_cast<MINMAXINFO*>(lparam);
        bounds.ptMinTrackSize = {scaled(minimum_window_width), scaled(minimum_window_height)};
        return 0;
    }
    case WM_DPICHANGED: {
        dpi_ = HIWORD(wparam);
        const auto& rect = *reinterpret_cast<const RECT*>(lparam);
        SetWindowPos(window_, nullptr, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        set_fonts();
        layout();
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(wparam) == BN_CLICKED) {
            switch (LOWORD(wparam)) {
            case start_id: observer_.joinable() ? stop() : start(); break;
            case language_id: choose_language(); break;
            case share_id: toggle_feed(); break;
            case visual_id: toggle_visual(); break;
            case assistant_id:
                if (Button_GetCheck(assistant_switch_) == BST_CHECKED) {
                    show_view(View::assistant);
                    if (observer_.joinable() && !stopping_ && !window_paused_) {
                        start_assistant();
                    }
                } else {
                    stop_assistant();
                    refresh_status();
                    render_alerts();
                }
                break;
            case filter_id:
                if (Button_GetCheck(filter_) == BST_CHECKED) Button_SetCheck(marks_filter_, BST_UNCHECKED);
                render_rows();
                break;
            case marks_id:
                if (Button_GetCheck(marks_filter_) == BST_CHECKED) Button_SetCheck(filter_, BST_UNCHECKED);
                render_rows();
                break;
            case timeline_id: show_view(View::timeline); break;
            case memory_id: show_view(View::memory); break;
            case assistant_tab_id: show_view(View::assistant); break;
            case connections_id: show_view(View::connections); break;
            case test_connection_id: test_connection(); break;
            case query_id: {
                constexpr std::array<Milliseconds, 3> lookbacks{30000, 60000, 120000};
                const auto selected = SendMessageW(range_, CB_GETCURSEL, 0, 0);
                if (selected >= 0 && static_cast<std::size_t>(selected) < lookbacks.size()) {
                    last_report_ = memory_.review(memory_time_, lookbacks[selected]);
                    show_report();
                }
                break;
            }
            }
        } else if (HIWORD(wparam) == CBN_SELCHANGE) {
            if (LOWORD(wparam) == provider_id) {
                select_provider();
            } else if (LOWORD(wparam) == monitor_id) {
                refresh_status();
            } else if (LOWORD(wparam) == range_id && last_report_) {
                last_report_.reset();
                show_report();
            }
        } else if (HIWORD(wparam) == EN_CHANGE) {
            const auto child = reinterpret_cast<HWND>(lparam);
            if (child == endpoint_ || child == model_ || child == key_) {
                remembered_alerts_ = 0;
                if (connection_result_.signal != AssistantSignal::stopped) reset_connection_test();
            }
        }
        return 0;
    case WM_NOTIFY:
        return notify(reinterpret_cast<NMHDR*>(lparam));
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
        if (item.hwndItem == status_) paint_capture_status(item);
        else if (item.CtlID == language_id) paint_language_button(item);
        else if (item.CtlType == ODT_BUTTON) paint_button(item);
        else break;
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const auto child = reinterpret_cast<HWND>(lparam);
        const auto dc = reinterpret_cast<HDC>(wparam);
        const bool stat_label = std::ranges::find(stat_labels_, child) != stat_labels_.end();
        if (stat_label || std::ranges::find(stat_values_, child) != stat_values_.end()) {
            SetTextColor(dc, stat_label ? muted : ink);
            SetBkColor(dc, stat_card_color);
            return reinterpret_cast<LRESULT>(stat_card_);
        }
        const auto top = child == title_ || child == subtitle_ || child == language_label_;
        const auto secondary = child == reader_status_ || child == resolution_ || child == memory_hint_ ||
                               child == connections_hint_ || child == share_hint_ || child == share_visual_hint_;
        const auto positive = child == local_status_ || (child == test_result_ && connection_result_.signal == AssistantSignal::ready);
        SetTextColor(dc, top ? white : (secondary ? muted : (positive ? teal : ink)));
        SetBkColor(dc, top ? header_color : white);
        return reinterpret_cast<LRESULT>(top ? header_ : panel_);
    }
    case WM_ERASEBKGND:
        return TRUE;
    case WM_PAINT:
        paint();
        return 0;
    case WM_TIMER:
        if (wparam == close_timer_id) {
            abandon();
        }
        receive();
        return 0;
    case tray_message:
        if (lparam == WM_LBUTTONUP || lparam == NIN_BALLOONUSERCLICK) {
            ShowWindow(window_, SW_RESTORE);
            SetForegroundWindow(window_);
            show_view(View::assistant);
        }
        return 0;
    case WM_CLOSE:
        closing_ = true;
        if (observer_.joinable()) {
            // The window closes once capture has released its devices; a capture that never returns
            // must not keep a hidden process alive forever.
            stop();
            ShowWindow(window_, SW_HIDE);
            SetTimer(window_, close_timer_id, close_timeout_ms, nullptr);
        } else {
            DestroyWindow(window_);
        }
        return 0;
    case WM_DESTROY:
        reset_connection_test();
        stop_assistant();
        if (tray_present_) {
            NOTIFYICONDATAW notification{};
            notification.cbSize = sizeof(notification);
            notification.hWnd = window_;
            notification.uID = 1;
            Shell_NotifyIconW(NIM_DELETE, &notification);
        }
        visual_enabled_.store(false);
        visual_feed_.disable();
        feed_.disable();
        KillTimer(window_, update_timer_id);
        KillTimer(window_, close_timer_id);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

void DesktopUi::abandon() {
    // The capture thread still uses this object, so normal teardown would wait for it indefinitely.
    if (tray_present_) {
        NOTIFYICONDATAW notification{};
        notification.cbSize = sizeof(notification);
        notification.hWnd = window_;
        notification.uID = 1;
        Shell_NotifyIconW(NIM_DELETE, &notification);
    }
    TerminateProcess(GetCurrentProcess(), 0);
    std::abort();
}

LRESULT CALLBACK DesktopUi::procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* ui = reinterpret_cast<DesktopUi*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        ui = static_cast<DesktopUi*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        ui->window_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ui));
    }
    return ui ? ui->handle(message, wparam, lparam) : DefWindowProcW(hwnd, message, wparam, lparam);
}

int DesktopUi::run(int show, const std::optional<std::filesystem::path>& video, std::optional<std::size_t> ai_monitor, bool ai_video) {
    constexpr wchar_t name[] = L"NeuroVisionDesktop";
    WNDCLASSW window_class{};
    window_class.hInstance = instance_;
    window_class.lpfnWndProc = procedure;
    window_class.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    window_class.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_NEUROVISION));
    window_class.lpszClassName = name;
    const INITCOMMONCONTROLSEX common{sizeof(common), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&common) || !RegisterClassW(&window_class)) {
        return 1;
    }
    const auto scale = GetDpiForSystem();
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, name, L"NeuroVision", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, MulDiv(window_width, scale, base_dpi), MulDiv(window_height, scale, base_dpi),
                         nullptr, nullptr, instance_, this)) {
        return 1;
    }
    ShowWindow(window_, show);
    if (video) {
        SendMessageW(monitor_, CB_SETCURSEL, monitors_.size() + position(extra_sources, SourceKind::video_file), 0);
        if (ai_video) {
            SendMessageW(mode_control_, CB_SETCURSEL, 1, 0);
            Button_SetCheck(assistant_switch_, BST_CHECKED);
            show_view(View::assistant);
        }
        start_session(*video);
    } else if (ai_monitor && *ai_monitor < monitors_.size()) {
        SendMessageW(monitor_, CB_SETCURSEL, *ai_monitor, 0);
        SendMessageW(mode_control_, CB_SETCURSEL, 1, 0);
        Button_SetCheck(assistant_switch_, BST_CHECKED);
        show_view(View::assistant);
        start_session(monitors_[*ai_monitor]);
    }
    MSG message{};
    BOOL result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(window_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    for (const auto object : {static_cast<HGDIOBJ>(regular_), static_cast<HGDIOBJ>(heading_), static_cast<HGDIOBJ>(display_),
                              static_cast<HGDIOBJ>(base_), static_cast<HGDIOBJ>(header_), static_cast<HGDIOBJ>(panel_),
                              static_cast<HGDIOBJ>(stat_card_)}) {
        DeleteObject(object);
    }
    if (header_logo_) DestroyIcon(header_logo_);
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}

}  // namespace neurovision::desktop

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    const auto values = arguments.get();
    std::optional<std::filesystem::path> video;
    std::optional<std::size_t> ai_monitor;
    bool ai_video = false;
    if (values && (count == 3 || count == 4) && std::wstring_view(values[1]) == L"--video" &&
        (count == 3 || std::wstring_view(values[3]) == L"--watch-ai")) {
        video.emplace(values[2]);
        ai_video = count == 4;
    } else if (values && count >= 2 && std::wstring_view(values[1]) == L"--watch-ai") {
        if (count == 2) {
            ai_monitor = 0;
        } else if (count == 3 && *values[2] >= L'0' && *values[2] <= L'9') {
            wchar_t* end = nullptr;
            const auto index = std::wcstoul(values[2], &end, 10);
            if (*end == L'\0') ai_monitor = index;
        }
    } else if (values && count == 2 && !std::wstring_view(values[1]).starts_with(L"--")) {
        video.emplace(values[1]);
    }
    return neurovision::desktop::DesktopUi(instance).run(show, video, ai_monitor, ai_video);
}
