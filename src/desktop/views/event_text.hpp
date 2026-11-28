#pragma once

#include "desktop/text/locale.hpp"
#include "vision/camera_motion.hpp"
#include "vision/reading.hpp"
#include "vision/scene.hpp"

#include <string>

namespace neurovision::desktop {

// Descriptions of readings and markers shared by the timeline and the memory report.
Text kind_label(ReadingKind kind);
Text kind_label(SceneKind kind);
Text kind_label(const CameraMark& mark);
std::wstring camera_summary(const Translator& t, const CameraMark& mark);
std::wstring scene_summary(const Translator& t, const SceneMark& mark);

}  // namespace neurovision::desktop
