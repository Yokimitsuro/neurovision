#include "capture/video_file.hpp"

#include <d3d11_4.h>
#include <mfapi.h>
#include <mferror.h>
#include <propvarutil.h>

#include <cstring>
#include <system_error>
#include <utility>

namespace neurovision {
namespace {

constexpr auto ticks_per_ms = 10000;

}  // namespace

MediaRuntime::MediaRuntime() {
    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (apartment != RPC_E_CHANGED_MODE) {
        check(apartment, "Initialize COM for video");
        owns_com_ = true;
    }
    const auto result = MFStartup(MF_VERSION);
    if (FAILED(result)) {
        if (owns_com_) CoUninitialize();
        check(result, "Initialize Media Foundation");
    }
}

MediaRuntime::~MediaRuntime() {
    MFShutdown();
    if (owns_com_) CoUninitialize();
}

VideoFile::VideoFile(const Gpu& gpu, const std::filesystem::path& path) : frames_(gpu) {
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error)) {
        check(HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND), "Open local video file");
    }
    ComPtr<ID3D11VideoDevice> decoder;
    if (SUCCEEDED(gpu.device.As(&decoder))) {
        try {
            open(gpu, path, true);
        } catch (const GraphicsError&) {
            // Some codecs or drivers cannot decode into textures; the software decoder still reads the file.
            reader_.Reset();
            devices_.Reset();
        }
    }
    if (!reader_) {
        open(gpu, path, false);
    }

    PROPVARIANT duration;
    PropVariantInit(&duration);
    if (SUCCEEDED(reader_->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                    MF_PD_DURATION, &duration)) && duration.vt == VT_UI8) {
        duration_ = static_cast<Milliseconds>(duration.uhVal.QuadPart / ticks_per_ms);
    }
    PropVariantClear(&duration);
}

void VideoFile::open(const Gpu& gpu, const std::filesystem::path& path, bool hardware) {
    ComPtr<IMFAttributes> attributes;
    check(MFCreateAttributes(&attributes, 3), "Create video reader configuration");
    if (hardware) {
        // Media Foundation decodes on its own threads with this device, so its context must be serialized.
        ComPtr<ID3D11Multithread> multithread;
        check(gpu.context.As(&multithread), "Protect the video device");
        multithread->SetMultithreadProtected(TRUE);
        UINT token = 0;
        check(MFCreateDXGIDeviceManager(&token, &devices_), "Create video device manager");
        check(devices_->ResetDevice(gpu.device.Get(), token), "Share the video device");
        check(attributes->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, devices_.Get()), "Use the GPU video decoder");
        check(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE), "Convert video on the GPU");
        check(attributes->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE), "Allow hardware video decoders");
    } else {
        check(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE), "Enable video color conversion");
    }
    check(MFCreateSourceReaderFromURL(path.c_str(), attributes.Get(), &reader_), "Open local video file");
    frames_.configure(*reader_.Get(), hardware);
}

void VideoFrames::configure(IMFSourceReader& reader, bool gpu_output) {
    check(reader.SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE), "Deselect media streams");
    check(reader.SetStreamSelection(video_stream, TRUE), "Select video stream");
    ComPtr<IMFMediaType> format;
    check(MFCreateMediaType(&format), "Create decoded media type");
    check(format->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video), "Select video media type");
    // ARGB32 maps to the BGRA textures used everywhere else; RGB32 would leave an undefined alpha channel.
    check(format->SetGUID(MF_MT_SUBTYPE, gpu_output ? MFVideoFormat_ARGB32 : MFVideoFormat_RGB32), "Select RGB output");
    check(reader.SetCurrentMediaType(video_stream, nullptr, format.Get()), "Select video decoder");
    gpu_output_ = gpu_output;
    update_format(reader);
}

void VideoFrames::update_format(IMFSourceReader& reader) {
    ComPtr<IMFMediaType> format;
    check(reader.GetCurrentMediaType(video_stream, &format), "Get decoded video format");
    UINT32 width, height;
    check(MFGetAttributeSize(format.Get(), MF_MT_FRAME_SIZE, &width, &height), "Get video dimensions");
    GUID subtype{};
    check(format->GetGUID(MF_MT_SUBTYPE, &subtype), "Get decoded pixel format");
    if (subtype != (gpu_output_ ? MFVideoFormat_ARGB32 : MFVideoFormat_RGB32) || width == 0 || height == 0 ||
        width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION) {
        throw GraphicsError("Unsupported decoded video format", MF_E_INVALIDMEDIATYPE);
    }
    UINT32 stride;
    if (SUCCEEDED(format->GetUINT32(MF_MT_DEFAULT_STRIDE, &stride))) {
        default_stride_ = static_cast<LONG>(stride);
    } else {
        check(MFGetStrideForBitmapInfoHeader(MFVideoFormat_RGB32.Data1, width, &default_stride_), "Get video row stride");
    }
    if (width_ == width && height_ == height) {
        return;
    }
    width_ = width;
    height_ = height;
    D3D11_TEXTURE2D_DESC description{};
    description.Width = width;
    description.Height = height;
    description.MipLevels = description.ArraySize = description.SampleDesc.Count = 1;
    description.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    check(gpu_.device->CreateTexture2D(&description, nullptr, texture_.ReleaseAndGetAddressOf()), "Create video texture");
    check(gpu_.device->CreateShaderResourceView(texture_.Get(), nullptr, view_.ReleaseAndGetAddressOf()),
          "Create video texture view");
    new_format_ = true;
}

std::optional<CameraImage> VideoFrames::copy_surface(IMFMediaBuffer* buffer, Milliseconds time) {
    ComPtr<IMFDXGIBuffer> surface;
    if (!gpu_output_ || FAILED(buffer->QueryInterface(IID_PPV_ARGS(&surface)))) {
        return std::nullopt;
    }
    ComPtr<ID3D11Texture2D> decoded;
    UINT slice = 0;
    check(surface->GetResource(IID_PPV_ARGS(&decoded)), "Get decoded video texture");
    check(surface->GetSubresourceIndex(&slice), "Get decoded video slice");
    D3D11_TEXTURE2D_DESC description{};
    decoded->GetDesc(&description);
    if (description.Format != DXGI_FORMAT_B8G8R8A8_UNORM || description.Width < width_ || description.Height < height_) {
        return std::nullopt;  // Read the pixels through the CPU instead.
    }
    const D3D11_BOX frame{0, 0, 0, width_, height_, 1};
    gpu_.context->CopySubresourceRegion(texture_.Get(), 0, 0, 0, 0, decoded.Get(), slice, &frame);
    // Camera and scene detection need a small grayscale view; reduce on the GPU and read back only that.
    if (!sampler_) {
        sampler_.emplace(gpu_);
    }
    return camera_image(sampler_->sample(view_.Get(), static_cast<int>(width_), static_cast<int>(height_), time,
                                         DXGI_MODE_ROTATION_IDENTITY));
}

CameraImage VideoFrames::upload(const BYTE* top, LONG stride) {
    const auto row_bytes = static_cast<std::size_t>(width_) * 4;
    if (!top || std::abs(static_cast<std::int64_t>(stride)) < static_cast<std::int64_t>(row_bytes)) {
        throw GraphicsError("Invalid video buffer pitch", MF_E_INVALIDMEDIATYPE);
    }
    const auto image = camera_image(top, width_, height_, stride);
    if (stride < 0) {
        top_down_.resize(row_bytes * height_);
        for (UINT32 y = 0; y < height_; ++y) {
            std::memcpy(top_down_.data() + y * row_bytes, top + static_cast<std::ptrdiff_t>(y) * stride, row_bytes);
        }
        top = top_down_.data();
        stride = static_cast<LONG>(row_bytes);
    }
    gpu_.context->UpdateSubresource(texture_.Get(), 0, nullptr, top, static_cast<UINT>(stride), 0);
    return image;
}

CameraImage VideoFrames::copy_frame(IMFMediaBuffer* buffer) {
    ComPtr<IMF2DBuffer> two_dimensional;
    BYTE* first_row = nullptr;
    LONG pitch = 0;
    if (SUCCEEDED(buffer->QueryInterface(IID_PPV_ARGS(&two_dimensional))) &&
        SUCCEEDED(two_dimensional->Lock2D(&first_row, &pitch))) {
        struct Unlock { IMF2DBuffer* buffer; ~Unlock() { buffer->Unlock2D(); } } unlock{two_dimensional.Get()};
        return upload(first_row, pitch);
    }
    DWORD size = 0;
    check(buffer->Lock(&first_row, nullptr, &size), "Lock decoded frame");
    struct Unlock { IMFMediaBuffer* buffer; ~Unlock() { buffer->Unlock(); } } unlock{buffer};
    const auto absolute_pitch = static_cast<std::size_t>(std::abs(static_cast<std::int64_t>(default_stride_)));
    if (size < absolute_pitch * (height_ - 1) + static_cast<std::size_t>(width_) * 4) {
        throw GraphicsError("Truncated decoded frame", MF_E_BUFFERTOOSMALL);
    }
    if (default_stride_ < 0) {
        first_row += absolute_pitch * (height_ - 1);
    }
    return upload(first_row, default_stride_);
}

std::optional<VideoFrame> VideoFrames::decode(IMFSourceReader& reader, DWORD flags, LONGLONG timestamp, IMFSample* sample) {
    if (flags & MF_SOURCE_READERF_ERROR) {
        throw GraphicsError("Video decoder stopped", E_FAIL);
    }
    if (flags & (MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED | MF_SOURCE_READERF_NATIVEMEDIATYPECHANGED)) {
        update_format(reader);
    }
    if (!sample) return {};
    const auto time = std::max<Milliseconds>(0, timestamp / ticks_per_ms);
    ComPtr<IMFMediaBuffer> buffer;
    check(sample->GetBufferByIndex(0, &buffer), "Get decoded pixels");
    auto image = copy_surface(buffer.Get(), time);
    if (!image) {
        ComPtr<IMFMediaBuffer> pixels;
        check(sample->ConvertToContiguousBuffer(&pixels), "Get decoded pixels");
        image = copy_frame(pixels.Get());
    }
    return VideoFrame{texture_, *image, time, std::exchange(new_format_, false)};
}

std::optional<VideoFrame> VideoFile::next() {
    while (!ended_) {
        DWORD flags = 0;
        LONGLONG timestamp = 0;
        ComPtr<IMFSample> sample;
        check(reader_->ReadSample(video_stream, 0, nullptr, &flags, &timestamp, &sample), "Decode video frame");
        ended_ = (flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
        if (auto frame = frames_.decode(*reader_.Get(), flags, timestamp, sample.Get())) return frame;
    }
    return {};
}

}  // namespace neurovision
