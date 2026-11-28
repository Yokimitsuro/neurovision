#include "vision/perception.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace neurovision {
namespace {

constexpr Milliseconds idle_timeout = 250;
constexpr Milliseconds update_interval = 100;
constexpr std::size_t activity_limit = 32;
constexpr std::size_t history_limit = 128;

struct Region {
    Rect bounds;
    std::uint32_t changed_pixels;
};

std::vector<Region> group_tiles(int width, int height, std::span<const std::uint32_t> pixels) {
    const int columns = (width + tile_size - 1) / tile_size;
    const int rows = (height + tile_size - 1) / tile_size;
    if (width < 1 || height < 1 || pixels.size() != static_cast<std::size_t>(columns * rows)) {
        throw std::invalid_argument("Change grid does not match the texture dimensions");
    }

    std::vector<unsigned char> marked(pixels.size());
    for (int index = 0; index < columns * rows; ++index) {
        const int tile_width = std::min(tile_size, width - index % columns * tile_size);
        const int tile_height = std::min(tile_size, height - index / columns * tile_size);
        const int threshold = (tile_width * tile_height + 127) / 128;
        marked[index] = pixels[index] >= static_cast<std::uint32_t>(threshold);
    }

    std::vector<Region> regions;
    std::vector<int> pending;
    for (int index = 0; index < columns * rows; ++index) {
        if (!marked[index]) {
            continue;
        }

        Region region{{width, height, 0, 0}, 0};
        pending.push_back(index);
        marked[index] = 0;
        while (!pending.empty()) {
            const int tile = pending.back();
            pending.pop_back();
            const int column = tile % columns;
            const int row = tile / columns;
            region.bounds.left = std::min(region.bounds.left, column * tile_size);
            region.bounds.top = std::min(region.bounds.top, row * tile_size);
            region.bounds.right = std::max(region.bounds.right, std::min(width, (column + 1) * tile_size));
            region.bounds.bottom = std::max(region.bounds.bottom, std::min(height, (row + 1) * tile_size));
            region.changed_pixels += pixels[tile];

            const std::array neighbors{
                column > 0 ? tile - 1 : -1, column + 1 < columns ? tile + 1 : -1,
                row > 0 ? tile - columns : -1, row + 1 < rows ? tile + columns : -1,
                // A moving shape can leave a quiet interior between its changing edges.
                column > 1 ? tile - 2 : -1, column + 2 < columns ? tile + 2 : -1,
                row > 1 ? tile - 2 * columns : -1, row + 2 < rows ? tile + 2 * columns : -1,
            };
            for (const int neighbor : neighbors) {
                if (neighbor >= 0 && marked[neighbor]) {
                    marked[neighbor] = 0;
                    pending.push_back(neighbor);
                }
            }
        }
        regions.push_back(region);
    }

    std::stable_sort(regions.begin(), regions.end(), [](const Region& left, const Region& right) {
        return left.changed_pixels > right.changed_pixels;
    });
    if (regions.size() > activity_limit) {
        regions.resize(activity_limit);
    }
    return regions;
}

int gap(const Rect& a, const Rect& b) {
    return std::max({0, a.left - b.right, b.left - a.right}) +
           std::max({0, a.top - b.bottom, b.top - a.bottom});
}

int center_distance(const Rect& a, const Rect& b) {
    return std::abs(a.left + a.right - b.left - b.right) +
           std::abs(a.top + a.bottom - b.top - b.bottom);
}

}  // namespace

std::vector<Event> Perception::observe(Milliseconds time, int width, int height,
                                       std::span<const std::uint32_t> changed_pixels) {
    const auto regions = group_tiles(width, height, changed_pixels);
    auto events = expire(time);
    std::vector<bool> matched(active_.size());
    for (const auto& region : regions) {
        auto best = matched.size();
        int best_distance = width * 2 + height * 2 + 1;
        for (std::size_t index = 0; index < matched.size(); ++index) {
            const auto& previous = active_[index].latest;
            const int distance = center_distance(previous, region.bounds);
            if (!matched[index] && gap(previous, region.bounds) <= tile_size && distance < best_distance) {
                best = index;
                best_distance = distance;
            }
        }

        if (best < matched.size()) {
            auto& activity = active_[best];
            matched[best] = true;
            activity.latest = region.bounds;
            activity.last_seen = time;
            ++activity.observations;
            if (time - activity.last_reported >= update_interval) {
                activity.last_reported = time;
                events.push_back({Phase::updated, time, activity});
            }
        } else if (active_.size() < activity_limit) {
            active_.push_back({next_id_++, region.bounds, region.bounds, time, time, time, 1});
            events.push_back({Phase::started, time, active_.back()});
        }
    }
    return events;
}

std::vector<Event> Perception::expire(Milliseconds time) {
    std::vector<Event> events;
    std::erase_if(active_, [&](const Activity& activity) {
        if (time - activity.last_seen < idle_timeout) {
            return false;
        }
        events.push_back(close(Phase::ended, time, activity));
        return true;
    });
    return events;
}

std::vector<Event> Perception::interrupt(Milliseconds time) {
    std::vector<Event> events;
    for (const auto& activity : active_) {
        events.push_back(close(Phase::interrupted, time, activity));
    }
    active_.clear();
    return events;
}

Event Perception::close(Phase phase, Milliseconds time, const Activity& activity) {
    const Event event{phase, time, activity};
    if (history_.size() == history_limit) {
        history_.pop_front();
    }
    history_.push_back(event);
    return event;
}

}  // namespace neurovision
