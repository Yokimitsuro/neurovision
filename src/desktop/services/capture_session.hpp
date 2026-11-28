#pragma once

#include "capture/camera_capture.hpp"
#include "desktop/services/update_queue.hpp"
#include "session/session.hpp"

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>
#include <variant>

namespace neurovision::desktop {

using CaptureChoice = std::variant<Monitor, std::filesystem::path, ScopedTarget, CameraDevice>;

enum class CaptureState { idle, preparing, observing, reconnecting, stopping, failed };

// Observes one source on a worker thread and tracks what the window shows about it.
// The worker posts session updates to the queue and always ends with CaptureFinished.
class CaptureSession {
public:
    // `share_images` and `share_details` are read by the worker while it runs; it answers focus requests
    // through `focus`, which must outlive the worker.
    CaptureSession(UpdateQueue& queue, const std::atomic_bool& share_images, const std::atomic_bool& share_details,
                   FocusPort focus)
        : queue_(queue), share_images_(share_images), share_details_(share_details), focus_(std::move(focus)) {}

    void start(CaptureChoice choice, bool read_text, bool window_excluded);
    void stop();      // Asks the worker to stop; CaptureFinished follows.
    void finished();  // Joins the worker once CaptureFinished arrived.
    void fail(HRESULT code);

    // Returns true when a hidden window is visible again; the session then gets a new id.
    bool source_arrived(const SourceInfo& source);
    // Returns true when the observed window was hidden, which pauses the session.
    bool source_lost(const Disconnected& lost);
    void reader_changed(const ReaderStatus& reader) { reader_ = reader; }
    void stats_changed(const SessionStats& stats) { stats_ = stats; }

    bool running() const { return worker_.joinable(); }
    bool stopping() const { return stopping_; }
    bool paused() const { return paused_; }
    CaptureState state() const { return state_; }
    HRESULT failure() const { return failure_; }
    bool video() const { return video_; }
    bool camera() const { return camera_; }
    bool reads_text() const { return read_text_; }
    bool window_excluded() const { return window_excluded_; }
    const std::wstring& source_name() const { return source_name_; }
    const std::optional<SourceInfo>& source() const { return source_; }
    const std::optional<ReaderStatus>& reader() const { return reader_; }
    const std::optional<SessionStats>& stats() const { return stats_; }
    std::uint64_t session_id() const { return session_id_; }
    const char* feed_state() const;  // The state name published to MCP clients.

private:
    void observe(std::stop_token stop, const CaptureChoice& choice, bool read_text);

    UpdateQueue& queue_;
    const std::atomic_bool& share_images_;
    const std::atomic_bool& share_details_;
    FocusPort focus_;
    std::jthread worker_;
    CaptureState state_ = CaptureState::idle;
    HRESULT failure_ = S_OK;
    bool stopping_ = false;
    bool paused_ = false;
    bool video_ = false;
    bool camera_ = false;
    bool read_text_ = false;
    bool window_excluded_ = false;
    std::wstring source_name_;
    std::optional<SourceInfo> source_;
    std::optional<ReaderStatus> reader_;
    std::optional<SessionStats> stats_;
    std::uint64_t session_id_ = 0;
};

}  // namespace neurovision::desktop
