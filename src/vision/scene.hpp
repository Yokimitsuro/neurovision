#pragma once

#include "vision/camera_motion.hpp"

#include <optional>

namespace neurovision {

enum class SceneKind { change, dark, still };

struct SceneMark {
    std::uint64_t id;
    SceneKind kind;
    Milliseconds time;
    std::optional<Milliseconds> end_time;
    int changed_percent = 0;
};

class SceneDetector {
public:
    std::vector<SceneMark> observe(Milliseconds time, const CameraImage& image, bool camera_shift = false);
    std::vector<SceneMark> finish(Milliseconds time);

private:
    struct Interval {
        std::optional<Milliseconds> since;
        std::optional<SceneMark> published;
    };

    struct Boundary {
        Milliseconds time;
        CameraImage before, after;
        int changed_percent;
    };

    void extend(Interval& interval, SceneKind kind, Milliseconds time, Milliseconds minimum,
                std::vector<SceneMark>& marks);
    static void close(Interval& interval, Milliseconds time, std::vector<SceneMark>& marks);

    std::optional<CameraImage> previous_;
    std::optional<CameraImage> still_anchor_;
    std::optional<Boundary> boundary_;
    std::optional<Milliseconds> dark_exit_;
    Interval dark_, still_;
    Milliseconds last_time_ = 0;
    int previous_delta_ = 0;
    bool previous_dark_ = false;
    std::uint64_t next_id_ = 1;
};

}  // namespace neurovision
