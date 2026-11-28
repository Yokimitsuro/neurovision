#pragma once

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <optional>

namespace neurovision::desktop {

// Row keys by kind, in this order: activity ids, then camera markers, speech and scene markers.
inline constexpr std::uint64_t camera_row_tag = std::uint64_t{1} << 63;
inline constexpr std::uint64_t speech_row_tag = camera_row_tag | (std::uint64_t{1} << 61);
inline constexpr std::uint64_t scene_row_tag = camera_row_tag | (std::uint64_t{1} << 62);
inline constexpr std::size_t activity_row_limit = 140;
inline constexpr std::size_t marker_row_limit = 40;  // Each for camera and scene markers.
inline constexpr std::size_t speech_row_limit = 80;

// Each kind keeps its own newest rows: dense motion cannot displace markers or speech, and a long run of
// them cannot hide new activity. Keys grow within each kind, so its oldest row comes first.
template <typename Row>
void trim_timeline(std::map<std::uint64_t, Row>& rows) {
    const auto trim = [&rows](std::uint64_t first, std::optional<std::uint64_t> next, std::size_t limit) {
        auto row = rows.lower_bound(first);
        const auto end = next ? rows.lower_bound(*next) : rows.end();
        for (auto count = static_cast<std::size_t>(std::distance(row, end)); count > limit; --count) {
            row = rows.erase(row);
        }
    };
    trim(0, camera_row_tag, activity_row_limit);
    trim(camera_row_tag, speech_row_tag, marker_row_limit);
    trim(speech_row_tag, scene_row_tag, speech_row_limit);
    trim(scene_row_tag, std::nullopt, marker_row_limit);
}

}  // namespace neurovision::desktop
