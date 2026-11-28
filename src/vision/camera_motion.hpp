#pragma once

#include "vision/perception.hpp"

#include <array>
#include <cstddef>
#include <optional>

namespace neurovision {

struct CameraImage {
    static constexpr int width = 160;
    static constexpr int height = 96;
    std::array<std::uint8_t, width * height> luma{};
};

struct CameraMark {
    std::uint64_t id;
    Milliseconds time;
    int x_per_mille;
    int y_per_mille;
    int match_improvement_percent;
    std::optional<Milliseconds> return_time;
};

CameraImage camera_image(const std::uint8_t* bgra, int width, int height, std::ptrdiff_t stride);

class CameraDetector {
public:
    std::optional<CameraMark> observe(Milliseconds time, const CameraImage& image);
    void reset();

private:
    struct PendingReturn {
        CameraImage anchor;
        CameraMark mark;
    };

    std::optional<CameraImage> previous_;
    std::optional<PendingReturn> pending_;
    Milliseconds previous_time_ = 0;
    int stable_frames_ = 0;
    std::uint64_t next_id_ = 1;
};

}  // namespace neurovision
