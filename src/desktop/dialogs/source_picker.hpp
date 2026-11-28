#pragma once

#include "capture/camera_capture.hpp"
#include "desktop/text/locale.hpp"
#include "capture/scoped_capture.hpp"

#include <filesystem>
#include <optional>

namespace neurovision {

std::optional<std::filesystem::path> choose_video(HWND owner, Language language);
std::optional<WindowTarget> choose_window(HWND owner, Language language);
std::optional<RegionTarget> choose_region(HWND owner, Language language);
std::optional<CameraDevice> choose_camera(HWND owner, Language language);

}  // namespace neurovision
