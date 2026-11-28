#include "vision/keyframes.hpp"

#include <cstdlib>

namespace neurovision {

double KeyframePicker::changed_share(const CameraImage& before, const CameraImage& after) {
    std::size_t changed = 0;
    for (std::size_t i = 0; i < before.luma.size(); ++i) {
        changed += std::abs(before.luma[i] - after.luma[i]) >= pixel_change;
    }
    return static_cast<double>(changed) / static_cast<double>(before.luma.size());
}

bool KeyframePicker::due(Milliseconds time, const CameraImage& image) {
    bool keep = !kept_;
    if (!keep && time - kept_time_ >= shortest_gap) {
        const auto share = changed_share(*kept_, image);
        keep = share >= noticeable_change || (share >= any_change && time - kept_time_ >= longest_gap);
    }
    if (keep) {
        kept_ = image;
        kept_time_ = time;
    }
    return keep;
}

}  // namespace neurovision
