#pragma once

#include "audio/speech.hpp"
#include "session/session.hpp"
#include "vision/temporal.hpp"

#include <functional>
#include <mutex>
#include <span>
#include <vector>

namespace neurovision {

enum class FeedKind { events, visual, detail, focus_request, focus, memory, audio };

// Shared-memory layout that src/integrations/neurovision_mcp.py reads. tests/test_mcp.py compares the
// Python constants with these values through `neurovision_selftest --layout`.
struct FeedMapping {
    const wchar_t* name;
    DWORD size;
};

constexpr FeedMapping feed_mapping(FeedKind kind) {
    switch (kind) {
    case FeedKind::visual: return {L"Local\\NeuroVisionVisualV1", 4 * 1024 * 1024};
    case FeedKind::detail: return {L"Local\\NeuroVisionDetailV2", 2 * 1024 * 1024};
    case FeedKind::focus_request: return {L"Local\\NeuroVisionFocusRequestV1", 4 * 1024};
    case FeedKind::focus: return {L"Local\\NeuroVisionFocusV1", 8 * 1024 * 1024};
    case FeedKind::memory: return {L"Local\\NeuroVisionMemoryV1", 24 * 1024 * 1024};
    case FeedKind::audio: return {L"Local\\NeuroVisionAudioV1", 2 * 1024 * 1024};
    case FeedKind::events: break;
    }
    return {L"Local\\NeuroVisionFeedV1", 512 * 1024};
}

inline constexpr std::size_t shared_frame_limit = 12;
inline constexpr std::size_t shared_detail_limit = 4;

class LocalFeed {
public:
    explicit LocalFeed(FeedKind kind = FeedKind::events, std::wstring suffix = {})
        : kind_(kind), suffix_(std::move(suffix)) {}
    ~LocalFeed();
    LocalFeed(const LocalFeed&) = delete;
    LocalFeed& operator=(const LocalFeed&) = delete;

    bool enable();
    void disable();
    bool enabled() const { return view_ != nullptr; }
    void publish(std::string_view payload);
    // Lets `write` fill exactly `size` bytes of the shared view while it is locked, avoiding a staging copy.
    // Returns false when the feed is closed or a reader kept it busy, and `write` was not called.
    bool publish(std::size_t size, const std::function<void(char*)>& write);
    // Copies what another process wrote, if the feed holds a complete payload and is not busy.
    std::optional<std::string> read() const;

private:
    FeedKind kind_;
    std::wstring suffix_;
    HANDLE mapping_ = nullptr;
    HANDLE mutex_ = nullptr;
    void* view_ = nullptr;
};

// Full-resolution looks for MCP clients: a client writes a request into one feed and the capture thread
// answers in the other. The window thread opens and closes both while the capture thread uses them.
class FocusChannel {
public:
    explicit FocusChannel(std::wstring suffix = {})
        : requests_(FeedKind::focus_request, suffix), images_(FeedKind::focus, std::move(suffix)) {}
    bool enable();
    void disable();
    bool enabled() const;
    std::optional<FocusRequest> next();  // A request newer than the last one taken.
    void answer(const FocusRequest& request, const FocusReply& reply);
    FocusPort port();  // Valid while this channel lives.

private:
    mutable std::mutex lock_;
    LocalFeed requests_;
    LocalFeed images_;
    std::uint64_t last_request_ = 0;
};

// The last minute of system audio as 16 kHz mono samples for the hearing helper. The writer fills a ring in
// place and counts every sample it has written, so a reader can tell what is new and what it missed.
class AudioFeed {
public:
    static constexpr std::uint32_t capacity = 16000 * 60;

    explicit AudioFeed(std::wstring suffix = {}) : feed_(FeedKind::audio, std::move(suffix)) {}
    bool enable() { return feed_.enable(); }
    void disable() { feed_.disable(); }
    bool enabled() const { return feed_.enabled(); }
    // Starts a new recording whose first sample is at session time `origin`.
    void begin(std::uint64_t session_id, Milliseconds origin);
    void write(std::span<const std::int16_t> samples);

private:
    LocalFeed feed_;
    std::uint64_t session_id_ = 0;
    Milliseconds origin_ = 0;
    std::uint64_t written_ = 0;
    std::vector<std::int16_t> pending_;  // Samples a busy reader kept out; they go in with the next ones.
};

// The visual memory of a session as JPEG keyframes, in order. The oldest leave once the rest no longer fit.
class MemoryFeed {
public:
    explicit MemoryFeed(std::wstring suffix = {}) : feed_(FeedKind::memory, std::move(suffix)) {}
    bool enable();
    void disable();
    bool enabled() const { return feed_.enabled(); }
    void begin(std::uint64_t session_id);
    void remember(const VisualFrame& image);

private:
    void publish();

    struct Stored {
        std::uint64_t sequence;
        VisualFrame shape;  // Time, size and rotation; the pixels live in `jpeg`.
        std::vector<std::uint8_t> jpeg;
    };
    LocalFeed feed_;
    std::deque<Stored> kept_;
    std::size_t bytes_ = 0;
    std::uint64_t session_id_ = 0;
    std::uint64_t sequence_ = 0;
};

class VisualFeed {
public:
    // `details` adds the observer's before-and-after crops; `focus` adds what MCP clients use besides the
    // live frames: full-resolution looks and the visual memory.
    explicit VisualFeed(std::wstring suffix = {}, bool details = false, bool focus = true)
        : feed_(FeedKind::visual, suffix), detail_(FeedKind::detail, suffix), focus_(suffix), memory_(std::move(suffix)),
          details_(details), focus_wanted_(focus) {}
    bool enable();
    void disable();
    bool enabled() const { return feed_.enabled(); }
    void begin(std::uint64_t session_id);
    void finish();
    void clear();
    void push(VisualFrame frame);
    void push_detail(const VisualDetail& detail);
    void remember(const Keyframe& keyframe) { memory_.remember(keyframe.image); }
    FocusChannel& focus() { return focus_; }

private:
    void publish();
    void publish_details();

    struct StoredFrame { std::uint64_t sequence; VisualFrame frame; };
    struct StoredDetail { std::uint64_t sequence; VisualDetail detail; };
    LocalFeed feed_;
    LocalFeed detail_;
    FocusChannel focus_;
    MemoryFeed memory_;
    bool details_;
    bool focus_wanted_;
    std::deque<StoredFrame> frames_;
    std::deque<StoredDetail> detail_frames_;
    std::uint64_t session_id_ = 0;
    std::uint64_t sequence_ = 0;
    std::uint64_t detail_sequence_ = 0;
    bool live_ = false;
};

std::string feed_snapshot(std::string_view state, std::uint64_t session_id, Milliseconds time,
                          const std::optional<SourceInfo>& source, const SessionStats& stats,
                          const std::optional<ReaderStatus>& reader, std::span<const Event> events,
                          const MemoryReport& report, HearingState hearing = HearingState::off,
                          std::span<const Speech> speech = {});

}  // namespace neurovision
