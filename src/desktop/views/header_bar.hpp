#pragma once

#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

#include <optional>

namespace neurovision::desktop {

// The user's language setting: a fixed language, or none to follow Windows.
using LanguagePreference = std::optional<Language>;

// The dark band at the top: title, capture status pill and language menu.
class HeaderBar {
public:
    explicit HeaderBar(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel(LanguagePreference preference) const;
    void show_status(Text status, bool live) const;

    // Opens the language menu below its button. Returns the new preference, or nothing if unchanged.
    std::optional<LanguagePreference> choose_language(HWND owner, LanguagePreference current, const Scale& scale) const;

private:
    const Translator& t_;
    Controls* controls_ = nullptr;
    HWND title_{}, subtitle_{}, status_{}, language_label_{}, language_button_{};
};

}  // namespace neurovision::desktop
