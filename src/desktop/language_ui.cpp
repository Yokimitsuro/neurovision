#include "desktop/desktop_ui.hpp"
#include "desktop/preferences.hpp"

#include <algorithm>

namespace neurovision::desktop {
namespace {

constexpr UINT system_language_command = 1;
constexpr UINT first_manual_language_command = 2;

}  // namespace

void DesktopUi::choose_language() {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    const auto selected_command = language_preference_ ?
        first_manual_language_command + static_cast<UINT>(*language_preference_) : system_language_command;
    const auto add = [&](UINT command, const wchar_t* caption) {
        AppendMenuW(menu, MF_STRING | (command == selected_command ? MF_CHECKED : MF_UNCHECKED), command, caption);
    };
    add(system_language_command, t(Text::system_language_option));
    for (UINT index = 0; index < language_names.size(); ++index) {
        add(first_manual_language_command + index, language_names[index]);
    }
    RECT anchor{};
    GetWindowRect(language_control_, &anchor);
    const auto choice = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN,
                                                       anchor.left, anchor.bottom + scaled(style::language_label_gap),
                                                       0, window_, nullptr));
    DestroyMenu(menu);
    if (choice == 0 || choice == selected_command) return;

    if (choice == system_language_command) language_preference_.reset();
    else language_preference_ = static_cast<Language>(choice - first_manual_language_command);

    const auto previous = language_;
    language_ = language_preference_.value_or(system_ui_language());
    write_language_preference(preferences_path(), language_preference_);
    refresh_labels();
    if (language_ != previous && observer_.joinable() && !stopping_ && assistant_pixels_.load()) {
        start_assistant();
    }
}

void DesktopUi::refresh_language_selector() {
    SetWindowTextW(language_control_, language_preference_ ? language_names[static_cast<std::size_t>(*language_preference_)]
                                                          : t(Text::system_language_option));
    InvalidateRect(language_control_, nullptr, FALSE);
}

void DesktopUi::refresh_labels() {
    refresh_language_selector();
    const std::array labels{
        std::pair{subtitle_, Text::subtitle}, std::pair{source_title_, Text::source},
        std::pair{read_, Text::read_text}, std::pair{timeline_tab_, Text::timeline}, std::pair{memory_tab_, Text::memory},
        std::pair{filter_, Text::only_text}, std::pair{marks_filter_, Text::marks_only}, std::pair{details_title_, Text::details},
        std::pair{language_label_, Text::language}, std::pair{share_, Text::share_local}, std::pair{share_visual_, Text::share_visual},
        std::pair{connections_title_, Text::advanced_connections}, std::pair{connections_hint_, Text::advanced_hint},
        std::pair{share_hint_, Text::share_hint}, std::pair{share_visual_hint_, Text::share_visual_hint},
        std::pair{assistant_switch_, Text::assistant_toggle}, std::pair{assistant_tab_, Text::assistant_alerts},
        std::pair{alerts_title_, Text::assistant_title}, std::pair{alerts_hint_, Text::assistant_hint},
        std::pair{test_button_, Text::test_connection},
        std::pair{provider_label_, Text::observer_provider}, std::pair{mode_label_, Text::observer_mode},
        std::pair{endpoint_label_, Text::observer_endpoint}, std::pair{model_label_, Text::observer_model},
        std::pair{key_label_, Text::observer_key},
        std::pair{memory_title_, Text::memory_title}, std::pair{memory_hint_, Text::memory_hint},
        std::pair{range_label_, Text::memory_scope}, std::pair{query_, Text::query},
    };
    for (const auto& [child, key] : labels) {
        SetWindowTextW(child, t(key));
    }

    const auto monitor_selection = std::max<LRESULT>(0, SendMessageW(monitor_, CB_GETCURSEL, 0, 0));
    SendMessageW(monitor_, CB_RESETCONTENT, 0, 0);
    for (std::size_t index = 0; index < monitors_.size(); ++index) {
        const auto& rect = monitors_[index].description.DesktopCoordinates;
        const auto entry = std::wstring(t(Text::monitor)) + L" " + std::to_wstring(index + 1) + L" · " +
                           std::to_wstring(rect.right - rect.left) + L" × " + std::to_wstring(rect.bottom - rect.top);
        SendMessageW(monitor_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry.c_str()));
    }
    for (const auto kind : {Text::video_source, Text::window_source, Text::region_source, Text::camera_source}) {
        SendMessageW(monitor_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t(kind)));
    }
    SendMessageW(monitor_, CB_SETCURSEL, monitor_selection, 0);

    const auto range_selection = std::max<LRESULT>(0, SendMessageW(range_, CB_GETCURSEL, 0, 0));
    SendMessageW(range_, CB_RESETCONTENT, 0, 0);
    for (const auto key : {Text::last_30, Text::last_60, Text::last_120}) {
        SendMessageW(range_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t(key)));
    }
    SendMessageW(range_, CB_SETCURSEL, range_selection, 0);
    const auto mode_selection = std::max<LRESULT>(0, SendMessageW(mode_control_, CB_GETCURSEL, 0, 0));
    SendMessageW(mode_control_, CB_RESETCONTENT, 0, 0);
    for (const auto choice : {Text::observer_narrative, Text::observer_relevant}) {
        SendMessageW(mode_control_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t(choice)));
    }
    SendMessageW(mode_control_, CB_SETCURSEL, mode_selection, 0);
    SendMessageW(provider_control_, CB_RESETCONTENT, 0, 0);
    for (const auto choice : {Text::observer_local, Text::observer_codex, Text::observer_claude, Text::observer_compatible}) {
        SendMessageW(provider_control_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t(choice)));
    }
    SendMessageW(provider_control_, CB_SETCURSEL, static_cast<WPARAM>(assistant_provider_), 0);
    refresh_assistant_controls();

    int column = 0;
    for (const auto key : {Text::time, Text::activity, Text::event_evidence}) {
        LVCOLUMNW info{};
        info.mask = LVCF_TEXT;
        info.pszText = const_cast<wchar_t*>(t(key));
        ListView_SetColumn(history_, column++, &info);
    }
    refresh_status();
    render_rows();
    show_report();
    render_alerts();
}

}  // namespace neurovision::desktop
