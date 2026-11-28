#pragma once

#include "vision/camera_motion.hpp"

#include <optional>

namespace neurovision {

// Decides when the visual memory keeps a picture of the source, from the small luma image the camera
// detector already uses. It keeps the first picture, a new one once the image has changed noticeably and
// at least a second has passed, and one every half minute while anything changes at all.
class KeyframePicker {
public:
    static constexpr Milliseconds shortest_gap = 1000;
    static constexpr Milliseconds longest_gap = 30000;
    static constexpr int pixel_change = 24;          // Luma levels a pixel must move to count as changed.
    static constexpr double noticeable_change = .06;  // Share of changed pixels that makes a new keyframe.
    static constexpr double any_change = .005;        // Share that refreshes the memory after longest_gap.

    bool due(Milliseconds time, const CameraImage& image);
    void reset() { kept_.reset(); }

    // Share of pixels whose luma differs by at least pixel_change.
    static double changed_share(const CameraImage& before, const CameraImage& after);

private:
    std::optional<CameraImage> kept_;
    Milliseconds kept_time_ = 0;
};

}  // namespace neurovision
