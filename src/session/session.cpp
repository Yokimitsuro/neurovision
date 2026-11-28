#include "session/session.hpp"
#include "capture/camera_capture.hpp"
#include "capture/video_file.hpp"
#include "vision/keyframes.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>

namespace neurovision {
namespace {

class Clock {
public:
    Clock() {
        QueryPerformanceFrequency(&frequency_);
        QueryPerformanceCounter(&start_);
    }

    Milliseconds elapsed() const {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return at(now);
    }

    Milliseconds at(LARGE_INTEGER tick) const {
        const auto ticks = std::max(0LL, tick.QuadPart - start_.QuadPart);
        return ticks / frequency_.QuadPart * 1000 + ticks % frequency_.QuadPart * 1000 / frequency_.QuadPart;
    }

private:
    LARGE_INTEGER frequency_, start_;
};

class Attention {
public:
    bool request(const Event& event, const TextureDelta& detector, RegionReadback& readback) {
        const auto id = event.activity.id;
        if (event.phase == Phase::ended || event.phase == Phase::interrupted) {
            last_sample_.erase(id);
            return false;
        }

        const auto time = event.timestamp;
        while (!recent_.empty() && time - recent_.front() >= 1000) {
            recent_.pop_front();
        }
        const auto last = last_sample_.find(id);
        if (recent_.size() >= 8 || (last != last_sample_.end() && time - last->second < 300)) {
            return false;
        }
        constexpr int padding = 32;
        const auto& rect = event.activity.latest;
        const Rect area{std::max(0, rect.left - padding), std::max(0, rect.top - padding),
                        std::min(detector.width(), rect.right + padding), std::min(detector.height(), rect.bottom + padding)};
        if (!readback.capture(detector.latest_texture(), {id, time, area})) {
            return false;
        }
        last_sample_[id] = time;
        recent_.push_back(time);
        return true;
    }

private:
    std::unordered_map<std::uint64_t, Milliseconds> last_sample_;
    std::deque<Milliseconds> recent_;
};

void send_events(const std::vector<Event>& events, const SessionSink& sink) {
    for (const auto& event : events) {
        sink(event);
    }
}

void send_scenes(const std::vector<SceneMark>& marks, const SessionSink& sink) {
    for (const auto& mark : marks) {
        sink(mark);
    }
}

void analyze_image(CameraDetector& camera, SceneDetector& scene, Milliseconds time, const CameraImage& image,
                   const SessionSink& sink) {
    const auto movement = camera.observe(time, image);
    if (movement) {
        sink(*movement);
    }
    send_scenes(scene.observe(time, image, movement && !movement->return_time), sink);
}

// Answers the newest focus request from the latest source image, at full resolution when it fits.
void serve_focus(const FocusPort& port, const TextureDelta& source, AreaSampler& sampler, Milliseconds time,
                 DXGI_MODE_ROTATION rotation, const SourcePlace& place) {
    if (!port.next || !port.answer || !source.latest_view()) {
        return;  // Before the first image a request stays pending.
    }
    const auto request = port.next();
    if (!request) {
        return;
    }
    FocusReply reply{Rect{0, 0, source.width(), source.height()}, VisualFrame{time, 0, 0, rotation, {}},
                     source.width(), source.height(), place};
    if (const auto area = focus_area(request->region, request->max_edge, source.width(), source.height())) {
        reply.region = area->region;
        reply.image = sampler.sample(source.latest_view(), area->region, area->width, area->height, time, rotation);
    }
    port.answer(*request, reply);
}

std::unique_ptr<RegionReader> make_reader(bool read_text, const SessionSink& sink) {
    if (!read_text) {
        return {};
    }
    return std::make_unique<RegionReader>([&sink](Reading reading) { sink(std::move(reading)); },
        [&sink](bool available, std::wstring message) { sink(ReaderStatus{available, std::move(message)}); });
}

class VisualPipeline {
public:
    VisualPipeline(const Gpu& gpu, Perception& perception, RegionReader* reader, const SessionSink& sink,
                   SourcePlace place = {})
        : detector_(gpu), readback_(gpu), detail_(gpu), perception_(perception), reader_(reader), sink_(sink),
          place_(place) {}

    void frame(ID3D11Texture2D* texture, Milliseconds time, DXGI_MODE_ROTATION rotation,
               SourceKind kind, Milliseconds duration, bool detail_enabled) {
        const auto changes = detector_.scan(texture);
        if (detail_enabled) {
            if (auto detail = detail_.observe(detector_, changes, previous_time_, time, rotation)) {
                sink_(std::move(*detail));
            }
        }
        previous_time_ = time;
        if (changes.empty()) {
            send_events(perception_.interrupt(time), sink_);
            attention_ = Attention{};
            sink_(SourceInfo{time, detector_.width(), detector_.height(), rotation, kind, duration, place_});
            return;
        }
        for (const auto& event : perception_.observe(time, detector_.width(), detector_.height(), changes)) {
            sink_(event);
            if (reader_ && reader_->ready()) {
                attention_.request(event, detector_, readback_);
            }
        }
    }

    void collect(bool wait = false) {
        if (reader_) {
            for (auto& pixels : readback_.collect(wait)) {
                reader_->enqueue(std::move(pixels));
            }
        }
    }

    const TextureDelta& texture() const { return detector_; }
    const SourcePlace& place() const { return place_; }

    void collect_detail(Milliseconds time, bool enabled) {
        if (!enabled) {
            detail_.clear();
        } else if (auto detail = detail_.settle(detector_, time)) {
            sink_(std::move(*detail));
        }
    }

private:
    TextureDelta detector_;
    RegionReadback readback_;
    DetailSampler detail_;
    Milliseconds previous_time_ = 0;
    Attention attention_;
    Perception& perception_;
    RegionReader* reader_;
    const SessionSink& sink_;
    SourcePlace place_;
};

// Adds a picture of the whole source to the visual memory when the picker finds the image changed enough.
void remember(KeyframePicker& picker, const VisualPermission& memory, const CameraImage& image,
              const TextureDelta& source, AreaSampler& sampler, Milliseconds time, DXGI_MODE_ROTATION rotation,
              const SessionSink& sink) {
    if (!memory || !memory() || !source.latest_view() || !picker.due(time, image)) {
        return;
    }
    if (const auto area = focus_area(Rect{}, keyframe_max_edge, source.width(), source.height())) {
        sink(Keyframe{sampler.sample(source.latest_view(), area->region, area->width, area->height, time, rotation)});
    }
}

class LiveFrames {
public:
    LiveFrames(const Gpu& gpu, Perception& perception, RegionReader* reader, CameraDetector& camera,
               SceneDetector& scene, const SessionSink& sink, SourcePlace place = {})
        : visual_(gpu, perception, reader, sink, place), sampler_(gpu), focus_(gpu), camera_(camera), scene_(scene),
          sink_(sink) {}

    void frame(ID3D11Texture2D* texture, Milliseconds time, DXGI_MODE_ROTATION rotation, SourceKind kind, bool detail_enabled) {
        visual_.frame(texture, time, rotation, kind, 0, detail_enabled);
        dirty_ = true;
    }

    void tick(Milliseconds time, DXGI_MODE_ROTATION rotation, const VisualSharing& sharing, bool detail_enabled) {
        serve_focus(sharing.focus, visual_.texture(), focus_, time, rotation, visual_.place());
        const auto& share_frames = sharing.frames;
        if (time >= next_sample_ && (dirty_ || last_sample_)) {
            if (dirty_) {
                auto frame = sampler_.sample(visual_.texture(), time, rotation);
                if (last_sample_ && (last_sample_->width != frame.width || last_sample_->height != frame.height)) {
                    send_scenes(scene_.finish(last_sample_->time), sink_);
                    camera_.reset();
                }
                last_sample_ = std::move(frame);
                last_image_ = camera_image(*last_sample_);
                dirty_ = false;
                remember(keyframes_, sharing.memory, last_image_, visual_.texture(), focus_, time, rotation, sink_);
            }
            last_sample_->time = time;
            analyze_image(camera_, scene_, time, last_image_, sink_);
            if (share_frames && share_frames()) {
                sink_(*last_sample_);
            }
            next_sample_ = time + 67;
        }
        visual_.collect_detail(time, detail_enabled);
    }

    void collect(bool wait = false) { visual_.collect(wait); }

private:
    VisualPipeline visual_;
    VisualSampler sampler_;
    AreaSampler focus_;
    CameraDetector& camera_;
    SceneDetector& scene_;
    const SessionSink& sink_;
    std::optional<VisualFrame> last_sample_;
    CameraImage last_image_;
    KeyframePicker keyframes_;
    Milliseconds next_sample_ = 0;
    bool dirty_ = false;
};

}  // namespace

void observe_monitor(const Monitor& monitor, bool read_text, Milliseconds duration,
                     const std::function<bool()>& should_stop, const SessionSink& sink, const VisualSharing& sharing) {
    const auto& share_details = sharing.details;
    const Clock clock;
    const auto running = [&] { return !should_stop() && clock.elapsed() < duration; };
    Perception perception;
    auto reader = make_reader(read_text, sink);
    CameraDetector camera;
    SceneDetector scene;
    std::uint64_t seen = 0;
    std::uint64_t skipped = 0;
    Milliseconds latest_time = 0;
    Milliseconds next_stats = 0;
    bool had_access = false;
    bool connected = false;
    while (running()) {
        try {
            const Gpu gpu(monitor.adapter.Get());
            LiveFrames visual(gpu, perception, reader.get(), camera, scene, sink,
                              SourcePlace{monitor.description.DesktopCoordinates});
            Desktop desktop(gpu, monitor);
            had_access = connected = true;
            while (running()) {
                const bool detail_enabled = share_details && share_details();
                visual.collect();
                const auto frame = desktop.next(25);
                if (!frame.texture) {
                    latest_time = clock.elapsed();
                    send_events(perception.expire(latest_time), sink);
                } else {
                    ++seen;
                    if (frame.accumulated > 1) {
                        skipped += frame.accumulated - 1;
                    }
                    latest_time = std::max(latest_time, clock.at(frame.presentation));
                    visual.frame(frame.texture.Get(), latest_time, desktop.rotation(), SourceKind::monitor, detail_enabled);
                }
                visual.tick(latest_time, desktop.rotation(), sharing, detail_enabled);
                const auto now = clock.elapsed();
                if (now >= next_stats) {
                    sink(SessionStats{now, seen, skipped, perception.history().size(), false});
                    next_stats = now + 500;
                }
            }
            visual.collect(true);
        } catch (const GraphicsError& error) {
            const auto code = error.code();
            const bool lost = code == DXGI_ERROR_ACCESS_LOST || code == DXGI_ERROR_DEVICE_REMOVED ||
                              code == DXGI_ERROR_DEVICE_RESET;
            // The lock screen, UAC prompts and session switches deny duplication until the desktop returns.
            const bool denied = had_access && (code == E_ACCESSDENIED || code == DXGI_ERROR_SESSION_DISCONNECTED ||
                                               code == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE);
            if (!lost && !denied) {
                throw;
            }
            if (std::exchange(connected, false)) {
                latest_time = clock.elapsed();
                send_events(perception.interrupt(latest_time), sink);
                send_scenes(scene.finish(latest_time), sink);
                camera.reset();
                sink(Disconnected{latest_time});
            }
            Sleep(denied ? 250 : 100);
        }
    }
    send_events(perception.interrupt(clock.elapsed()), sink);
    send_scenes(scene.finish(latest_time), sink);
    reader.reset();
    sink(SessionStats{clock.elapsed(), seen, skipped, perception.history().size(), true});
}

void observe_scoped(const ScopedTarget& target, bool read_text, const std::function<bool()>& should_stop,
                    const SessionSink& sink, const VisualSharing& sharing) {
    const auto& share_details = sharing.details;
    ScopedCapture::initialize_thread();
    struct Apartment { ~Apartment() { ScopedCapture::uninitialize_thread(); } } apartment;
    const Clock clock;
    const Gpu gpu;
    Perception perception;
    auto reader = make_reader(read_text, sink);
    CameraDetector camera;
    SceneDetector scene;
    const auto* window = std::get_if<WindowTarget>(&target);
    const auto kind = window ? SourceKind::window : SourceKind::region;
    const auto place = window ? SourcePlace{{}, window->window} : SourcePlace{std::get<RegionTarget>(target).selection};
    constexpr auto rotation = DXGI_MODE_ROTATION_IDENTITY;
    std::optional<ScopedCapture> capture;
    std::optional<LiveFrames> visual;
    std::uint64_t seen = 0;
    Milliseconds opened_at = 0, next_stats = 0;
    bool paused = false, got_frame = false;
    while (!should_stop()) {
        const auto now = clock.elapsed();
        if (!scope_visible(target)) {
            if (!paused) {
                capture.reset();
                visual.reset();
                send_events(perception.interrupt(now), sink);
                send_scenes(scene.finish(now), sink);
                camera.reset();
                sink(Disconnected{now, true});
                paused = true;
            }
            Sleep(25);
            continue;
        }
        if (!capture) {
            capture.emplace(gpu, target);
            visual.emplace(gpu, perception, reader.get(), camera, scene, sink, place);
            opened_at = now;
            got_frame = paused = false;
        }
        visual->collect();
        const bool detail_enabled = share_details && share_details();
        if (const auto frame = capture->next()) {
            ++seen;
            got_frame = true;
            visual->frame(frame.Get(), now, rotation, kind, detail_enabled);
        } else {
            if (!got_frame && now - opened_at > 8000) {
                throw GraphicsError("The selected source did not provide images", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            }
            send_events(perception.expire(now), sink);
        }
        visual->tick(now, rotation, sharing, detail_enabled);
        if (now >= next_stats) {
            sink(SessionStats{now, seen, 0, perception.history().size(), false});
            next_stats = now + 500;
        }
        Sleep(12);
    }
    if (visual) visual->collect(true);
    const auto now = clock.elapsed();
    send_events(perception.interrupt(now), sink);
    send_scenes(scene.finish(now), sink);
    reader.reset();
    sink(SessionStats{now, seen, 0, perception.history().size(), true});
}

void observe_camera(const CameraDevice& device, bool read_text, const std::function<bool()>& should_stop,
                    const SessionSink& sink, const VisualSharing& sharing) {
    const auto& share_details = sharing.details;
    const Gpu gpu;
    AsyncVideo capture(gpu, device);
    const Clock clock;
    Perception perception;
    auto reader = make_reader(read_text, sink);
    CameraDetector camera;
    SceneDetector scene;
    LiveFrames visual(gpu, perception, reader.get(), camera, scene, sink);
    constexpr auto rotation = DXGI_MODE_ROTATION_IDENTITY;
    std::uint64_t seen = 0;
    Milliseconds last_frame = 0, next_stats = 0;
    while (!should_stop()) {
        visual.collect();
        const auto frame = capture.next(std::chrono::milliseconds(25));
        if (should_stop()) break;
        const auto now = clock.elapsed();
        const bool detail_enabled = share_details && share_details();
        if (frame) {
            ++seen;
            last_frame = now;
            visual.frame(frame->texture.Get(), now, rotation, SourceKind::camera, detail_enabled);
        } else {
            if (capture.ended() || now - last_frame > 8000) {
                throw GraphicsError("Camera stopped providing images", HRESULT_FROM_WIN32(ERROR_TIMEOUT));
            }
            send_events(perception.expire(now), sink);
        }
        visual.tick(now, rotation, sharing, detail_enabled);
        if (now >= next_stats) {
            sink(SessionStats{now, seen, 0, perception.history().size(), false});
            next_stats = now + 500;
        }
    }
    visual.collect(true);
    const auto now = clock.elapsed();
    send_events(perception.interrupt(now), sink);
    send_scenes(scene.finish(now), sink);
    reader.reset();
    sink(SessionStats{now, seen, 0, perception.history().size(), true});
}

void observe_video(const std::filesystem::path& path, bool read_text,
                   const std::function<bool()>& should_stop, const SessionSink& sink, VideoPlayback speed,
                   const VisualSharing& sharing) {
    const auto& share_frames = sharing.frames;
    const auto& share_details = sharing.details;
    Perception perception;
    auto reader = make_reader(read_text, sink);
    std::optional<Gpu> device;
    try {
        device.emplace(nullptr, true);
    } catch (const GraphicsError&) {
        device.emplace();  // Without decoder support the file is decoded on the CPU.
    }
    const Gpu& gpu = *device;
    VisualPipeline visual(gpu, perception, reader.get(), sink);
    VisualSampler sampler(gpu);
    AreaSampler focus(gpu);
    VideoFile video(gpu, path);
    CameraDetector camera;
    SceneDetector scene;
    KeyframePicker keyframes;
    std::optional<Clock> playback;
    Milliseconds origin = 0;
    Milliseconds time = 0;
    Milliseconds next_stats = 0;
    Milliseconds next_sample = 0;
    std::uint64_t frames = 0;
    while (!should_stop()) {
        visual.collect();
        const auto frame = video.next();
        if (!frame) {
            break;
        }
        if (!playback) {
            playback.emplace();
            origin = frame->time;
        }
        const auto due = std::max<Milliseconds>(0, frame->time - origin);
        while (speed == VideoPlayback::real_time && !should_stop() && playback->elapsed() < due) {
            visual.collect();
            const auto remaining = std::clamp<Milliseconds>(due - playback->elapsed(), 1, 12);
            Sleep(static_cast<DWORD>(remaining));
        }
        if (should_stop()) {
            break;
        }
        if (frame->new_format) {
            camera.reset();
            send_scenes(scene.finish(time), sink);
        }
        time = std::max(time, due);
        const bool detail_enabled = share_details && share_details();
        visual.frame(frame->texture.Get(), time, DXGI_MODE_ROTATION_IDENTITY, SourceKind::video_file, video.duration(), detail_enabled);
        analyze_image(camera, scene, time, frame->image, sink);
        remember(keyframes, sharing.memory, frame->image, visual.texture(), focus, time, DXGI_MODE_ROTATION_IDENTITY, sink);
        if (time >= next_sample && share_frames && share_frames()) {
            sink(sampler.sample(visual.texture(), time, DXGI_MODE_ROTATION_IDENTITY));
            next_sample = time + 67;
        }
        serve_focus(sharing.focus, visual.texture(), focus, time, DXGI_MODE_ROTATION_IDENTITY, visual.place());
        visual.collect_detail(time, detail_enabled);
        ++frames;
        if (time >= next_stats) {
            sink(SessionStats{time, frames, 0, perception.history().size(), false});
            next_stats = time + 500;
        }
    }
    visual.collect(true);
    if (!should_stop() && frames == 0) {
        throw std::runtime_error("The selected video did not contain decoded frames");
    }
    send_scenes(scene.finish(time), sink);
    send_events(perception.interrupt(time), sink);
    reader.reset();
    sink(SessionStats{time, frames, 0, perception.history().size(), true});
}

}  // namespace neurovision
