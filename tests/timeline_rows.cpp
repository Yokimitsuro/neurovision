#include "desktop/model/timeline_rows.hpp"

#include <iostream>

int main() {
    using namespace neurovision::desktop;

    // Fill the timeline with markers first, as a long video or many window switches would.
    std::map<std::uint64_t, int> rows;
    for (std::uint64_t id = 1; id <= 300; ++id) {
        rows[camera_row_tag | id] = 0;
        rows[scene_row_tag | id] = 0;
        trim_timeline(rows);
    }
    rows[1] = 0;
    trim_timeline(rows);
    const bool activity_kept = rows.contains(1);

    for (std::uint64_t id = 2; id <= 500; ++id) {
        rows[id] = 0;
        trim_timeline(rows);
    }
    rows[camera_row_tag | 301] = 0;
    trim_timeline(rows);
    const bool marker_kept = rows.contains(camera_row_tag | 301);
    const bool newest_activity_kept = rows.contains(500) && !rows.contains(1);
    const auto count = [&](std::uint64_t first, std::uint64_t next) {
        return std::distance(rows.lower_bound(first), next ? rows.lower_bound(next) : rows.end());
    };
    const bool bounded = count(0, camera_row_tag) == activity_row_limit &&
                         count(camera_row_tag, scene_row_tag) == marker_row_limit &&
                         count(scene_row_tag, 0) == marker_row_limit &&
                         rows.contains(scene_row_tag | 300) && !rows.contains(scene_row_tag | 1);

    if (activity_kept && marker_kept && newest_activity_kept && bounded) return 0;
    std::cerr << "The timeline must keep the newest rows of each kind.\n";
    return 1;
}
