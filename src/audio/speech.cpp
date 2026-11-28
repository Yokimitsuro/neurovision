#include "audio/speech.hpp"

#include <windows.h>

#include <array>
#include <charconv>

namespace neurovision {
namespace {

std::wstring wide(std::string_view value) {
    const int size = static_cast<int>(value.size());
    const int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, nullptr, 0);
    std::wstring result(length, L'\0');
    if (length) {
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, result.data(), length);
    }
    return result;
}

bool read_time(std::string_view text, Milliseconds& time) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), time);
    return error == std::errc{} && end == text.data() + text.size() && time >= 0;
}

}  // namespace

std::optional<HearingMessage> parse_hearing_line(std::string_view line) {
    if (line == "state\tloading") return HearingMessage{HearingState::loading, {}, {}};
    if (line == "state\tready") return HearingMessage{HearingState::listening, {}, {}};
    if (line.starts_with("error\t")) return HearingMessage{HearingState::failed, wide(line.substr(6)), {}};
    if (!line.starts_with("speech\t")) return std::nullopt;
    line.remove_prefix(7);
    std::array<std::string_view, 3> fields;
    for (auto& field : fields) {
        const auto tab = line.find('\t');
        if (tab == line.npos) return std::nullopt;
        field = line.substr(0, tab);
        line.remove_prefix(tab + 1);
    }
    Speech speech;
    if (!read_time(fields[0], speech.start) || !read_time(fields[1], speech.end) || speech.end < speech.start) {
        return std::nullopt;
    }
    speech.language = wide(fields[2]);
    speech.text = wide(line);
    if (speech.text.empty()) return std::nullopt;
    return HearingMessage{HearingState::listening, {}, std::move(speech)};
}

const char* hearing_state_name(HearingState state) {
    switch (state) {
    case HearingState::loading: return "loading";
    case HearingState::listening: return "listening";
    case HearingState::failed: return "failed";
    case HearingState::off: break;
    }
    return "off";
}

}  // namespace neurovision
