#pragma once

#include "desktop/text/locale.hpp"

#include <windows.h>

#include <filesystem>
#include <optional>

namespace neurovision::desktop {

std::filesystem::path preferences_path();
// The settings file in `folder` when it can be written there, otherwise in %LOCALAPPDATA%\NeuroVision.
std::filesystem::path preferences_path_for(const std::filesystem::path& folder);
Language system_ui_language(LANGID language = GetUserDefaultUILanguage());
std::optional<Language> read_language_preference(const std::filesystem::path& path);
void write_language_preference(const std::filesystem::path& path, std::optional<Language> choice);

}  // namespace neurovision::desktop
