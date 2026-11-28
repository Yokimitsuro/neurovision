#include "vision/scene.hpp"

#include <algorithm>
#include <cmath>

namespace neurovision {
namespace {

constexpr int pixels = CameraImage::width * CameraImage::height;

struct Difference {
    int absolute = 0;
    int visible = 0;
    int small = 0;

    int mean() const { return absolute / pixels; }
};

Difference difference(const CameraImage& before, const CameraImage& after) {
    Difference result;
    for (std::size_t i = 0; i < before.luma.size(); ++i) {
        const auto delta = std::abs(before.luma[i] - after.luma[i]);
        result.absolute += delta;
        result.small += delta >= 8;
        result.visible += delta >= 30;
    }
    return result;
}

int histogram_change(const CameraImage& before, const CameraImage& after) {
    std::array<int, 16> bins{};
    for (std::size_t i = 0; i < before.luma.size(); ++i) {
        ++bins[before.luma[i] / 16];
        --bins[after.luma[i] / 16];
    }
    int distance = 0;
    for (const int bin : bins) {
        distance += std::abs(bin);
    }
    return distance * 100 / (2 * pixels);
}

bool nearly_dark(const CameraImage& image) {
    const auto dark = std::ranges::count_if(image.luma, [](std::uint8_t brightness) { return brightness <= 25; });
    return dark * 100 >= pixels * 96;
}

bool almost_still(const Difference& delta) {
    return delta.absolute <= pixels * 2 && delta.small * 100 <= pixels * 2;
}

}  // namespace

void SceneDetector::extend(Interval& interval, SceneKind kind, Milliseconds time, Milliseconds minimum,
                           std::vector<SceneMark>& marks) {
    if (!interval.since) {
        interval.since = time;
    }
    if (!interval.published && time - *interval.since >= minimum) {
        interval.published = SceneMark{next_id_++, kind, *interval.since, {}, 0};
        marks.push_back(*interval.published);
    }
}

void SceneDetector::close(Interval& interval, Milliseconds time, std::vector<SceneMark>& marks) {
    if (interval.published) {
        interval.published->end_time = time;
        marks.push_back(*interval.published);
    }
    interval = {};
}

std::vector<SceneMark> SceneDetector::observe(Milliseconds time, const CameraImage& image, bool camera_shift) {
    std::vector<SceneMark> marks;
    if (previous_ && time < last_time_) {
        return marks;
    }
    if (previous_ && time - last_time_ > 250) {
        marks = finish(last_time_);
    }

    const bool dark = nearly_dark(image);
    if (dark) {
        if (dark_exit_ && time - *dark_exit_ > 70) {
            close(dark_, *dark_exit_, marks);
        }
        dark_exit_.reset();
        extend(dark_, SceneKind::dark, time, 500, marks);
    } else if (dark_.since) {
        if (!dark_exit_) {
            dark_exit_ = time;
        } else if (time - *dark_exit_ >= 70) {
            close(dark_, *dark_exit_, marks);
            dark_exit_.reset();
        }
    }

    if (dark) {
        close(still_, time, marks);
        still_anchor_.reset();
    } else if (!still_anchor_ || !almost_still(difference(*still_anchor_, image))) {
        close(still_, time, marks);
        still_anchor_ = image;
        extend(still_, SceneKind::still, time, 2000, marks);
    } else {
        extend(still_, SceneKind::still, time, 2000, marks);
    }

    if (previous_) {
        const auto delta = difference(*previous_, image);
        const auto mean = delta.mean();
        if (boundary_ && time - boundary_->time >= 115) {
            const auto before = difference(boundary_->before, image).mean();
            const auto after = difference(boundary_->after, image).mean();
            if (!dark && before >= 25 && before - after >= 14 && after <= 32) {
                marks.push_back({next_id_++, SceneKind::change, boundary_->time, {}, boundary_->changed_percent});
            }
            boundary_.reset();
        }
        if (!camera_shift && !boundary_ && !dark && !previous_dark_ && mean >= 34 &&
            mean >= previous_delta_ * 2 + 8 && delta.visible * 100 >= pixels * 55 &&
            (mean >= 49 || histogram_change(*previous_, image) >= 17)) {
            boundary_ = Boundary{time, *previous_, image, delta.visible * 100 / pixels};
        }
        previous_delta_ = mean;
    }
    previous_ = image;
    previous_dark_ = dark;
    last_time_ = time;
    return marks;
}

std::vector<SceneMark> SceneDetector::finish(Milliseconds time) {
    std::vector<SceneMark> marks;
    close(dark_, dark_exit_.value_or(time), marks);
    close(still_, time, marks);
    previous_.reset();
    still_anchor_.reset();
    boundary_.reset();
    dark_exit_.reset();
    previous_delta_ = 0;
    previous_dark_ = false;
    return marks;
}

}  // namespace neurovision
