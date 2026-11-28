#include "desktop/views/header_bar.hpp"
#include "desktop/views/control_ids.hpp"

namespace neurovision::desktop {
namespace {

using namespace style;

constexpr int title_left = 85, title_top = 15, title_width = 352, title_height = 46;
constexpr int subtitle_left = 87, subtitle_top = 61, subtitle_width = 332, subtitle_height = 25;
constexpr int language_button_top = grid::header_center_y - language_button_height / 2;
constexpr int language_label_top = language_button_top - language_label_gap - language_label_height;

constexpr UINT system_language_command = 1;
constexpr UINT first_language_command = 2;

}  // namespace

void HeaderBar::create(Controls& controls) {
    controls_ = &controls;
    title_ = controls.label(Tone::header, FontRole::display, 0, L"NeuroVision");
    subtitle_ = controls.label(Tone::header);
    status_ = controls.status_pill();
    language_label_ = controls.label(Tone::header, FontRole::regular, SS_CENTER | SS_CENTERIMAGE);
    language_button_ = controls.button(Look::language, language_id);
}

void HeaderBar::layout(const Placer& place, const Frame& frame) const {
    const int language_left = frame.width - header_right_margin - language_width;
    const int status_left = language_left - header_control_gap - status_width;
    place(title_, title_left, title_top, title_width, title_height);
    place(subtitle_, subtitle_left, subtitle_top, subtitle_width, subtitle_height);
    place(status_, status_left, grid::header_center_y - status_height / 2, status_width, status_height);
    place(language_label_, language_left, language_label_top, language_width, language_label_height);
    place(language_button_, language_left, language_button_top, language_width, language_button_height);
}

void HeaderBar::relabel(LanguagePreference preference) const {
    SetWindowTextW(subtitle_, t_(Text::subtitle));
    SetWindowTextW(language_label_, t_(Text::language));
    SetWindowTextW(language_button_, preference ? language_names[static_cast<std::size_t>(*preference)]
                                                : t_(Text::system_language_option));
    InvalidateRect(language_button_, nullptr, FALSE);
}

void HeaderBar::show_status(Text status, bool live) const {
    SetWindowTextW(status_, t_(status));
    controls_->set_active(status_, live);
    InvalidateRect(status_, nullptr, FALSE);
}

std::optional<LanguagePreference> HeaderBar::choose_language(HWND owner, LanguagePreference current,
                                                             const Scale& scale) const {
    const auto menu = CreatePopupMenu();
    if (!menu) return std::nullopt;
    const auto selected = current ? first_language_command + static_cast<UINT>(*current) : system_language_command;
    const auto add = [&](UINT command, const wchar_t* caption) {
        AppendMenuW(menu, MF_STRING | (command == selected ? MF_CHECKED : MF_UNCHECKED), command, caption);
    };
    add(system_language_command, t_(Text::system_language_option));
    for (UINT index = 0; index < language_names.size(); ++index) {
        add(first_language_command + index, language_names[index]);
    }
    RECT anchor{};
    GetWindowRect(language_button_, &anchor);
    const auto choice = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN, anchor.left,
                                                       anchor.bottom + scale(language_label_gap), 0, owner, nullptr));
    DestroyMenu(menu);
    if (choice == 0 || choice == selected) return std::nullopt;
    if (choice == system_language_command) return LanguagePreference{};
    return LanguagePreference{static_cast<Language>(choice - first_language_command)};
}

}  // namespace neurovision::desktop
