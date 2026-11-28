#include "capture/camera_capture.hpp"

#include <mfapi.h>
#include <wrl/implements.h>

#include <condition_variable>
#include <memory>
#include <mutex>
#include <utility>

namespace neurovision {
namespace {

ComPtr<IMFAttributes> camera_attributes() {
    ComPtr<IMFAttributes> attributes;
    check(MFCreateAttributes(&attributes, 2), "Create camera attributes");
    check(attributes->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID),
          "Select camera devices");
    return attributes;
}

std::wstring attribute(IMFAttributes& attributes, REFGUID key) {
    wchar_t* value = nullptr;
    UINT32 size = 0;
    const auto result = attributes.GetAllocatedString(key, &value, &size);
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> release(value, CoTaskMemFree);
    return SUCCEEDED(result) && value ? std::wstring(value, size) : std::wstring{};
}

}  // namespace

std::vector<CameraDevice> camera_devices() {
    const MediaRuntime runtime;
    const auto attributes = camera_attributes();
    struct Devices {
        IMFActivate** items = nullptr;
        UINT32 count = 0;
        ~Devices() {
            for (UINT32 i = 0; i < count; ++i) items[i]->Release();
            CoTaskMemFree(items);
        }
    } devices;
    check(MFEnumDeviceSources(attributes.Get(), &devices.items, &devices.count), "Enumerate cameras");
    std::vector<CameraDevice> cameras;
    for (UINT32 i = 0; i < devices.count; ++i) {
        auto& device = *devices.items[i];
        auto link = attribute(device, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        if (!link.empty()) {
            auto name = attribute(device, MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
            cameras.push_back({std::move(name), std::move(link)});
        }
    }
    return cameras;
}

struct AsyncVideo::Callback : Microsoft::WRL::RuntimeClass<
    Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>, IMFSourceReaderCallback> {
    struct Sample {
        HRESULT status;
        DWORD flags;
        LONGLONG timestamp;
        ComPtr<IMFSample> data;
    };

    STDMETHODIMP OnReadSample(HRESULT status, DWORD, DWORD flags, LONGLONG timestamp, IMFSample* sample) override {
        {
            const std::lock_guard lock(mutex);
            result.emplace(Sample{status, flags, timestamp, ComPtr<IMFSample>(sample)});
        }
        available.notify_one();
        return S_OK;
    }

    STDMETHODIMP OnFlush(DWORD) override { return S_OK; }
    STDMETHODIMP OnEvent(DWORD, IMFMediaEvent*) override { return S_OK; }

    std::optional<Sample> take(std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex);
        if (!available.wait_for(lock, timeout, [&] { return result.has_value(); })) return {};
        return std::exchange(result, std::nullopt);
    }

    std::mutex mutex;
    std::condition_variable available;
    std::optional<Sample> result;
};

AsyncVideo::Source::~Source() {
    if (media) media->Shutdown();
}

AsyncVideo::AsyncVideo(const Gpu& gpu, const CameraDevice& camera) : frames_(gpu) {
    const auto attributes = camera_attributes();
    check(attributes->SetString(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK, camera.link.c_str()),
          "Select camera device");
    check(MFCreateDeviceSource(attributes.Get(), &source_.media), "Open selected camera");
    configure();
}

AsyncVideo::AsyncVideo(const Gpu& gpu, IMFMediaSource* source) : source_{ComPtr<IMFMediaSource>(source)}, frames_(gpu) {
    configure();
}

AsyncVideo::~AsyncVideo() = default;

void AsyncVideo::configure() {
    callback_ = Microsoft::WRL::Make<Callback>();
    if (!callback_) check(E_OUTOFMEMORY, "Create camera callback");
    ComPtr<IMFAttributes> attributes;
    check(MFCreateAttributes(&attributes, 3), "Create camera reader configuration");
    check(attributes->SetUnknown(MF_SOURCE_READER_ASYNC_CALLBACK, callback_.Get()), "Set camera callback");
    check(attributes->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE), "Enable camera color conversion");
    check(attributes->SetUINT32(MF_SOURCE_READER_DISCONNECT_MEDIASOURCE_ON_SHUTDOWN, TRUE), "Retain camera source ownership");
    check(MFCreateSourceReaderFromMediaSource(source_.media.Get(), attributes.Get(), &reader_), "Open camera reader");
    frames_.configure(*reader_.Get());
}

std::optional<VideoFrame> AsyncVideo::next(std::chrono::milliseconds timeout) {
    if (ended_) return {};
    if (!waiting_) {
        check(reader_->ReadSample(video_stream, 0, nullptr, nullptr, nullptr, nullptr), "Request camera frame");
        waiting_ = true;
    }
    const auto sample = callback_->take(timeout);
    if (!sample) return {};
    waiting_ = false;
    check(sample->status, "Receive camera frame");
    ended_ = (sample->flags & MF_SOURCE_READERF_ENDOFSTREAM) != 0;
    return frames_.decode(*reader_.Get(), sample->flags, sample->timestamp, sample->data.Get());
}

}  // namespace neurovision
