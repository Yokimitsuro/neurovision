#pragma once

#include <cstdint>
#include <functional>
#include <span>
#include <stop_token>
#include <thread>
#include <vector>

namespace neurovision {

// Turns mono samples at any rate into 16-bit samples at `output_rate`. Each output sample averages the
// input it covers, which keeps speech clear and removes tones the lower rate cannot carry.
class Resampler {
public:
    Resampler(int input_rate, int output_rate);
    void push(std::span<const float> input, std::vector<std::int16_t>& output);

private:
    double step_;        // Input samples per output sample.
    double filled_ = 0;  // Input already added to the current output sample.
    double sum_ = 0;
};

// Captures what the default playback device plays (WASAPI loopback) as 16 kHz mono samples, on its own
// thread. Windows sends nothing while nothing plays, so the gaps are filled with silence and sample N stays
// N / 16 ms after the start. A changed or lost device is reopened.
class SystemAudio {
public:
    static constexpr int sample_rate = 16000;
    using Sink = std::function<void(std::span<const std::int16_t> samples)>;

    explicit SystemAudio(Sink sink);
    ~SystemAudio();
    SystemAudio(const SystemAudio&) = delete;
    SystemAudio& operator=(const SystemAudio&) = delete;

private:
    void run(std::stop_token stop);

    Sink sink_;
    std::jthread worker_;
};

}  // namespace neurovision
