#pragma once

#include "audio/speech.hpp"
#include "integrations/assistant_process.hpp"
#include "session/session.hpp"

#include <cstdint>
#include <deque>
#include <mutex>
#include <variant>

namespace neurovision::desktop {

struct CaptureFailed {
    HRESULT code;
};

// The capture thread has released its devices and is about to end.
struct CaptureFinished {};

struct AssistantUpdate {
    std::uint64_t generation;  // Messages from an observer that was stopped since are ignored.
    AssistantMessage message;
};

struct ConnectionTestUpdate {
    std::uint64_t generation;
    AssistantMessage message;
};

struct HearingUpdate {
    std::uint64_t generation;  // Messages from a listener that was stopped since are ignored.
    HearingMessage message;
};

using WindowUpdate = std::variant<SessionUpdate, CaptureFailed, CaptureFinished, AssistantUpdate, ConnectionTestUpdate,
                                  HearingUpdate>;

// Carries updates from worker threads to the window, which drains it on its timer.
class UpdateQueue {
public:
    static constexpr std::size_t message_limit = 8192;
    static constexpr std::size_t image_limit = 8;  // About 2 MB of reduced frames while the window is busy.

    void post(WindowUpdate update);
    std::deque<WindowUpdate> take_all();

private:
    std::mutex mutex_;
    std::deque<WindowUpdate> updates_;
    std::size_t images_ = 0;
};

}  // namespace neurovision::desktop
