#include "desktop/views/event_text.hpp"
#include "desktop/text/text_format.hpp"

#include <cstdlib>

namespace neurovision::desktop {
namespace {

// A per-mille displacement as a signed percentage with one decimal, for example "−3.5 %".
std::wstring signed_percent(int per_mille) {
    const auto value = std::abs(per_mille);
    return std::wstring(per_mille < 0 ? L"−" : L"+") + std::to_wstring(value / 10) + L"." +
           std::to_wstring(value % 10) + L" %";
}

}  // namespace

Text kind_label(ReadingKind kind) {
    switch (kind) {
    case ReadingKind::possible_error: return Text::possible_error;
    case ReadingKind::notice: return Text::notice;
    case ReadingKind::text: break;
    }
    return Text::text;
}

Text kind_label(SceneKind kind) {
    switch (kind) {
    case SceneKind::dark: return Text::scene_dark;
    case SceneKind::still: return Text::scene_still;
    case SceneKind::change: break;
    }
    return Text::scene_change;
}

Text kind_label(const CameraMark& mark) {
    return mark.return_time ? Text::camera_return : Text::camera_jump;
}

std::wstring camera_summary(const Translator& t, const CameraMark& mark) {
    auto summary = std::wstring(t(Text::apparent_motion)) + L"   X " + signed_percent(mark.x_per_mille) +
                   L"   Y " + signed_percent(mark.y_per_mille);
    if (mark.return_time) {
        summary += std::wstring(L"   ·   ") + t(Text::return_after) + L" " + session_time(*mark.return_time - mark.time);
    }
    return summary;
}

std::wstring scene_summary(const Translator& t, const SceneMark& mark) {
    if (mark.kind == SceneKind::change) {
        return std::wstring(t(Text::changed_screen)) + L"   " + std::to_wstring(mark.changed_percent) + L" %";
    }
    if (mark.end_time) {
        return session_time(mark.time) + L"  →  " + session_time(*mark.end_time);
    }
    return t(Text::interval_open);
}

}  // namespace neurovision::desktop
