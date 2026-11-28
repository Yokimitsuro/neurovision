#include "desktop/text/text_format.hpp"

#include <algorithm>
#include <cwchar>

namespace neurovision::desktop {

std::wstring session_time(Milliseconds value) {
    wchar_t result[40];
    const auto seconds = value / 1000;
    swprintf_s(result, L"%02lld:%02lld.%03lld", seconds / 60, seconds % 60, value % 1000);
    return result;
}

std::wstring control_text(HWND control) {
    const auto size = GetWindowTextLengthW(control);
    std::wstring value(static_cast<std::size_t>(size) + 1, L'\0');
    value.resize(GetWindowTextW(control, value.data(), size + 1));
    return value;
}

std::wstring preview(std::wstring text, std::size_t limit) {
    std::replace(text.begin(), text.end(), L'\r', L' ');
    std::replace(text.begin(), text.end(), L'\n', L' ');
    if (text.size() > limit) {
        text.resize(limit);
        text += L"…";
    }
    return text;
}

}  // namespace neurovision::desktop
