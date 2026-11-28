#pragma once

#include "vision/camera_motion.hpp"
#include "capture/windows_gpu.hpp"

namespace neurovision {

// Largest reduced frame and detail crop. Readers of the shared visual feed check the same limits.
inline constexpr int visual_frame_max_width = 384;
inline constexpr int visual_frame_max_height = 216;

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

class VisualSampler {
public:
    explicit VisualSampler(const Gpu& gpu) : gpu_(gpu) {}
    VisualFrame sample(const TextureDelta& source, Milliseconds time, DXGI_MODE_ROTATION rotation);
    VisualFrame sample(ID3D11ShaderResourceView* source, int width, int height, Milliseconds time,
                       DXGI_MODE_ROTATION rotation);

private:
    void initialize();
    void resize(int source_width, int source_height);

    const Gpu& gpu_;
    ComPtr<ID3D11ComputeShader> shader_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11Texture2D> output_, staging_;
    ComPtr<ID3D11UnorderedAccessView> output_view_;
    int width_ = 0;
    int height_ = 0;
};

CameraImage camera_image(const VisualFrame& frame);

}  // namespace neurovision
