#pragma once

#include "vision/perception.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace neurovision {

// Words heard in the system audio, transcribed locally.
struct Speech {
    std::uint64_t id = 0;
    Milliseconds start = 0;  // Session time when the words began.
    Milliseconds end = 0;
    std::wstring language;   // Whisper's language code, such as es or en.
    std::wstring text;
};

enum class HearingState { off, loading, listening, failed };

// One line from the hearing helper: a state change, an error code or transcribed speech.
struct HearingMessage {
    HearingState state = HearingState::listening;
    std::wstring problem;  // Error code when the state is failed, such as missing_engine.
    std::optional<Speech> speech;
};

// Reads "state<TAB>loading", "state<TAB>ready", "error<TAB>CODE" and
// "speech<TAB>START_MS<TAB>END_MS<TAB>LANGUAGE<TAB>TEXT". Returns nothing for anything else.
std::optional<HearingMessage> parse_hearing_line(std::string_view line);

const char* hearing_state_name(HearingState state);

}  // namespace neurovision
