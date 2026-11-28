#pragma once

#include "audio/speech.hpp"
#include "audio/system_audio.hpp"
#include "desktop/services/update_queue.hpp"
#include "desktop/text/locale.hpp"
#include "integrations/assistant_process.hpp"
#include "integrations/local_feed.hpp"

#include <memory>
#include <optional>
#include <string>

namespace neurovision::desktop {

// Transcribes what the computer plays while a session runs. System audio goes into a private shared ring,
// and a Python helper with whisper.cpp turns the speech in it into text that comes back through the update
// queue. Video files are not heard, because their audio does not play while they are analyzed.
class Listening {
public:
    explicit Listening(UpdateQueue& queue) : queue_(queue) {}
    ~Listening() { stop(); }
    Listening(const Listening&) = delete;
    Listening& operator=(const Listening&) = delete;

    bool wanted() const { return wanted_; }
    void want(bool on) { wanted_ = on; }

    // Starts listening for a session; its first sample is at session time `origin`. On failure the reason
    // shows in status().
    void start(std::uint64_t session_id, Milliseconds origin);
    void stop();

    // Applies a helper message on the window thread and returns the words it carried, if any.
    std::optional<Speech> receive(const HearingUpdate& update);

    HearingState state() const { return state_; }
    Text status() const;  // The line under the switch.

private:
    void fail(std::wstring problem);

    UpdateQueue& queue_;
    bool wanted_ = false;
    std::optional<AudioFeed> feed_;
    std::unique_ptr<SystemAudio> audio_;
    PythonHelper helper_;
    std::uint64_t generation_ = 0;
    HearingState state_ = HearingState::off;
    std::wstring problem_;
};

}  // namespace neurovision::desktop
