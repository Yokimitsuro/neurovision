#include "vision/camera_motion.hpp"

#include <algorithm>
#include <cmath>

namespace neurovision {
namespace {

constexpr int width = CameraImage::width;
constexpr int height = CameraImage::height;
constexpr int search_x = 26;
constexpr int search_y = 16;
constexpr Milliseconds max_frame_gap = 160;
constexpr Milliseconds return_window = 300;

struct Point { int index, quadrant; };

struct Cost {
    std::array<int, 4> by_quadrant{};
    int total = 0;
};

struct Motion {
    int x = 0;
    int y = 0;
    int improvement = 0;
    bool stable = false;
    bool coherent = false;
};

std::vector<Point> features(const CameraImage& frame) {
    std::vector<Point> result;
    const auto& pixels = frame.luma;
    for (int y = search_y + 5; y < height - search_y - 9; y += 2) {
        for (int x = search_x + 4; x < width - search_x - 4; x += 2) {
            const int i = y * width + x;
            const auto gradient = std::abs(pixels[i + 1] - pixels[i - 1]) + std::abs(pixels[i + width] - pixels[i - width]);
            if (gradient >= 18) {
                result.push_back({i, (x >= width / 2 ? 1 : 0) + (y >= height / 2 ? 2 : 0)});
            }
        }
    }
    return result;
}

Cost compare(const CameraImage& before, const CameraImage& after, std::span<const Point> points,
             int x, int y, std::size_t step = 1) {
    Cost cost;
    const int displacement = y * width + x;
    for (std::size_t i = 0; i < points.size(); i += step) {
        const auto point = points[i];
        const int delta = std::abs(before.luma[point.index] - after.luma[point.index + displacement]);
        cost.total += delta;
        cost.by_quadrant[point.quadrant] += delta;
    }
    return cost;
}

Motion estimate(const CameraImage& before, const CameraImage& after) {
    const auto points = features(before);
    if (points.size() < 100) {
        return {};
    }
    const int count = static_cast<int>(points.size());
    const auto zero = compare(before, after, points, 0, 0);
    if (zero.total <= 7 * count) {
        return {.stable = true};
    }

    struct Shift { int x, y, cost; };
    std::array<Shift, 5> shortlist{};
    for (auto& entry : shortlist) {
        entry.cost = count * 256;
    }
    for (int y = -search_y; y <= search_y; y += 2) {
        for (int x = -search_x; x <= search_x; x += 2) {
            const int score = compare(before, after, points, x, y, 4).total;
            const auto slot = std::ranges::find_if(shortlist, [&](const Shift& current) { return score < current.cost; });
            if (slot != shortlist.end()) {
                std::move_backward(slot, shortlist.end() - 1, shortlist.end());
                *slot = {x, y, score};
            }
        }
    }

    int best_x = 0;
    int best_y = 0;
    auto best = zero;
    for (const auto& shift : shortlist) {
        for (int y = std::max(-search_y, shift.y - 1); y <= std::min(search_y, shift.y + 1); ++y) {
            for (int x = std::max(-search_x, shift.x - 1); x <= std::min(search_x, shift.x + 1); ++x) {
                const auto candidate = compare(before, after, points, x, y);
                if (candidate.total < best.total) {
                    best = candidate;
                    best_x = x;
                    best_y = y;
                }
            }
        }
    }

    int agreeing = 0;
    for (std::size_t quadrant = 0; quadrant < zero.by_quadrant.size(); ++quadrant) {
        if (zero.by_quadrant[quadrant] > 8 * count / 4 &&
            best.by_quadrant[quadrant] * 100 <= zero.by_quadrant[quadrant] * 70) {
            ++agreeing;
        }
    }
    const int improvement = 100 * (zero.total - best.total) / zero.total;
    const bool coherent = improvement >= 43 && best.total <= 26 * count && agreeing >= 3;
    const int x = best_x * 1000 / width;
    const int y = best_y * 1000 / height;
    const bool stable = coherent && x * x + y * y < 30 * 30;
    return {x, y, improvement, stable, coherent};
}

bool returned_to(const CameraImage& anchor, const CameraImage& current) {
    const auto points = features(anchor);
    if (points.size() < 100) {
        return false;
    }
    return compare(anchor, current, points, 0, 0).total <= 11 * static_cast<int>(points.size());
}

}  // namespace

CameraImage camera_image(const std::uint8_t* bgra, int source_width, int source_height, std::ptrdiff_t stride) {
    CameraImage result;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            unsigned sum = 0;
            for (int sy = 1; sy <= 5; sy += 2) {
                const auto row = bgra + static_cast<std::ptrdiff_t>((y * 6 + sy) * source_height / (height * 6)) * stride;
                for (int sx = 1; sx <= 5; sx += 2) {
                    const auto pixel = row + ((x * 6 + sx) * source_width / (width * 6)) * 4;
                    sum += 29u * pixel[0] + 150u * pixel[1] + 77u * pixel[2];
                }
            }
            result.luma[y * width + x] = static_cast<std::uint8_t>(sum / (9 * 256));
        }
    }
    return result;
}

std::optional<CameraMark> CameraDetector::observe(Milliseconds time, const CameraImage& image) {
    if (!previous_ || time <= previous_time_ || time - previous_time_ > max_frame_gap) {
        reset();
        previous_ = image;
        previous_time_ = time;
        return {};
    }
    std::optional<CameraMark> result;
    if (pending_ && time - pending_->mark.time > return_window) {
        pending_.reset();
    }
    if (pending_ && returned_to(pending_->anchor, image)) {
        result = pending_->mark;
        result->return_time = time;
        pending_.reset();
        stable_frames_ = 0;
    } else {
        const auto motion = estimate(*previous_, image);
        if (!pending_ && stable_frames_ >= 3 && motion.coherent &&
            motion.x * motion.x + motion.y * motion.y >= 65 * 65) {
            result = CameraMark{next_id_++, time, motion.x, motion.y, motion.improvement, {}};
            pending_ = PendingReturn{*previous_, *result};
        }
        stable_frames_ = motion.stable ? std::min(3, stable_frames_ + 1) : 0;
    }
    previous_ = image;
    previous_time_ = time;
    return result;
}

void CameraDetector::reset() {
    previous_.reset();
    pending_.reset();
    stable_frames_ = 0;
}

}  // namespace neurovision
