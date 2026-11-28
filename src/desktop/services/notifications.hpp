#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace neurovision::desktop {

// The notification-area icon and the grouped Windows notifications for AI alerts.
class Notifications {
public:
    static constexpr UINT icon_message = WM_APP + 42;  // Sent to the window when the icon is clicked.
    static constexpr ULONGLONG interval_ms = 15000;
    static constexpr std::size_t pending_limit = 12;
    static constexpr std::size_t shown_per_notice = 3;

    void attach(HWND window, HINSTANCE instance) {
        window_ = window;
        instance_ = instance;
    }

    void queue(std::vector<std::wstring> alerts);
    void flush();          // Shows the waiting alerts once the interval has passed.
    void restore_icon();   // Explorer restarted and forgot the icon.
    void remove_icon();

private:
    void add_icon();
    void show(const std::wstring& text);

    HWND window_ = nullptr;
    HINSTANCE instance_ = nullptr;
    bool icon_ = false;
    std::vector<std::wstring> pending_;
    ULONGLONG next_ = 0;
};

}  // namespace neurovision::desktop
