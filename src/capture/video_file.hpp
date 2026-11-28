#pragma once

#include "vision/camera_motion.hpp"
#include "capture/windows_gpu.hpp"

#include <mfidl.h>
#include <mfreadwrite.h>

#include <filesystem>

namespace neurovision {

struct VideoFrame {
    ComPtr<ID3D11Texture2D> texture;
    CameraImage image;
    Milliseconds time;
    bool new_format;
};

inline constexpr DWORD video_stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);

class MediaRuntime {
public:
    MediaRuntime();
    ~MediaRuntime();
    MediaRuntime(const MediaRuntime&) = delete;
    MediaRuntime& operator=(const MediaRuntime&) = delete;

private:
    bool owns_com_ = false;
};

class VideoFrames {
public:
    explicit VideoFrames(const Gpu& gpu) : gpu_(gpu) {}
    void configure(IMFSourceReader& reader);
    std::optional<VideoFrame> decode(IMFSourceReader& reader, DWORD flags, LONGLONG timestamp, IMFSample* sample);

private:
    void update_format(IMFSourceReader& reader);
    CameraImage copy_frame(IMFMediaBuffer* buffer);
    CameraImage upload(const BYTE* top, LONG stride);

    const Gpu& gpu_;
    ComPtr<ID3D11Texture2D> texture_;
    std::vector<BYTE> top_down_;
    UINT32 width_ = 0, height_ = 0;
    LONG default_stride_ = 0;
    bool new_format_ = true;
};

class VideoFile {
public:
    VideoFile(const Gpu& gpu, const std::filesystem::path& path);
    std::optional<VideoFrame> next();
    Milliseconds duration() const { return duration_; }

private:
    MediaRuntime runtime_;
    VideoFrames frames_;
    ComPtr<IMFSourceReader> reader_;
    Milliseconds duration_ = 0;
    bool ended_ = false;
};

}  // namespace neurovision
