#pragma once

#include "desktop/text/locale.hpp"
#include "integrations/assistant_process.hpp"
#include "session/session.hpp"

#include <algorithm>
#include <array>
#include <cstddef>

namespace neurovision::desktop {

// Sources listed after the monitors in the source list, in this order.
inline constexpr std::array extra_sources{SourceKind::video_file, SourceKind::window, SourceKind::region, SourceKind::camera};

// Order of the provider list in the window.
inline constexpr std::array provider_order{AssistantProvider::local, AssistantProvider::codex, AssistantProvider::claude,
                                           AssistantProvider::compatible};

template <typename Choices, typename Value>
constexpr std::size_t position(const Choices& choices, Value value) {
    return static_cast<std::size_t>(std::ranges::find(choices, value) - choices.begin());
}

constexpr Text source_label(SourceKind kind) {
    switch (kind) {
    case SourceKind::video_file: return Text::video_source;
    case SourceKind::window: return Text::window_source;
    case SourceKind::region: return Text::region_source;
    case SourceKind::camera: return Text::camera_source;
    case SourceKind::monitor: break;
    }
    return Text::monitor;
}

constexpr Text start_label(SourceKind kind) {
    switch (kind) {
    case SourceKind::video_file: return Text::open_video;
    case SourceKind::window: return Text::choose_window;
    case SourceKind::region: return Text::choose_region;
    case SourceKind::camera: return Text::choose_camera;
    case SourceKind::monitor: break;
    }
    return Text::start;
}

// The monitor hint depends on whether monitors were found, so the caller chooses it.
constexpr Text source_hint(SourceKind kind, Text monitor_hint) {
    switch (kind) {
    case SourceKind::video_file: return Text::select_video;
    case SourceKind::window: return Text::window_selection_hint;
    case SourceKind::region: return Text::region_selection_hint;
    case SourceKind::camera: return Text::camera_selection_hint;
    case SourceKind::monitor: break;
    }
    return monitor_hint;
}

constexpr Text provider_label(AssistantProvider provider) {
    switch (provider) {
    case AssistantProvider::codex: return Text::observer_codex;
    case AssistantProvider::claude: return Text::observer_claude;
    case AssistantProvider::compatible: return Text::observer_compatible;
    case AssistantProvider::local: break;
    }
    return Text::observer_local;
}

constexpr Text provider_hint(AssistantProvider provider) {
    switch (provider) {
    case AssistantProvider::codex: return Text::observer_codex_hint;
    case AssistantProvider::claude: return Text::observer_claude_hint;
    case AssistantProvider::compatible: return Text::observer_compatible_hint;
    case AssistantProvider::local: break;
    }
    return Text::assistant_hint;
}

}  // namespace neurovision::desktop
