#include "desktop/services/listening.hpp"

namespace neurovision::desktop {

void Listening::start(std::uint64_t session_id, Milliseconds origin) {
    stop();
    if (!wanted_) {
        return;
    }
    const auto identifier = private_feed_identifier();
    if (identifier.empty()) {
        return fail(L"failed");
    }
    feed_.emplace(L"." + identifier);
    if (!feed_->enable()) {
        return fail(L"failed");
    }
    feed_->begin(session_id, origin);
    // The capture thread writes the ring; stop() ends that thread before the ring closes.
    audio_ = std::make_unique<SystemAudio>([feed = &*feed_](std::span<const std::int16_t> samples) { feed->write(samples); });

    const auto generation = ++generation_;
    const auto root = application_folder();
    const auto arguments = L"--private " + identifier + L" --engine-root \"" + (root / L"hearing-engine").native() + L"\"";
    const auto started = helper_.start(root / L"cli" / L"neurovision_ear.py", arguments, {},
        [this, generation](std::string_view line) {
            if (auto message = parse_hearing_line(line)) {
                queue_.post(HearingUpdate{generation, std::move(*message)});
            }
        },
        [this, generation] { queue_.post(HearingUpdate{generation, {HearingState::failed, L"stopped", {}}}); });
    if (started == AssistantStart::started) {
        state_ = HearingState::loading;
        problem_.clear();
        return;
    }
    fail(started == AssistantStart::missing_python ? L"missing_python" : L"failed");
}

void Listening::stop() {
    ++generation_;  // Whatever the old helper still sends is ignored.
    helper_.stop();
    audio_.reset();
    feed_.reset();
    state_ = HearingState::off;
}

void Listening::fail(std::wstring problem) {
    stop();
    state_ = HearingState::failed;
    problem_ = std::move(problem);
}

std::optional<Speech> Listening::receive(const HearingUpdate& update) {
    if (update.generation != generation_ || state_ == HearingState::off) {
        return std::nullopt;
    }
    const auto& message = update.message;
    if (message.speech) {
        state_ = HearingState::listening;
        return message.speech;
    }
    if (message.state == HearingState::failed) {
        fail(message.problem);
    } else {
        state_ = message.state;
    }
    return std::nullopt;
}

Text Listening::status() const {
    switch (state_) {
    case HearingState::loading: return Text::hearing_loading;
    case HearingState::listening: return Text::hearing_on;
    case HearingState::failed:
        if (problem_ == L"missing_engine") return Text::hearing_missing_engine;
        if (problem_ == L"missing_python") return Text::hearing_missing_python;
        return Text::hearing_failed;
    case HearingState::off: break;
    }
    return Text::listen_hint;
}

}  // namespace neurovision::desktop
