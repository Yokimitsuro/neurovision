#include "desktop/services/capture_session.hpp"

#include <winrt/base.h>

#include <limits>

namespace neurovision::desktop {

void CaptureSession::start(CaptureChoice choice, bool read_text, bool window_excluded) {
    const auto* file = std::get_if<std::filesystem::path>(&choice);
    const auto* scope = std::get_if<ScopedTarget>(&choice);
    const auto* window = scope ? std::get_if<WindowTarget>(scope) : nullptr;
    const auto* camera = std::get_if<CameraDevice>(&choice);
    video_ = file != nullptr;
    camera_ = camera != nullptr;
    source_name_ = file ? file->filename().wstring() : (window ? window->title : (camera ? camera->name : std::wstring{}));
    paused_ = false;
    read_text_ = read_text;
    window_excluded_ = window_excluded;
    state_ = CaptureState::preparing;
    failure_ = S_OK;
    session_id_ = GetTickCount64();
    source_.reset();
    reader_.reset();
    stats_.reset();
    worker_ = std::jthread([this, choice = std::move(choice), read_text](std::stop_token stop) {
        observe(stop, choice, read_text);
    });
}

void CaptureSession::observe(std::stop_token stop, const CaptureChoice& choice, bool read_text) {
    try {
        const auto should_stop = [&] { return stop.stop_requested(); };
        const auto sink = [&](SessionUpdate update) { queue_.post(std::move(update)); };
        const VisualSharing sharing{
            [this] { return share_images_.load() || share_details_.load(); },
            [this] { return share_details_.load(); },
            focus_,
            [this] { return share_images_.load(); },
        };
        if (const auto* file = std::get_if<std::filesystem::path>(&choice)) {
            observe_video(*file, read_text, should_stop, sink, VideoPlayback::real_time, sharing);
        } else if (const auto* target = std::get_if<ScopedTarget>(&choice)) {
            observe_scoped(*target, read_text, should_stop, sink, sharing);
        } else if (const auto* camera = std::get_if<CameraDevice>(&choice)) {
            observe_camera(*camera, read_text, should_stop, sink, sharing);
        } else {
            observe_monitor(std::get<Monitor>(choice), read_text, std::numeric_limits<Milliseconds>::max(),
                            should_stop, sink, sharing);
        }
    } catch (const GraphicsError& error) {
        queue_.post(CaptureFailed{error.code()});
    } catch (const winrt::hresult_error& error) {
        queue_.post(CaptureFailed{error.code()});
    } catch (const std::exception&) {
        queue_.post(CaptureFailed{S_OK});
    } catch (...) {
        queue_.post(CaptureFailed{E_UNEXPECTED});
    }
    // Everything the session opened is closed by now; the window joins this thread only after this message.
    queue_.post(CaptureFinished{});
}

void CaptureSession::stop() {
    if (running() && !stopping_) {
        stopping_ = true;
        state_ = CaptureState::stopping;
        worker_.request_stop();
    }
}

void CaptureSession::finished() {
    if (worker_.joinable()) {
        worker_.join();
    }
    stopping_ = false;
    paused_ = false;
    if (state_ != CaptureState::failed) {
        state_ = CaptureState::idle;
    }
}

void CaptureSession::fail(HRESULT code) {
    state_ = CaptureState::failed;
    failure_ = code;
}

bool CaptureSession::source_arrived(const SourceInfo& source) {
    source_ = source;
    if (stopping_) {
        return false;
    }
    state_ = CaptureState::observing;
    if (!paused_) {
        return false;
    }
    paused_ = false;
    session_id_ = GetTickCount64();
    return true;
}

bool CaptureSession::source_lost(const Disconnected& lost) {
    if (stopping_) {
        return false;
    }
    paused_ = paused_ || lost.hidden_window;
    state_ = CaptureState::reconnecting;
    return lost.hidden_window;
}

const char* CaptureSession::feed_state() const {
    switch (state_) {
    case CaptureState::preparing: return "starting";
    case CaptureState::observing: return "observing";
    case CaptureState::reconnecting: return paused_ ? "paused" : "reconnecting";
    case CaptureState::stopping: return "stopping";
    case CaptureState::failed: return "failed";
    case CaptureState::idle: break;
    }
    return "idle";
}

}  // namespace neurovision::desktop
