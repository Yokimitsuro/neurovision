#include "desktop/services/notifications.hpp"
#include "desktop/resources/resource.h"
#include "desktop/text/text_format.hpp"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>

namespace neurovision::desktop {
namespace {

constexpr UINT icon_id = 1;
constexpr std::size_t notice_characters = 248;  // Windows truncates the text of a notification at 255.

NOTIFYICONDATAW icon_data(HWND window) {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = window;
    data.uID = icon_id;
    return data;
}

}  // namespace

void Notifications::add_icon() {
    auto data = icon_data(window_);
    data.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    data.uCallbackMessage = icon_message;
    // The small metric picks the icon size for the taskbar's DPI instead of shrinking the 32 px icon.
    if (FAILED(LoadIconMetric(instance_, MAKEINTRESOURCEW(IDI_NEUROVISION), LIM_SMALL, &data.hIcon))) {
        data.hIcon = nullptr;
    }
    wcscpy_s(data.szTip, L"NeuroVision");
    icon_ = Shell_NotifyIconW(NIM_ADD, &data) != FALSE;
    if (data.hIcon) {
        DestroyIcon(data.hIcon);  // The shell keeps its own copy.
    }
}

void Notifications::queue(std::vector<std::wstring> alerts) {
    for (auto& alert : alerts) {
        if (pending_.size() < pending_limit) {
            pending_.push_back(std::move(alert));
        }
    }
}

void Notifications::flush() {
    const auto now = GetTickCount64();
    if (pending_.empty() || now < next_) {
        return;
    }
    // Groups alerts so that a busy scene cannot flood Windows with notifications.
    std::wstring body;
    const auto count = std::min(pending_.size(), shown_per_notice);
    for (std::size_t index = 0; index < count; ++index) {
        if (index) body += L"\r\n";
        body += preview(pending_[index], notice_characters / count);
    }
    if (pending_.size() > count) body += L"\r\n…";
    pending_.clear();
    next_ = now + interval_ms;
    show(body);
}

void Notifications::show(const std::wstring& text) {
    if (!icon_) {
        add_icon();
    }
    if (!icon_) {
        return;
    }
    auto data = icon_data(window_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME | NIIF_NOSOUND;
    wcscpy_s(data.szInfoTitle, L"NeuroVision");
    wcsncpy_s(data.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

void Notifications::restore_icon() {
    if (icon_) {
        add_icon();
    }
}

void Notifications::remove_icon() {
    if (icon_) {
        auto data = icon_data(window_);
        Shell_NotifyIconW(NIM_DELETE, &data);
        icon_ = false;
    }
}

}  // namespace neurovision::desktop
