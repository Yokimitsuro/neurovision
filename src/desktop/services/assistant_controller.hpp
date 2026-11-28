#pragma once

#include "desktop/services/update_queue.hpp"
#include "integrations/assistant_process.hpp"
#include "integrations/local_feed.hpp"

#include <atomic>
#include <deque>
#include <optional>
#include <string>

namespace neurovision::desktop {

// Runs the AI observer process, keeps its alert history and runs connection tests.
// Process messages reach the window through the update queue.
class AssistantController {
public:
    static constexpr std::size_t alert_history_limit = 80;

    explicit AssistantController(UpdateQueue& queue) : queue_(queue) {}

    // Starting takes two steps so the window can publish a first snapshot into the private feeds
    // before the observer reads them.
    bool open_feeds(std::uint64_t session_id);
    bool launch(AssistantSettings settings, const wchar_t* language);
    void fail(std::wstring error = {});
    void stop();

    struct Outcome {
        bool current = false;               // False for messages from an observer stopped since.
        std::optional<std::wstring> alert;  // A new alert to show and notify.
        bool stopped = false;               // The observer ended with an error.
    };
    Outcome receive(const AssistantUpdate& update);

    void test_connection(AssistantSettings settings, const wchar_t* language);
    void reset_test();
    void receive_test(const ConnectionTestUpdate& update);
    const AssistantMessage& test_result() const { return test_result_; }
    bool test_running() const { return test_result_.signal == AssistantSignal::loading; }

    // The live images and session snapshot the observer reads.
    void push_frame(const VisualFrame& frame);
    void push_detail(const VisualDetail& detail);
    void clear_frames();
    void publish(std::string_view snapshot);
    bool reads_snapshots() const { return context_.has_value(); }

    // Alerts the next observer receives as context after a restart.
    void forget_history() { remembered_ = 0; }
    void clear_alerts();

    const std::atomic_bool& watching() const { return watching_; }
    bool editable() const { return !watching_.load(); }  // Settings are locked while frames are shared.
    AssistantSignal state() const { return state_; }
    const std::wstring& error() const { return error_; }
    const std::deque<AssistantMessage>& alerts() const { return alerts_; }

private:
    UpdateQueue& queue_;
    AssistantProcess process_;
    AssistantProcess test_process_;
    std::wstring identifier_;
    std::optional<VisualFeed> frames_;
    std::optional<LocalFeed> context_;
    std::atomic_bool watching_{false};
    AssistantSignal state_ = AssistantSignal::stopped;
    std::wstring error_;
    std::uint64_t generation_ = 0;
    std::uint64_t test_generation_ = 0;
    AssistantMessage test_result_{AssistantSignal::stopped, 0, {}};
    std::deque<AssistantMessage> alerts_;
    std::size_t remembered_ = 0;
};

}  // namespace neurovision::desktop
