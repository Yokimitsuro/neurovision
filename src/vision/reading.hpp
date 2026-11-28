#pragma once

#include "capture/windows_gpu.hpp"

#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace neurovision {

struct ReadRequest {
    std::uint64_t id;
    Milliseconds time;
    Rect region;
};

struct RegionPixels {
    ReadRequest request;
    std::vector<std::uint8_t> bgra;
};

enum class ReadingKind { text, notice, possible_error };

struct Reading {
    ReadRequest request;
    ReadingKind kind;
    std::wstring text;
};

struct TextLine {
    std::wstring text;
    Rect box;  // In the pixels of the image that was read.
};

struct TextLayout {
    std::wstring language;  // BCP-47 tag of the recognizer, such as es-ES.
    std::vector<TextLine> lines;
};

// Reads a BGRA image right away with the OCR engine of the user's languages, trying a doubled copy when the
// letters are tiny. Returns nothing when no recognition language is installed. Call it from a thread in the
// multithreaded apartment.
std::optional<TextLayout> read_text(const std::vector<std::uint8_t>& bgra, int width, int height);

class RegionReadback {
public:
    static constexpr int max_width = 896;
    static constexpr int max_height = 448;

    explicit RegionReadback(const Gpu& gpu) : gpu_(gpu) {}
    bool capture(ID3D11Texture2D* source, ReadRequest request);
    std::vector<RegionPixels> collect(bool wait = false);

private:
    struct Slot {
        ComPtr<ID3D11Texture2D> texture;
        ReadRequest request{};
    };

    const Gpu& gpu_;
    std::array<Slot, 4> slots_;
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

class RegionReader {
public:
    using ResultSink = std::function<void(Reading)>;
    using StatusSink = std::function<void(bool available, std::wstring message)>;

    RegionReader(ResultSink on_reading, StatusSink on_status);
    ~RegionReader();
    bool ready() const { return ready_.load(); }
    bool enqueue(RegionPixels sample);

private:
    void run();

    ResultSink on_reading_;
    StatusSink on_status_;
    std::atomic_bool ready_ = false;
    std::mutex mutex_;
    std::condition_variable available_;
    std::deque<RegionPixels> queue_;
    bool closing_ = false;
    std::thread worker_;
};

}  // namespace neurovision
