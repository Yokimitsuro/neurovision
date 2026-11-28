#pragma once

#include "capture/visual_frame.hpp"

#include <cstdint>
#include <vector>

namespace neurovision {

// Encodes an RGB frame as a JPEG with Windows Imaging Component. Returns nothing when encoding fails.
std::vector<std::uint8_t> encode_jpeg(const VisualFrame& image, float quality = .82f);

}  // namespace neurovision
