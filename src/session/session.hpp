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

// Where a source sits on the desktop, so clients can relate the mouse pointer to it. Monitors and screen
// areas keep a fixed rectangle in physical desktop pixels; a window is followed through its handle.
struct SourcePlace {
    RECT screen{};
    HWND window = nullptr;
};

struct SourceInfo {
    Milliseconds time;
    int width, height;
    DXGI_MODE_ROTATION rotation;
    SourceKind kind = SourceKind::monitor;
    Milliseconds duration = 0;
    SourcePlace place{};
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

// A picture of the whole source for the visual memory, taken when the image changed noticeably.
struct Keyframe {
    VisualFrame image;
};

using SessionUpdate = std::variant<SourceInfo, Disconnected, Event, Reading, ReaderStatus, SessionStats,
                                   CameraMark, SceneMark, VisualFrame, VisualDetail, Keyframe>;
using SessionSink = std::function<void(SessionUpdate)>;
using VisualPermission = std::function<bool()>;
struct CameraDevice;

// A full-resolution look at part of the source that an MCP client asked for. An empty region means the
// whole source; `max_edge` limits the longest side of the answer.
struct FocusRequest {
    std::uint64_t id = 0;
    Rect region{};
    int max_edge = focus_max_edge;
};

// What answers a focus request: the clamped region and its image, plus the source's size and place so the
// client can relate the mouse pointer to the image. An empty image means the region was outside the source.
struct FocusReply {
    Rect region{};
    VisualFrame image;
    int source_width = 0;
    int source_height = 0;
    SourcePlace place{};
};

// How the capture thread receives focus requests and returns their images.
struct FocusPort {
    std::function<std::optional<FocusRequest>()> next;
    std::function<void(const FocusRequest&, const FocusReply&)> answer;
};

// What a session shares besides its events. Each part is optional and checked on every frame.
struct VisualSharing {
    VisualPermission frames;   // Reduced live frames.
    VisualPermission details;  // Before-and-after crops for the AI observer.
    FocusPort focus;           // Full-resolution looks for MCP clients.
    VisualPermission memory;   // Keyframes for the visual memory.
};

void observe_monitor(const Monitor& monitor, bool read_text, Milliseconds duration,
                     const std::function<bool()>& should_stop, const SessionSink& sink, const VisualSharing& sharing = {});
void observe_scoped(const ScopedTarget& target, bool read_text, const std::function<bool()>& should_stop,
                    const SessionSink& sink, const VisualSharing& sharing = {});
void observe_camera(const CameraDevice& device, bool read_text, const std::function<bool()>& should_stop,
                    const SessionSink& sink, const VisualSharing& sharing = {});
void observe_video(const std::filesystem::path& path, bool read_text,
                   const std::function<bool()>& should_stop, const SessionSink& sink,
                   VideoPlayback speed = VideoPlayback::real_time, const VisualSharing& sharing = {});

}  // namespace neurovision
