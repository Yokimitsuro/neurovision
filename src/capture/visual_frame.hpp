#pragma once

#include "vision/camera_motion.hpp"
#include "capture/windows_gpu.hpp"

namespace neurovision {

// Largest reduced frame and detail crop. Readers of the shared visual feed check the same limits.
inline constexpr int visual_frame_max_width = 384;
inline constexpr int visual_frame_max_height = 216;

// Largest full-resolution look an MCP client can ask for: the longest edge and the total pixel count.
inline constexpr int focus_max_edge = 1920;
inline constexpr int focus_max_pixels = 1920 * 1080;

// Longest edge of the pictures kept in the visual memory.
inline constexpr int keyframe_max_edge = 1280;

struct VisualFrame {
    Milliseconds time = 0;
    int width = 0;
    int height = 0;
    DXGI_MODE_ROTATION rotation = DXGI_MODE_ROTATION_IDENTITY;
    std::vector<std::uint8_t> rgb;
};

struct VisualDetail {
    Rect region;
    VisualFrame before;
    VisualFrame after;
    bool brief = false;
};

class DetailSampler {
public:
    explicit DetailSampler(const Gpu& gpu) : gpu_(gpu) {}
    std::optional<VisualDetail> observe(const TextureDelta& source, std::span<const std::uint32_t> changes,
                                      Milliseconds previous_time, Milliseconds time, DXGI_MODE_ROTATION rotation);
    std::optional<VisualDetail> settle(const TextureDelta& source, Milliseconds time);
    void clear() { pending_.reset(); }

private:
    VisualFrame crop(ID3D11Texture2D* texture, const Rect& region, Milliseconds time, DXGI_MODE_ROTATION rotation);
    std::optional<VisualDetail> finish(ID3D11Texture2D* texture, Milliseconds time, bool brief);

    const Gpu& gpu_;
    ComPtr<ID3D11Texture2D> staging_;
    std::optional<VisualDetail> pending_;
    Milliseconds started_ = 0;
    Milliseconds changed_ = 0;
    Milliseconds next_candidate_ = 0;
};

// Renders an area of a GPU texture into an RGB image of the given size. Each output pixel averages every
// source pixel it covers; at the area's own size the copy is exact.
class AreaSampler {
public:
    explicit AreaSampler(const Gpu& gpu) : gpu_(gpu) {}
    VisualFrame sample(ID3D11ShaderResourceView* source, const Rect& area, int width, int height, Milliseconds time,
                       DXGI_MODE_ROTATION rotation);

private:
    void initialize();
    void resize(int width, int height);

    const Gpu& gpu_;
    ComPtr<ID3D11ComputeShader> shader_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11Buffer> area_;
    ComPtr<ID3D11Texture2D> output_, staging_;
    ComPtr<ID3D11UnorderedAccessView> output_view_;
    int width_ = 0;
    int height_ = 0;
};

// Reduces the whole source to fit a shared visual frame.
class VisualSampler {
public:
    explicit VisualSampler(const Gpu& gpu) : area_(gpu) {}
    VisualFrame sample(const TextureDelta& source, Milliseconds time, DXGI_MODE_ROTATION rotation);
    VisualFrame sample(ID3D11ShaderResourceView* source, int width, int height, Milliseconds time,
                       DXGI_MODE_ROTATION rotation);

private:
    AreaSampler area_;
};

// The part of the source a focus request covers and the image size that answers it.
struct FocusArea {
    Rect region;
    int width = 0;
    int height = 0;
};

// Clamps `requested` to the source (an empty rectangle means the whole source) and fits it within
// `max_edge` and focus_max_pixels without enlarging it. Returns nothing when no part is inside the source.
std::optional<FocusArea> focus_area(const Rect& requested, int max_edge, int source_width, int source_height);

CameraImage camera_image(const VisualFrame& frame);

}  // namespace neurovision
