#include "desktop/model/session_record.hpp"
#include "desktop/model/timeline_rows.hpp"

#include <algorithm>

namespace neurovision::desktop {

bool SessionRecord::apply(const SessionUpdate& update) {
    if (const auto* event = std::get_if<Event>(&update)) {
        advance(event->timestamp);
        auto [row, inserted] = rows_.try_emplace(event->activity.id, Row{*event, {}, {}, {}});
        if (!inserted) {
            row->second.event = *event;
        }
        trim_timeline(rows_);
        return true;
    }
    if (const auto* mark = std::get_if<CameraMark>(&update)) {
        memory_.remember(*mark);
        const auto last = mark->return_time.value_or(mark->time);
        advance(last);
        // A marker becomes a finished pseudo-activity so it sorts and displays like the other rows.
        const auto key = camera_row_tag | mark->id;
        const Activity activity{key, {}, {}, mark->time, last, last, 1};
        rows_.insert_or_assign(key, Row{Event{Phase::ended, last, activity}, {}, *mark, {}});
        trim_timeline(rows_);
        return true;
    }
    if (const auto* scene = std::get_if<SceneMark>(&update)) {
        memory_.remember(*scene);
        const auto last = scene->end_time.value_or(scene->time);
        advance(last);
        const auto key = scene_row_tag | scene->id;
        const Activity activity{key, {}, {}, scene->time, last, last, 1};
        rows_.insert_or_assign(key, Row{Event{Phase::ended, last, activity}, {}, {}, *scene});
        trim_timeline(rows_);
        return true;
    }
    if (const auto* reading = std::get_if<Reading>(&update)) {
        memory_.remember(*reading);
        advance(reading->request.time);
        const auto row = rows_.find(reading->request.id);
        if (row == rows_.end()) {
            return false;  // The activity already left the timeline; the memory keeps the text.
        }
        if (row->second.readings.size() < readings_per_row) {
            row->second.readings.push_back(*reading);
        }
        return true;
    }
    if (const auto* stats = std::get_if<SessionStats>(&update)) {
        advance(stats->time);
    }
    return false;
}

void SessionRecord::apply(Speech speech) {
    speech.id = next_speech_++;
    advance(speech.end);
    const auto key = speech_row_tag | speech.id;
    const Activity activity{key, {}, {}, speech.start, speech.end, speech.end, 1};
    rows_.insert_or_assign(key, Row{Event{Phase::ended, speech.end, activity}, {}, {}, {}, speech});
    trim_timeline(rows_);
    speech_.push_back(std::move(speech));
    while (!speech_.empty() && speech_.front().end < time_ - shared_window_ms) {
        speech_.pop_front();
    }
}

std::vector<Speech> SessionRecord::recent_speech() const {
    std::vector<Speech> heard;
    for (const auto& words : speech_) {
        if (words.end >= time_ - shared_window_ms) {
            heard.push_back(words);
        }
    }
    return heard;
}

void SessionRecord::clear() {
    rows_.clear();
    memory_.clear();
    speech_.clear();
    next_speech_ = 1;
    time_ = 0;
}

std::vector<Event> SessionRecord::recent_activity() const {
    std::vector<Event> events;
    for (const auto& [id, row] : rows_) {
        if (!row.marker() && !row.speech && row.event.activity.last_seen >= time_ - shared_window_ms) {
            events.push_back(row.event);
        }
    }
    // Readers keep the end of this list, so a long activity that is still changing must not lose its place
    // to many short ones that started after it.
    std::ranges::stable_sort(events, {}, [](const Event& event) { return event.activity.last_seen; });
    return events;
}

}  // namespace neurovision::desktop
