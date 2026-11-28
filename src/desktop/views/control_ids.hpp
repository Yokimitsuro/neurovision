#pragma once

namespace neurovision::desktop {

// Command identifiers of the main window's controls. Automation and tests address controls by these
// values, so existing ones keep their numbers and new ones go at the end.
enum ControlId {
    source_list_id = 100,
    read_text_id,
    start_id,
    text_filter_id,
    timeline_list_id,
    language_id,
    timeline_tab_id,
    memory_tab_id,
    memory_range_id,
    memory_query_id,
    share_events_id,
    share_images_id,
    marks_filter_id,
    alerts_switch_id,
    alerts_tab_id,
    provider_id,
    connections_id,
    test_connection_id,
    listen_audio_id,
};

}  // namespace neurovision::desktop
