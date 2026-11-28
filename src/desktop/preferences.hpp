#pragma once

#include "desktop/locale.hpp"

#include <windows.h>

#include <filesystem>
#include <optional>

namespace neurovision::desktop {

std::filesystem::path preferences_path();
Language system_ui_language(LANGID language = GetUserDefaultUILanguage());
std::optional<Language> read_language_preference(const std::filesystem::path& path);
void write_language_preference(const std::filesystem::path& path, std::optional<Language> choice);

}  // namespace neurovision::desktop
