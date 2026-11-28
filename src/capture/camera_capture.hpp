#pragma once

#include "capture/video_file.hpp"

#include <chrono>

namespace neurovision {

struct CameraDevice {
    std::wstring name;
    std::wstring link;
};

std::vector<CameraDevice> camera_devices();

class AsyncVideo {
public:
    AsyncVideo(const Gpu& gpu, const CameraDevice& camera);
    AsyncVideo(const Gpu& gpu, IMFMediaSource* source);
    ~AsyncVideo();

    std::optional<VideoFrame> next(std::chrono::milliseconds timeout);
    bool ended() const { return ended_; }

private:
    struct Callback;
    struct Source {
        ComPtr<IMFMediaSource> media;
        ~Source();
    };
    void configure();

    MediaRuntime runtime_;
    Source source_;
    VideoFrames frames_;
    ComPtr<Callback> callback_;
    ComPtr<IMFSourceReader> reader_;
    bool waiting_ = false;
    bool ended_ = false;
};

}  // namespace neurovision
