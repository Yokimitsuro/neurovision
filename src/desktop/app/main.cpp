#include "desktop/app/main_window.hpp"

#include <shellapi.h>

#include <cwchar>
#include <memory>
#include <string_view>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

using neurovision::desktop::LaunchOptions;

// Accepted forms: VIDEO_PATH, --video PATH [--watch-ai], and --watch-ai [MONITOR_INDEX].
LaunchOptions parse_command_line() {
    LaunchOptions options;
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    const auto* values = arguments.get();
    if (!values || count < 2) {
        return options;
    }
    const std::wstring_view first = values[1];
    if (first == L"--video" && (count == 3 || (count == 4 && std::wstring_view(values[3]) == L"--watch-ai"))) {
        options.video.emplace(values[2]);
        options.video_alerts = count == 4;
    } else if (first == L"--watch-ai") {
        if (count == 2) {
            options.alerts_monitor = 0;
        } else if (count == 3 && *values[2] >= L'0' && *values[2] <= L'9') {
            wchar_t* end = nullptr;
            const auto index = std::wcstoul(values[2], &end, 10);
            if (*end == L'\0') options.alerts_monitor = index;
        }
    } else if (count == 2 && !first.starts_with(L"--")) {
        options.video.emplace(values[1]);
    }
    return options;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    return neurovision::desktop::MainWindow(instance).run(show, parse_command_line());
}
