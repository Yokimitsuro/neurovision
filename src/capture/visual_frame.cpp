#include "capture/visual_frame.hpp"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace neurovision {
namespace {

constexpr char resize_shader[] = R"hlsl(
Texture2D<float4> source : register(t0);
SamplerState linearClamp : register(s0);
RWTexture2D<float4> outputFrame : register(u0);

cbuffer Area : register(b0) {
    float2 origin;  // Top-left corner of the sampled area, in source pixels.
    float2 extent;  // Its width and height, in source pixels.
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    uint2 size;
    outputFrame.GetDimensions(size.x, size.y);
    if (any(id.xy >= size)) {
        return;
    }
    float2 sourceSize;
    source.GetDimensions(sourceSize.x, sourceSize.y);
    // Each bilinear tap averages two source pixels per axis, so taps two pixels apart cover the whole area
    // that this output pixel represents. A few taps near its center would alias thin text and lines.
    const uint2 taps = clamp((uint2(extent) + size * 2 - 1) / (size * 2), 1, 16);
    float3 rgb = 0;
    for (uint y = 0; y < taps.y; ++y) {
        for (uint x = 0; x < taps.x; ++x) {
            const float2 position = origin + (id.xy + (float2(x, y) + 0.5) / taps) / size * extent;
            rgb += source.SampleLevel(linearClamp, position / sourceSize, 0).rgb;
        }
    }
    outputFrame[id.xy] = float4(rgb / (taps.x * taps.y), 1.0);
}
)hlsl";

constexpr int detail_margin = 64;

std::optional<Rect> small_change(const TextureDelta& source, std::span<const std::uint32_t> changes) {
    const int columns = (source.width() + tile_size - 1) / tile_size;
    Rect bounds{source.width(), source.height(), 0, 0};
    std::uint32_t pixels = 0;
    for (std::size_t tile = 0; tile < changes.size(); ++tile) {
        if (changes[tile] < 8) continue;
        const int x = static_cast<int>(tile % columns) * tile_size;
        const int y = static_cast<int>(tile / columns) * tile_size;
        bounds.left = std::min(bounds.left, x);
        bounds.top = std::min(bounds.top, y);
        bounds.right = std::max(bounds.right, std::min(x + tile_size, source.width()));
        bounds.bottom = std::max(bounds.bottom, std::min(y + tile_size, source.height()));
        pixels += changes[tile];
    }
    if (pixels < 48) return std::nullopt;
    return bounds;
}

}  // namespace

std::optional<VisualDetail> DetailSampler::observe(const TextureDelta& source, std::span<const std::uint32_t> changes,
                                                  Milliseconds previous_time, Milliseconds time, DXGI_MODE_ROTATION rotation) {
    if (changes.empty()) {
        clear();
        return std::nullopt;
    }
    const auto bounds = small_change(source, changes);
    if (!bounds) return std::nullopt;
    // The previous GPU texture still contains the short-lived state, even after it has disappeared.
    auto brief = pending_ && time - changed_ >= 150 ? finish(source.previous_texture(), previous_time, true) : std::nullopt;
    const int width = bounds->right - bounds->left;
    const int height = bounds->bottom - bounds->top;
    // The crop adds a margin of context around the change and must still fit a shared visual frame.
    if (width > visual_frame_max_width - detail_margin || height > visual_frame_max_height - detail_margin) {
        clear();
        return brief;
    }
    if (pending_) {
        const auto& area = pending_->region;
        if (area.left <= bounds->left && area.top <= bounds->top &&
            area.right >= bounds->right && area.bottom >= bounds->bottom) {
            changed_ = time;
            if (time - started_ >= 1400) {
                clear();
                next_candidate_ = time + 1000;
            }
            return brief;
        }
        clear();
    }
    const int text_context_width = std::clamp(source.width() / 10, 256, visual_frame_max_width);
    const int crop_width = std::min(source.width(), std::max(text_context_width, width + detail_margin));
    const int crop_height = std::min(source.height(), std::max(112, height + detail_margin));
    if (time < next_candidate_ || crop_width * 2 >= source.width() || crop_height * 2 >= source.height()) return brief;
    const int left = std::clamp((bounds->left + bounds->right - crop_width) / 2, 0, source.width() - crop_width);
    const int top = std::clamp((bounds->top + bounds->bottom - crop_height) / 2, 0, source.height() - crop_height);
    const Rect area{left, top, left + crop_width, top + crop_height};
    pending_ = VisualDetail{area, crop(source.previous_texture(), area, previous_time, rotation), {}};
    started_ = changed_ = time;
    return brief;
}

std::optional<VisualDetail> DetailSampler::settle(const TextureDelta& source, Milliseconds time) {
    if (!pending_ || time - changed_ < 420) return std::nullopt;
    return finish(source.latest_texture(), time, false);
}

std::optional<VisualDetail> DetailSampler::finish(ID3D11Texture2D* texture, Milliseconds time, bool brief) {
    auto detail = std::move(*pending_);
    clear();
    detail.after = crop(texture, detail.region, time, detail.before.rotation);
    detail.brief = brief;
    std::size_t changed = 0;
    const auto& before = detail.before.rgb;
    const auto& after = detail.after.rgb;
    for (std::size_t i = 0; i < before.size(); i += 3) {
        const int delta = std::max({std::abs(before[i] - after[i]), std::abs(before[i + 1] - after[i + 1]),
                                    std::abs(before[i + 2] - after[i + 2])});
        changed += delta >= 18;
    }
    if (changed < 48) return std::nullopt;
    return detail;
}

VisualFrame DetailSampler::crop(ID3D11Texture2D* texture, const Rect& region, Milliseconds time,
                               DXGI_MODE_ROTATION rotation) {
    const int width = region.right - region.left;
    const int height = region.bottom - region.top;
    D3D11_TEXTURE2D_DESC desc{};
    if (staging_) staging_->GetDesc(&desc);
    if (desc.Width != static_cast<UINT>(width) || desc.Height != static_cast<UINT>(height)) {
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(gpu_.device->CreateTexture2D(&desc, nullptr, staging_.ReleaseAndGetAddressOf()), "Create detail readback texture");
    }
    VisualFrame image{time, width, height, rotation, std::vector<std::uint8_t>(width * height * 3)};
    const D3D11_BOX box{static_cast<UINT>(region.left), static_cast<UINT>(region.top), 0,
                       static_cast<UINT>(region.right), static_cast<UINT>(region.bottom), 1};
    auto& context = gpu_.context;
    context->CopySubresourceRegion(staging_.Get(), 0, 0, 0, 0, texture, 0, &box);
    D3D11_MAPPED_SUBRESOURCE map{};
    check(context->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &map), "Read visual detail");
    auto* rgb = image.rgb.data();
    for (int y = 0; y < height; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(map.pData) + y * map.RowPitch;
        for (int x = 0; x < width; ++x) {
            *rgb++ = row[x * 4 + 2];
            *rgb++ = row[x * 4 + 1];
            *rgb++ = row[x * 4];
        }
    }
    context->Unmap(staging_.Get(), 0);
    return image;
}

void AreaSampler::initialize() {
    ComPtr<ID3DBlob> bytecode, errors;
    const auto compiled = D3DCompile(resize_shader, sizeof(resize_shader) - 1, "visual_sample.hlsl", nullptr,
                                     nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &bytecode, &errors);
    if (FAILED(compiled) && errors) {
        throw std::runtime_error(static_cast<const char*>(errors->GetBufferPointer()));
    }
    check(compiled, "Compile visual sampling shader");
    check(gpu_.device->CreateComputeShader(bytecode->GetBufferPointer(), bytecode->GetBufferSize(), nullptr, &shader_),
          "Create visual sampling shader");
    D3D11_SAMPLER_DESC description{};
    description.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    description.AddressU = description.AddressV = description.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    description.MaxAnisotropy = 1;
    description.ComparisonFunc = D3D11_COMPARISON_NEVER;
    description.MaxLOD = D3D11_FLOAT32_MAX;
    check(gpu_.device->CreateSamplerState(&description, &sampler_), "Create visual sampling filter");
    const D3D11_BUFFER_DESC area{4 * sizeof(float), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    check(gpu_.device->CreateBuffer(&area, nullptr, &area_), "Create visual sampling area");
}

void AreaSampler::resize(int width, int height) {
    if (width == width_ && height == height_) {
        return;
    }
    width_ = width;
    height_ = height;
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
    description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    check(gpu_.device->CreateTexture2D(&description, nullptr, output_.ReleaseAndGetAddressOf()), "Create reduced visual texture");
    check(gpu_.device->CreateUnorderedAccessView(output_.Get(), nullptr, output_view_.ReleaseAndGetAddressOf()),
          "Create reduced visual output");
    description.Usage = D3D11_USAGE_STAGING;
    description.BindFlags = 0;
    description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(gpu_.device->CreateTexture2D(&description, nullptr, staging_.ReleaseAndGetAddressOf()), "Create visual readback texture");
}

VisualFrame VisualSampler::sample(const TextureDelta& source, Milliseconds time, DXGI_MODE_ROTATION rotation) {
    return sample(source.latest_view(), source.width(), source.height(), time, rotation);
}

VisualFrame VisualSampler::sample(ID3D11ShaderResourceView* source, int width, int height, Milliseconds time,
                                  DXGI_MODE_ROTATION rotation) {
    const double scale = std::min({1.0, static_cast<double>(visual_frame_max_width) / width,
                                   static_cast<double>(visual_frame_max_height) / height});
    const auto reduced_width = std::max(1, static_cast<int>(width * scale + .5));
    const auto reduced_height = std::max(1, static_cast<int>(height * scale + .5));
    return area_.sample(source, Rect{0, 0, width, height}, reduced_width, reduced_height, time, rotation);
}

VisualFrame AreaSampler::sample(ID3D11ShaderResourceView* source, const Rect& area, int width, int height,
                                Milliseconds time, DXGI_MODE_ROTATION rotation) {
    if (!shader_) {
        initialize();
    }
    resize(width, height);
    auto& context = gpu_.context;
    const float bounds[]{static_cast<float>(area.left), static_cast<float>(area.top),
                         static_cast<float>(area.right - area.left), static_cast<float>(area.bottom - area.top)};
    context->UpdateSubresource(area_.Get(), 0, nullptr, bounds, 0, 0);
    auto* view = source;
    auto* output = output_view_.Get();
    auto* sampler = sampler_.Get();
    auto* constants = area_.Get();
    context->CSSetShader(shader_.Get(), nullptr, 0);
    context->CSSetShaderResources(0, 1, &view);
    context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    context->CSSetSamplers(0, 1, &sampler);
    context->CSSetConstantBuffers(0, 1, &constants);
    context->Dispatch((width_ + 7) / 8, (height_ + 7) / 8, 1);
    view = nullptr;
    output = nullptr;
    context->CSSetShaderResources(0, 1, &view);
    context->CSSetUnorderedAccessViews(0, 1, &output, nullptr);
    context->CopyResource(staging_.Get(), output_.Get());

    VisualFrame frame{time, width_, height_, rotation, std::vector<std::uint8_t>(width_ * height_ * 3)};
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(context->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read reduced visual stream");
    auto* pixel = frame.rgb.data();
    const auto* data = static_cast<const std::uint8_t*>(mapped.pData);
    for (int y = 0; y < height_; ++y) {
        const auto* row = data + y * mapped.RowPitch;
        for (int x = 0; x < width_; ++x) {
            *pixel++ = row[x * 4];
            *pixel++ = row[x * 4 + 1];
            *pixel++ = row[x * 4 + 2];
        }
    }
    context->Unmap(staging_.Get(), 0);
    return frame;
}

std::optional<FocusArea> focus_area(const Rect& requested, int max_edge, int source_width, int source_height) {
    const bool whole = requested.right <= requested.left || requested.bottom <= requested.top;
    const Rect region = whole ? Rect{0, 0, source_width, source_height} :
        Rect{std::max(0, requested.left), std::max(0, requested.top),
             std::min(source_width, requested.right), std::min(source_height, requested.bottom)};
    const int width = region.right - region.left;
    const int height = region.bottom - region.top;
    if (width <= 0 || height <= 0) return std::nullopt;
    const double edge = std::clamp(max_edge, 1, focus_max_edge);
    const double scale = std::min({1.0, edge / std::max(width, height),
                                   std::sqrt(static_cast<double>(focus_max_pixels) / (static_cast<double>(width) * height))});
    // Rounding down keeps the image within both limits; the tiny allowance absorbs floating-point error.
    const auto fit = [scale](int length) { return std::max(1, static_cast<int>(length * scale + 1e-9)); };
    return FocusArea{region, fit(width), fit(height)};
}

CameraImage camera_image(const VisualFrame& frame) {
    CameraImage image;
    for (int y = 0; y < CameraImage::height; ++y) {
        for (int x = 0; x < CameraImage::width; ++x) {
            const int source_y = (y * 2 + 1) * frame.height / (CameraImage::height * 2);
            const int source_x = (x * 2 + 1) * frame.width / (CameraImage::width * 2);
            const auto* rgb = frame.rgb.data() + (source_y * frame.width + source_x) * 3;
            image.luma[y * CameraImage::width + x] = static_cast<std::uint8_t>((77u * rgb[0] + 150u * rgb[1] + 29u * rgb[2]) / 256);
        }
    }
    return image;
}

}  // namespace neurovision
