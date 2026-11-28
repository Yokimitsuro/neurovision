#pragma once

#include "vision/perception.hpp"

#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <stdexcept>

namespace neurovision {

using Microsoft::WRL::ComPtr;

class GraphicsError : public std::runtime_error {
public:
    GraphicsError(const char* operation, HRESULT code);
    HRESULT code() const { return code_; }

private:
    HRESULT code_;
};

void check(HRESULT result, const char* operation);

struct Monitor {
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput1> output;
    DXGI_OUTPUT_DESC description;
};

std::vector<Monitor> monitors();

struct Gpu {
    // `video` adds the decoder support that Media Foundation needs to decode straight into GPU textures.
    explicit Gpu(IDXGIAdapter1* adapter = nullptr, bool video = false);

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
};

class TextureSlice {
public:
    explicit TextureSlice(const Gpu& gpu) : gpu_(gpu) {}
    ComPtr<ID3D11Texture2D> copy(ID3D11Texture2D* source, const RECT& region);

private:
    const Gpu& gpu_;
    ComPtr<ID3D11Texture2D> output_;
    UINT width_ = 0;
    UINT height_ = 0;
};

class Desktop {
public:
    Desktop(const Gpu& gpu, const Monitor& monitor);
    ~Desktop();
    Desktop(const Desktop&) = delete;
    Desktop& operator=(const Desktop&) = delete;

    struct Frame {
        ComPtr<ID3D11Texture2D> texture;
        LARGE_INTEGER presentation;
        UINT accumulated;
    };

    Frame next(UINT timeout_ms);
    DXGI_MODE_ROTATION rotation() const { return rotation_; }

private:
    ComPtr<IDXGIOutputDuplication> duplication_;
    DXGI_MODE_ROTATION rotation_;
    bool acquired_ = false;
};

class TextureDelta {
public:
    explicit TextureDelta(const Gpu& gpu);

    // The first texture in each distinct size establishes a baseline.
    std::span<const std::uint32_t> scan(ID3D11Texture2D* texture);
    int width() const { return width_; }
    int height() const { return height_; }
    ID3D11Texture2D* latest_texture() const { return textures_[current_].Get(); }
    ID3D11Texture2D* previous_texture() const { return textures_[1 - current_].Get(); }
    ID3D11ShaderResourceView* latest_view() const { return views_[current_].Get(); }

private:
    void resize(const D3D11_TEXTURE2D_DESC& source);

    const Gpu& gpu_;
    ComPtr<ID3D11ComputeShader> shader_;
    ComPtr<ID3D11Texture2D> textures_[2];
    ComPtr<ID3D11ShaderResourceView> views_[2];
    ComPtr<ID3D11Buffer> counts_, staging_;
    ComPtr<ID3D11UnorderedAccessView> counts_view_;
    std::vector<std::uint32_t> changed_pixels_;
    int width_ = 0;
    int height_ = 0;
    int current_ = 0;
};

}  // namespace neurovision
