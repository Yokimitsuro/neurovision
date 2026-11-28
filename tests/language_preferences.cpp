#include "desktop/text/preferences.hpp"

#include <iostream>

int main() {
    using namespace neurovision;
    using namespace neurovision::desktop;

    wchar_t folder[MAX_PATH]{}, filename[MAX_PATH]{};
    const auto length = GetTempPathW(ARRAYSIZE(folder), folder);
    if (length == 0 || length >= ARRAYSIZE(folder) || !GetTempFileNameW(folder, L"nvl", 0, filename)) return 1;
    const std::filesystem::path path(filename);
    const bool defaults =
        !read_language_preference(path) &&
        system_ui_language(MAKELANGID(LANG_SPANISH, SUBLANG_SPANISH_MEXICAN)) == Language::spanish &&
        system_ui_language(MAKELANGID(LANG_FRENCH, SUBLANG_FRENCH_CANADIAN)) == Language::french &&
        system_ui_language(MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_UK)) == Language::english &&
        system_ui_language(MAKELANGID(LANG_JAPANESE, SUBLANG_DEFAULT)) == Language::english;
    write_language_preference(path, Language::french);
    const bool override_saved = read_language_preference(path) == Language::french;
    write_language_preference(path, std::nullopt);
    const bool system_restored = !read_language_preference(path);
    WritePrivateProfileStringW(L"Interface", L"Language", L"unknown", filename);
    const bool invalid_ignored = !read_language_preference(path);
    DeleteFileW(filename);

    // A writable folder keeps the file beside the program; a folder that cannot be written uses the profile.
    const auto writable = std::filesystem::path(folder);
    const auto missing = writable / (L"neurovision-missing-" + std::to_wstring(GetCurrentProcessId()));
    wchar_t local[MAX_PATH]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    const bool beside = preferences_path_for(writable) == writable / L"NeuroVision.ini";
    const bool profile = preferences_path_for(missing) == std::filesystem::path(local) / L"NeuroVision" / L"NeuroVision.ini";

    if (defaults && override_saved && system_restored && invalid_ignored && beside && profile) return 0;
    std::cerr << "System language or manual preference did not resolve correctly.\n";
    return 1;
}
