#include "capture/windows_gpu.hpp"

#include <d3dcompiler.h>

#include <cstring>
#include <iomanip>
#include <sstream>
#include <string>

namespace neurovision {
namespace {

constexpr char change_shader[] = R"hlsl(
#define HALF_TILE (TILE_SIZE / 2)
#define THREADS (HALF_TILE * HALF_TILE)

Texture2D<float4> previous : register(t0);
Texture2D<float4> current : register(t1);
RWBuffer<uint> changedPixels : register(u0);
groupshared uint counts[THREADS];

uint difference(uint2 pos, uint2 extent) {
    if (any(pos >= extent)) {
        return 0;
    }
    float3 delta = abs(current.Load(int3(pos, 0)).rgb - previous.Load(int3(pos, 0)).rgb);
    return max(delta.r, max(delta.g, delta.b)) >= (12.0 / 255.0) ? 1u : 0u;
}

[numthreads(HALF_TILE, HALF_TILE, 1)]
void main(uint3 tile : SV_GroupID, uint3 thread : SV_GroupThreadID, uint index : SV_GroupIndex) {
    uint2 extent;
    current.GetDimensions(extent.x, extent.y);
    uint2 pos = tile.xy * TILE_SIZE + thread.xy;
    counts[index] = difference(pos, extent)
                  + difference(pos + uint2(HALF_TILE, 0), extent)
                  + difference(pos + uint2(0, HALF_TILE), extent)
                  + difference(pos + uint2(HALF_TILE, HALF_TILE), extent);
    GroupMemoryBarrierWithGroupSync();

    for (uint offset = THREADS / 2; offset > 0; offset /= 2) {
        if (index < offset) {
            counts[index] += counts[index + offset];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if (index == 0) {
        uint columns = (extent.x + TILE_SIZE - 1) / TILE_SIZE;
        changedPixels[tile.y * columns + tile.x] = counts[0];
    }
}
)hlsl";

std::string error_message(const char* operation, HRESULT code) {
    std::ostringstream message;
    message << operation << " (HRESULT 0x" << std::hex << static_cast<std::uint32_t>(code) << ')';
    return message.str();
}

}  // namespace

GraphicsError::GraphicsError(const char* operation, HRESULT code)
    : std::runtime_error(error_message(operation, code)), code_(code) {}

void check(HRESULT result, const char* operation) {
    if (FAILED(result)) {
        throw GraphicsError(operation, result);
    }
}

std::vector<Monitor> monitors() {
    ComPtr<IDXGIFactory1> factory;
    check(CreateDXGIFactory1(IID_PPV_ARGS(&factory)), "CreateDXGIFactory1");
    std::vector<Monitor> result;
    for (UINT adapter_index = 0;; ++adapter_index) {
        ComPtr<IDXGIAdapter1> adapter;
        const auto adapter_result = factory->EnumAdapters1(adapter_index, &adapter);
        if (adapter_result == DXGI_ERROR_NOT_FOUND) {
            break;
        }
        check(adapter_result, "EnumAdapters1");
        for (UINT output_index = 0;; ++output_index) {
            ComPtr<IDXGIOutput> output;
            const auto output_result = adapter->EnumOutputs(output_index, &output);
            if (output_result == DXGI_ERROR_NOT_FOUND) {
                break;
            }
            check(output_result, "EnumOutputs");
            Monitor monitor{adapter, {}, {}};
            check(output->GetDesc(&monitor.description), "Get output description");
            if (monitor.description.AttachedToDesktop) {
                check(output.As(&monitor.output), "Get IDXGIOutput1");
                result.push_back(std::move(monitor));
            }
        }
    }
    return result;
}

Gpu::Gpu(IDXGIAdapter1* adapter, bool video) {
    constexpr D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0};
    const auto driver = adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE;
    const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | (video ? D3D11_CREATE_DEVICE_VIDEO_SUPPORT : 0);
    check(D3D11CreateDevice(adapter, driver, nullptr, flags, levels, 1, D3D11_SDK_VERSION, &device, nullptr, &context),
          "D3D11CreateDevice");
}

ComPtr<ID3D11Texture2D> TextureSlice::copy(ID3D11Texture2D* source, const RECT& region) {
    D3D11_TEXTURE2D_DESC desc{};
    source->GetDesc(&desc);
    if (region.left < 0 || region.top < 0 || region.right <= region.left || region.bottom <= region.top ||
        static_cast<UINT>(region.right) > desc.Width || static_cast<UINT>(region.bottom) > desc.Height ||
        desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM || desc.SampleDesc.Count != 1) {
        throw GraphicsError("The selected crop is outside the source texture", E_INVALIDARG);
    }
    const auto width = static_cast<UINT>(region.right - region.left);
    const auto height = static_cast<UINT>(region.bottom - region.top);
    if (width != width_ || height != height_) {
        D3D11_TEXTURE2D_DESC cropped{};
        cropped.Width = width;
        cropped.Height = height;
        cropped.MipLevels = cropped.ArraySize = cropped.SampleDesc.Count = 1;
        cropped.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        check(gpu_.device->CreateTexture2D(&cropped, nullptr, output_.ReleaseAndGetAddressOf()), "Create scoped texture");
        width_ = width;
        height_ = height;
    }
    const D3D11_BOX box{static_cast<UINT>(region.left), static_cast<UINT>(region.top), 0,
                       static_cast<UINT>(region.right), static_cast<UINT>(region.bottom), 1};
    gpu_.context->CopySubresourceRegion(output_.Get(), 0, 0, 0, 0, source, 0, &box);
    return output_;
}

Desktop::Desktop(const Gpu& gpu, const Monitor& monitor) {
    check(monitor.output->DuplicateOutput(gpu.device.Get(), &duplication_), "DuplicateOutput");
    DXGI_OUTDUPL_DESC description{};
    duplication_->GetDesc(&description);
    rotation_ = description.Rotation;
}

Desktop::~Desktop() {
    if (acquired_) {
        duplication_->ReleaseFrame();
    }
}

Desktop::Frame Desktop::next(UINT timeout_ms) {
    if (acquired_) {
        acquired_ = false;
        check(duplication_->ReleaseFrame(), "ReleaseFrame");
    }

    DXGI_OUTDUPL_FRAME_INFO info{};
    ComPtr<IDXGIResource> resource;
    const auto result = duplication_->AcquireNextFrame(timeout_ms, &info, &resource);
    if (result == DXGI_ERROR_WAIT_TIMEOUT) {
        return {};
    }
    check(result, "AcquireNextFrame");
    acquired_ = true;
    if (info.LastPresentTime.QuadPart == 0) {
        return {};  // Only the hardware pointer changed.
    }

    Frame frame{{}, info.LastPresentTime, info.AccumulatedFrames};
    check(resource.As(&frame.texture), "Get desktop texture");
    return frame;
}

TextureDelta::TextureDelta(const Gpu& gpu) : gpu_(gpu) {
    const auto size = std::to_string(tile_size);
    const D3D_SHADER_MACRO macros[] = {{"TILE_SIZE", size.c_str()}, {nullptr, nullptr}};
    ComPtr<ID3DBlob> bytecode, diagnostics;
    const auto result = D3DCompile(change_shader, sizeof(change_shader) - 1, "texture_delta.hlsl",
                                  macros, nullptr, "main", "cs_5_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0,
                                  &bytecode, &diagnostics);
    if (FAILED(result) && diagnostics) {
        throw std::runtime_error(static_cast<const char*>(diagnostics->GetBufferPointer()));
    }
    check(result, "Compile change shader");
    check(gpu_.device->CreateComputeShader(bytecode->GetBufferPointer(), bytecode->GetBufferSize(),
                                          nullptr, &shader_),
          "Create change shader");
}

void TextureDelta::resize(const D3D11_TEXTURE2D_DESC& source) {
    width_ = static_cast<int>(source.Width);
    height_ = static_cast<int>(source.Height);
    auto texture = source;
    texture.Usage = D3D11_USAGE_DEFAULT;
    texture.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    texture.CPUAccessFlags = 0;
    texture.MiscFlags = 0;
    for (int index = 0; index < 2; ++index) {
        check(gpu_.device->CreateTexture2D(&texture, nullptr, textures_[index].ReleaseAndGetAddressOf()),
              "Create texture history");
        check(gpu_.device->CreateShaderResourceView(textures_[index].Get(), nullptr,
                                                   views_[index].ReleaseAndGetAddressOf()),
              "Create texture view");
    }

    const auto columns = (width_ + tile_size - 1) / tile_size;
    const auto rows = (height_ + tile_size - 1) / tile_size;
    const auto entries = static_cast<UINT>(columns * rows);
    changed_pixels_.resize(entries);
    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = entries * sizeof(std::uint32_t);
    buffer.Usage = D3D11_USAGE_DEFAULT;
    buffer.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    check(gpu_.device->CreateBuffer(&buffer, nullptr, counts_.ReleaseAndGetAddressOf()),
          "Create change grid buffer");
    D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
    view.Format = DXGI_FORMAT_R32_UINT;
    view.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
    view.Buffer.NumElements = entries;
    check(gpu_.device->CreateUnorderedAccessView(counts_.Get(), &view, counts_view_.ReleaseAndGetAddressOf()),
          "Create change grid view");
    buffer.Usage = D3D11_USAGE_STAGING;
    buffer.BindFlags = 0;
    buffer.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(gpu_.device->CreateBuffer(&buffer, nullptr, staging_.ReleaseAndGetAddressOf()),
          "Create change grid readback buffer");
}

std::span<const std::uint32_t> TextureDelta::scan(ID3D11Texture2D* texture) {
    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    if (description.Format != DXGI_FORMAT_B8G8R8A8_UNORM || description.MipLevels != 1 ||
        description.ArraySize != 1 || description.SampleDesc.Count != 1) {
        throw std::invalid_argument("Expected a single BGRA8 desktop texture");
    }
    auto& context = gpu_.context;
    if (width_ != static_cast<int>(description.Width) || height_ != static_cast<int>(description.Height)) {
        resize(description);
        context->CopyResource(textures_[current_].Get(), texture);
        return {};
    }

    const int previous = current_;
    current_ = 1 - current_;
    context->CopyResource(textures_[current_].Get(), texture);
    ID3D11ShaderResourceView* textures[] = {views_[previous].Get(), views_[current_].Get()};
    ID3D11UnorderedAccessView* grid = counts_view_.Get();
    context->CSSetShader(shader_.Get(), nullptr, 0);
    context->CSSetShaderResources(0, 2, textures);
    context->CSSetUnorderedAccessViews(0, 1, &grid, nullptr);
    context->Dispatch((width_ + tile_size - 1) / tile_size, (height_ + tile_size - 1) / tile_size, 1);
    ID3D11ShaderResourceView* no_textures[2]{};
    ID3D11UnorderedAccessView* no_grid = nullptr;
    context->CSSetShaderResources(0, 2, no_textures);
    context->CSSetUnorderedAccessViews(0, 1, &no_grid, nullptr);

    context->CopyResource(staging_.Get(), counts_.Get());
    D3D11_MAPPED_SUBRESOURCE data{};
    check(context->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &data), "Read change grid");
    std::memcpy(changed_pixels_.data(), data.pData, changed_pixels_.size() * sizeof(std::uint32_t));
    context->Unmap(staging_.Get(), 0);
    return changed_pixels_;
}

}  // namespace neurovision
