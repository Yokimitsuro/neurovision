#pragma once

#include <cstdint>
#include <deque>
#include <span>
#include <vector>

namespace neurovision {

inline constexpr int tile_size = 32;
using Milliseconds = std::int64_t;

struct Rect {
    int left, top, right, bottom;
    bool operator==(const Rect&) const = default;
};

struct Activity {
    std::uint64_t id;
    Rect first, latest;
    Milliseconds first_seen, last_seen, last_reported;
    std::uint64_t observations;
};

enum class Phase { started, updated, ended, interrupted };

struct Event {
    Phase phase;
    Milliseconds timestamp;
    Activity activity;
};

class Perception {
public:
    std::vector<Event> observe(Milliseconds time, int width, int height,
                               std::span<const std::uint32_t> changed_pixels);
    std::vector<Event> expire(Milliseconds time);
    std::vector<Event> interrupt(Milliseconds time);
    const std::deque<Event>& history() const { return history_; }

private:
    Event close(Phase phase, Milliseconds time, const Activity& activity);

    std::uint64_t next_id_ = 1;
    std::vector<Activity> active_;
    std::deque<Event> history_;
};

}  // namespace neurovision
