#pragma once

#include "vision/camera_motion.hpp"
#include "vision/reading.hpp"
#include "vision/scene.hpp"

#include <optional>

namespace neurovision {

struct Interruption {
    Reading loss;
    std::optional<Reading> retry;
    std::optional<Reading> recovery;
};

struct MemoryReport {
    std::vector<Reading> evidence;
    std::vector<Interruption> interruptions;
    std::vector<CameraMark> camera_marks;
    std::vector<SceneMark> scene_marks;
};

class TemporalMemory {
public:
    void remember(const Reading& reading);
    void remember(const CameraMark& mark);
    void remember(const SceneMark& mark);
    MemoryReport review(Milliseconds now, Milliseconds lookback) const;
    void clear() { readings_.clear(); camera_marks_.clear(); scene_marks_.clear(); }

private:
    std::deque<Reading> readings_;
    std::deque<CameraMark> camera_marks_;
    std::deque<SceneMark> scene_marks_;
};

}  // namespace neurovision
