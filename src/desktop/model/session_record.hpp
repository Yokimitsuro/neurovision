#pragma once

#include "session/session.hpp"
#include "vision/temporal.hpp"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace neurovision::desktop {

// One line of the timeline: a visual activity with the text read inside it, or a camera or scene marker.
struct Row {
    Event event;
    std::vector<Reading> readings;
    std::optional<CameraMark> camera;
    std::optional<SceneMark> scene;

    bool marker() const { return camera || scene; }

    // The most important reading: possible errors before notices, notices before plain text.
    const Reading* preferred() const {
        const Reading* best = nullptr;
        for (const auto& reading : readings) {
            if (!best || reading.kind >= best->kind) {
                best = &reading;
            }
        }
        return best;
    }
};

using TimelineRows = std::map<std::uint64_t, Row>;

// What the window remembers about one observation: the timeline rows and the text memory.
class SessionRecord {
public:
    static constexpr std::size_t readings_per_row = 8;
    static constexpr Milliseconds shared_window_ms = 120000;  // History shared with MCP clients and the AI.

    // Applies activity, marker, reading and statistics updates. Returns true when the timeline changed.
    bool apply(const SessionUpdate& update);
    void clear();

    const TimelineRows& rows() const { return rows_; }
    Milliseconds time() const { return time_; }  // The latest session time seen so far.
    MemoryReport review(Milliseconds lookback) const { return memory_.review(time_, lookback); }
    std::vector<Event> recent_activity() const;

private:
    void advance(Milliseconds time) { time_ = std::max(time_, time); }

    TimelineRows rows_;
    TemporalMemory memory_;
    Milliseconds time_ = 0;
};

}  // namespace neurovision::desktop
