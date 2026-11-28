#include "desktop/text/preferences.hpp"

namespace neurovision::desktop {
namespace {

constexpr wchar_t settings_file[] = L"NeuroVision.ini";
constexpr wchar_t interface_section[] = L"Interface";
constexpr wchar_t language_key[] = L"Language";
constexpr DWORD executable_path_capacity = 32'768;

}  // namespace

std::filesystem::path preferences_path() {
    std::wstring filename(executable_path_capacity, L'\0');
    const auto length = GetModuleFileNameW(nullptr, filename.data(), executable_path_capacity);
    if (length == 0 || length >= filename.size()) return {};
    filename.resize(length);
    return preferences_path_for(std::filesystem::path(filename).parent_path());
}

std::filesystem::path preferences_path_for(const std::filesystem::path& folder) {
    // A portable copy keeps its settings beside the executable. Under Program Files a 64-bit process gets no
    // file virtualization, so the choice would be lost on every launch; the user profile keeps it instead.
    const auto probe = folder / (L".neurovision-" + std::to_wstring(GetCurrentProcessId()) + L".tmp");
    const auto handle = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                    FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        CloseHandle(handle);
        return folder / settings_file;
    }
    wchar_t local[MAX_PATH]{};
    const auto length = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    const auto profile = std::filesystem::path(local) / L"NeuroVision";
    std::error_code error;
    std::filesystem::create_directories(profile, error);
    return error ? std::filesystem::path{} : profile / settings_file;
}

Language system_ui_language(LANGID language) {
    switch (PRIMARYLANGID(language)) {
    case LANG_SPANISH: return Language::spanish;
    case LANG_FRENCH: return Language::french;
    default: return Language::english;
    }
}

std::optional<Language> read_language_preference(const std::filesystem::path& path) {
    if (path.empty()) return {};
    wchar_t value[16]{};
    GetPrivateProfileStringW(interface_section, language_key, L"", value, ARRAYSIZE(value), path.c_str());
    for (std::size_t index = 0; index < language_names.size(); ++index) {
        if (value == std::to_wstring(index)) return static_cast<Language>(index);
    }
    return {};
}

void write_language_preference(const std::filesystem::path& path, std::optional<Language> choice) {
    if (path.empty()) return;
    const auto value = choice ? std::to_wstring(static_cast<std::size_t>(*choice)) : std::wstring{};
    WritePrivateProfileStringW(interface_section, language_key, choice ? value.c_str() : nullptr, path.c_str());
}

}  // namespace neurovision::desktop
