#include "desktop/services/assistant_controller.hpp"
#include "desktop/text/text_format.hpp"

#include <algorithm>

namespace neurovision::desktop {
namespace {

// Codes the alerts view translates; other failures have no specific explanation.
std::wstring start_failure(AssistantStart result) {
    switch (result) {
    case AssistantStart::missing_python: return L"missing_python";
    case AssistantStart::missing_script: return L"missing_script";
    default: return {};
    }
}

}  // namespace

bool AssistantController::open_feeds(std::uint64_t session_id) {
    stop();
    identifier_ = private_feed_identifier();
    if (identifier_.empty()) {
        return false;
    }
    const auto suffix = L"." + identifier_;
    frames_.emplace(suffix, true, false);  // The observer reads details but never asks for a focus.
    context_.emplace(FeedKind::events, suffix);
    if (!frames_->enable() || !context_->enable()) {
        return false;
    }
    frames_->begin(session_id);
    return true;
}

bool AssistantController::launch(AssistantSettings settings, const wchar_t* language) {
    for (auto alert = alerts_.end() - static_cast<std::ptrdiff_t>(remembered_); alert != alerts_.end(); ++alert) {
        settings.history.push_back({AssistantSignal::alert, alert->time, preview(alert->text)});
    }
    const auto generation = generation_;
    const auto started = process_.start(identifier_, language, settings, [this, generation](AssistantMessage message) {
        queue_.post(AssistantUpdate{generation, std::move(message)});
    });
    if (started != AssistantStart::started) {
        fail(start_failure(started));
        return false;
    }
    state_ = AssistantSignal::loading;
    watching_.store(true);
    return true;
}

void AssistantController::fail(std::wstring error) {
    stop();
    state_ = AssistantSignal::error;
    error_ = std::move(error);
}

void AssistantController::stop() {
    ++generation_;
    watching_.store(false);
    process_.stop();
    frames_.reset();
    context_.reset();
    state_ = AssistantSignal::stopped;
    error_.clear();
}

AssistantController::Outcome AssistantController::receive(const AssistantUpdate& update) {
    if (update.generation != generation_) {
        return {};
    }
    Outcome outcome{.current = true};
    const auto& message = update.message;
    switch (message.signal) {
    case AssistantSignal::alert:
        if (alerts_.size() == alert_history_limit) {
            alerts_.pop_front();
        }
        alerts_.push_back(message);
        remembered_ = std::min(remembered_ + 1, alerts_.size());
        outcome.alert = message.text;
        break;
    case AssistantSignal::ready:
        state_ = AssistantSignal::ready;
        error_.clear();
        break;
    case AssistantSignal::retrying:
        state_ = AssistantSignal::retrying;
        error_ = message.text;
        break;
    case AssistantSignal::error:
    case AssistantSignal::stopped:
        fail(message.text);
        outcome.stopped = true;
        break;
    case AssistantSignal::loading:
        break;
    }
    return outcome;
}

void AssistantController::test_connection(AssistantSettings settings, const wchar_t* language) {
    if (watching_.load() || test_running()) {
        return;
    }
    settings.test_connection = true;
    const auto generation = ++test_generation_;
    const auto started = test_process_.start({}, language, settings, [this, generation](AssistantMessage message) {
        queue_.post(ConnectionTestUpdate{generation, std::move(message)});
    });
    test_result_ = started == AssistantStart::started ? AssistantMessage{AssistantSignal::loading, 0, {}} :
                                                        AssistantMessage{AssistantSignal::error, 0, start_failure(started)};
}

void AssistantController::reset_test() {
    ++test_generation_;
    test_process_.stop();
    test_result_ = {AssistantSignal::stopped, 0, {}};
}

void AssistantController::receive_test(const ConnectionTestUpdate& update) {
    if (update.generation != test_generation_ || !test_running()) {
        return;
    }
    test_result_ = update.message;
    if (test_result_.signal == AssistantSignal::stopped) {
        test_result_.signal = AssistantSignal::error;  // The test process ended without a verdict.
    }
    test_process_.stop();
}

void AssistantController::push_frame(const VisualFrame& frame) {
    if (frames_) frames_->push(frame);
}

void AssistantController::push_detail(const VisualDetail& detail) {
    if (frames_) frames_->push_detail(detail);
}

void AssistantController::clear_frames() {
    if (frames_) frames_->clear();
}

void AssistantController::publish(std::string_view snapshot) {
    if (context_) context_->publish(snapshot);
}

void AssistantController::clear_alerts() {
    alerts_.clear();
    remembered_ = 0;
}

}  // namespace neurovision::desktop
