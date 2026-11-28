#include "audio/system_audio.hpp"

#include <windows.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace neurovision {
namespace {

using Microsoft::WRL::ComPtr;

constexpr REFERENCE_TIME device_buffer = 2'000'000;  // 200 ms, in 100-nanosecond units.
constexpr DWORD poll_ms = 20;
constexpr DWORD reopen_ms = 1000;
// A packet that starts this much after the last sample marks a real gap, which is filled with silence.
constexpr std::int64_t gap_tolerance = SystemAudio::sample_rate / 20;
// While nothing plays, silence is added up to this long before now, so a late packet still fits after it.
constexpr std::int64_t quiet_margin = SystemAudio::sample_rate / 4;

enum class SampleType { float32, int16, int24, int32, unknown };

SampleType sample_type(const WAVEFORMATEX& format) {
    auto tag = format.wFormatTag;
    if (tag == WAVE_FORMAT_EXTENSIBLE && format.cbSize >= 22) {
        const auto& extensible = reinterpret_cast<const WAVEFORMATEXTENSIBLE&>(format);
        tag = extensible.SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT ? WAVE_FORMAT_IEEE_FLOAT :
              extensible.SubFormat == KSDATAFORMAT_SUBTYPE_PCM ? WAVE_FORMAT_PCM : 0;
    }
    if (tag == WAVE_FORMAT_IEEE_FLOAT && format.wBitsPerSample == 32) return SampleType::float32;
    if (tag != WAVE_FORMAT_PCM) return SampleType::unknown;
    switch (format.wBitsPerSample) {
    case 16: return SampleType::int16;
    case 24: return SampleType::int24;
    case 32: return SampleType::int32;
    default: return SampleType::unknown;
    }
}

// Averages the channels of each frame into one sample between -1 and 1.
void mix_to_mono(const BYTE* data, UINT32 frames, const WAVEFORMATEX& format, SampleType type, std::vector<float>& mono) {
    const int channels = std::max<int>(1, format.nChannels);
    const int bytes = format.wBitsPerSample / 8;
    mono.resize(frames);
    for (UINT32 frame = 0; frame < frames; ++frame) {
        double sum = 0;
        for (int channel = 0; channel < channels; ++channel) {
            const BYTE* sample = data + (static_cast<std::size_t>(frame) * channels + channel) * bytes;
            switch (type) {
            case SampleType::float32: {
                float value;
                std::memcpy(&value, sample, 4);
                sum += value;
                break;
            }
            case SampleType::int16: {
                std::int16_t value;
                std::memcpy(&value, sample, 2);
                sum += value / 32768.0;
                break;
            }
            case SampleType::int24: {
                const std::int32_t value = (sample[0] << 8 | sample[1] << 16 | sample[2] << 24) >> 8;
                sum += value / 8388608.0;
                break;
            }
            case SampleType::int32: {
                std::int32_t value;
                std::memcpy(&value, sample, 4);
                sum += value / 2147483648.0;
                break;
            }
            case SampleType::unknown: break;
            }
        }
        mono[frame] = static_cast<float>(sum / channels);
    }
}

struct Loopback {
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    WAVEFORMATEX* format = nullptr;
    SampleType type = SampleType::unknown;

    ~Loopback() {
        if (client) client->Stop();
        CoTaskMemFree(format);
    }
};

// Opens the default playback device for loopback capture, or returns nothing when there is none.
std::unique_ptr<Loopback> open_loopback() {
    ComPtr<IMMDeviceEnumerator> devices;
    ComPtr<IMMDevice> device;
    auto loopback = std::make_unique<Loopback>();
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) ||
        FAILED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device)) ||
        FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &loopback->client)) ||
        FAILED(loopback->client->GetMixFormat(&loopback->format))) {
        return nullptr;
    }
    loopback->type = sample_type(*loopback->format);
    if (loopback->type == SampleType::unknown ||
        FAILED(loopback->client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, device_buffer, 0,
                                            loopback->format, nullptr)) ||
        FAILED(loopback->client->GetService(IID_PPV_ARGS(&loopback->capture))) || FAILED(loopback->client->Start())) {
        return nullptr;
    }
    return loopback;
}

// Counts 16 kHz sample periods since it was created, on the performance counter.
class Stopwatch {
public:
    Stopwatch() {
        QueryPerformanceFrequency(&frequency_);
        QueryPerformanceCounter(&origin_);
    }
    std::int64_t samples() const {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return (now.QuadPart - origin_.QuadPart) * SystemAudio::sample_rate / frequency_.QuadPart;
    }
    // The sample position of a packet time that WASAPI reports in 100-nanosecond units of the same counter.
    std::int64_t samples_at(UINT64 time_100ns) const {
        // Whole seconds first: the counter times 10^7 would overflow after a few days of uptime.
        const auto origin_100ns = origin_.QuadPart / frequency_.QuadPart * 10'000'000 +
                                  origin_.QuadPart % frequency_.QuadPart * 10'000'000 / frequency_.QuadPart;
        return (static_cast<std::int64_t>(time_100ns) - origin_100ns) * SystemAudio::sample_rate / 10'000'000;
    }

private:
    LARGE_INTEGER frequency_, origin_;
};

}  // namespace

Resampler::Resampler(int input_rate, int output_rate)
    : step_(static_cast<double>(input_rate) / std::max(1, output_rate)) {}

void Resampler::push(std::span<const float> input, std::vector<std::int16_t>& output) {
    for (const float sample : input) {
        double remaining = 1;
        while (remaining > 0) {
            const double taken = std::min(step_ - filled_, remaining);
            sum_ += sample * taken;
            filled_ += taken;
            remaining -= taken;
            if (filled_ >= step_ - 1e-9) {
                const auto value = std::clamp(sum_ / step_, -1.0, 1.0);
                output.push_back(static_cast<std::int16_t>(std::lround(value * 32767)));
                sum_ = filled_ = 0;
            }
        }
    }
}

SystemAudio::SystemAudio(Sink sink) : sink_(std::move(sink)) {
    worker_ = std::jthread([this](std::stop_token stop) { run(stop); });
}

SystemAudio::~SystemAudio() {
    worker_.request_stop();
}

void SystemAudio::run(std::stop_token stop) {
    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const Stopwatch clock;
    std::int64_t sent = 0;
    std::int64_t last_packet = 0;  // Clock position when the last packet arrived.
    std::vector<float> mono;
    std::vector<std::int16_t> samples;
    const auto silence_until = [&](std::int64_t position) {
        if (position > sent) {
            samples.assign(static_cast<std::size_t>(position - sent), 0);
            sink_(samples);
            sent = position;
        }
    };
    while (!stop.stop_requested()) {
        auto loopback = open_loopback();
        if (!loopback) {
            silence_until(clock.samples() - quiet_margin);
            Sleep(reopen_ms);
            continue;
        }
        Resampler resampler(static_cast<int>(loopback->format->nSamplesPerSec), sample_rate);
        bool lost = false;
        while (!stop.stop_requested() && !lost) {
            Sleep(poll_ms);
            UINT32 waiting = 0;
            if (FAILED(loopback->capture->GetNextPacketSize(&waiting))) {
                lost = true;  // The device changed or disappeared; open the new default one.
                break;
            }
            if (!waiting) {
                // Windows sends nothing while nothing plays; silence keeps the position in time, but only once
                // no packet has come for a while, so slow delivery during playback is never mistaken for a pause.
                if (const auto now = clock.samples(); now - last_packet > quiet_margin) {
                    silence_until(now - quiet_margin);
                }
                continue;
            }
            while (waiting && !lost) {
                BYTE* data = nullptr;
                UINT32 frames = 0;
                DWORD flags = 0;
                UINT64 time = 0;
                if (FAILED(loopback->capture->GetBuffer(&data, &frames, &flags, nullptr, &time))) {
                    lost = true;
                    break;
                }
                last_packet = clock.samples();
                // Packets are placed by their own time, so playback that resumes after a pause lands where it
                // belongs, while back-to-back packets are never split by silence.
                if (!(flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) && time) {
                    // A time beyond the clock is not trusted, so it can never add more silence than has passed.
                    const auto position = std::min(clock.samples_at(time), clock.samples());
                    if (position > sent + gap_tolerance) {
                        silence_until(position);
                    }
                }
                if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                    mono.assign(frames, 0.0f);
                } else {
                    mix_to_mono(data, frames, *loopback->format, loopback->type, mono);
                }
                loopback->capture->ReleaseBuffer(frames);
                samples.clear();
                resampler.push(mono, samples);
                if (!samples.empty()) {
                    sink_(samples);
                    sent += static_cast<std::int64_t>(samples.size());
                }
                lost = FAILED(loopback->capture->GetNextPacketSize(&waiting));
            }
        }
    }
    if (SUCCEEDED(apartment)) {
        CoUninitialize();
    }
}

}  // namespace neurovision
