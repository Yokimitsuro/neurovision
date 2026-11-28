#pragma once

#include "vision/camera_motion.hpp"
#include "vision/reading.hpp"
#include "vision/scene.hpp"
#include "capture/scoped_capture.hpp"
#include "capture/visual_frame.hpp"

#include <exception>
#include <filesystem>
#include <variant>

namespace neurovision {

enum class SourceKind { monitor, video_file, window, region, camera };
enum class VideoPlayback { real_time, as_fast_as_possible };

struct SourceInfo {
    Milliseconds time;
    int width, height;
    DXGI_MODE_ROTATION rotation;
    SourceKind kind = SourceKind::monitor;
    Milliseconds duration = 0;
};

struct Disconnected {
    Milliseconds time;
    bool hidden_window = false;
};

struct ReaderStatus {
    bool available;
    std::wstring message;
};

struct SessionStats {
    Milliseconds time;
    std::uint64_t frames, coalesced, retained;
    bool done;
};

using SessionUpdate = std::variant<SourceInfo, Disconnected, Event, Reading, ReaderStatus, SessionStats,
                                   CameraMark, SceneMark, VisualFrame, VisualDetail>;
using SessionSink = std::function<void(SessionUpdate)>;
using VisualPermission = std::function<bool()>;
struct CameraDevice;

void observe_monitor(const Monitor& monitor, bool read_text, Milliseconds duration,
                     const std::function<bool()>& should_stop, const SessionSink& sink,
                     const VisualPermission& share_frames = {}, const VisualPermission& share_details = {});
void observe_scoped(const ScopedTarget& target, bool read_text, const std::function<bool()>& should_stop,
                    const SessionSink& sink, const VisualPermission& share_frames = {}, const VisualPermission& share_details = {});
void observe_camera(const CameraDevice& device, bool read_text, const std::function<bool()>& should_stop,
                    const SessionSink& sink, const VisualPermission& share_frames = {}, const VisualPermission& share_details = {});
void observe_video(const std::filesystem::path& path, bool read_text,
                   const std::function<bool()>& should_stop, const SessionSink& sink,
                   VideoPlayback speed = VideoPlayback::real_time, const VisualPermission& share_frames = {},
                   const VisualPermission& share_details = {});

}  // namespace neurovision
