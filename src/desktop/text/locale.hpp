#pragma once

#include <array>
#include <string_view>

namespace neurovision {

enum class Language { spanish, english, french };
inline constexpr std::array language_names{L"Español", L"English", L"Français"};
inline constexpr std::array language_codes{L"es", L"en", L"fr"};

enum class Text {
    subtitle, idle, preparing, active, reconnecting, stopping, stopped_error,
    source, monitor, read_text, start, stop, stopping_button, pick_monitor, connecting,
    no_monitor, monitor_error, use_other_monitor, frames, coalesced, elapsed, video_duration,
    local_history, reader_wait, reader_off, reader_on, reader_unavailable,
    timeline, memory, only_text, time, activity, detected_text, details, pick_event,
    observations, region, no_event_text, no_text_yet, no_changes_yet, visual_change,
    active_change, possible_error, notice, text, denied, video_error, capture_error,
    memory_title, memory_hint, query, last_30, last_60, last_120, memory_scope,
    memory_initial, reading_count, evidence, connection_title, no_connection,
    recovered, unresolved, observed_gap, loss, retry, recovery, no_readings, more,
    local_only, language, share_local, feed_on, feed_error,
    video_source, open_video, select_video, video_filter, loading_video, video_failed,
    camera_jump, camera_return, camera_section,
    apparent_motion, alignment, return_after, camera_detail, event_evidence,
    share_visual, visual_on, visual_error, marks_only, marks_empty, scene_change, scene_dark,
    scene_still, visual_marks, changed_screen, interval_open, scene_detail,
    assistant_toggle, assistant_alerts, assistant_title, assistant_hint, assistant_empty,
    assistant_loading, assistant_ready, assistant_error, assistant_retrying,
    observer_provider, observer_mode, observer_endpoint, observer_model, observer_key, observer_optional_key,
    observer_narrative, observer_relevant, observer_local, observer_codex, observer_claude, observer_compatible,
    observer_codex_hint, observer_claude_hint, observer_compatible_hint,
    observer_invalid_endpoint, observer_missing_model, observer_missing_key, observer_invalid_key,
    observer_missing_codex, observer_codex_failed, observer_connection, observer_invalid_reply,
    window_source, region_source, choose_window, choose_region, select_source, cancel_selection, window_hint,
    no_windows, region_hint, window_selection_hint, region_selection_hint, window_paused, restore_window,
    source_window_closed, source_display_changed, scope_unavailable, scope_no_images, region_active,
    advanced_connections, advanced_hint, share_hint, share_visual_hint, mcp_active,
    camera_source, choose_camera, camera_hint, camera_selection_hint, no_cameras, camera_failed, camera_denied,
    test_connection, test_running, test_passed, test_failed, observer_vision_failed, observer_auth_failed,
    system_language_option, observer_missing_python, observer_missing_script,
    observer_missing_engine, observer_engine_exited, observer_engine_timeout, capture_error_code,
    speech_kind, speech_detail, listen_audio, listen_hint, hearing_loading, hearing_on, hearing_video,
    hearing_missing_engine, hearing_missing_python, hearing_failed,
    count,
};

const wchar_t* translate(Language language, Text key);

// Looks up interface text in the language the window currently shows.
class Translator {
public:
    explicit Translator(Language language = Language::english) : language_(language) {}
    void set_language(Language language) { language_ = language; }
    Language language() const { return language_; }
    const wchar_t* code() const { return language_codes[static_cast<std::size_t>(language_)]; }
    const wchar_t* operator()(Text key) const { return translate(language_, key); }

private:
    Language language_;
};

}  // namespace neurovision
