#pragma once

#include "session/session.hpp"
#include "vision/temporal.hpp"

#include <functional>

namespace neurovision {

enum class FeedKind { events, visual, detail };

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
    void publish(std::size_t size, const std::function<void(char*)>& write);

private:
    FeedKind kind_;
    std::wstring suffix_;
    HANDLE mapping_ = nullptr;
    HANDLE mutex_ = nullptr;
    void* view_ = nullptr;
};

class VisualFeed {
public:
    explicit VisualFeed(std::wstring suffix = {}, bool details = false)
        : feed_(FeedKind::visual, suffix), detail_(FeedKind::detail, std::move(suffix)), details_(details) {}
    bool enable();
    void disable();
    bool enabled() const { return feed_.enabled(); }
    void begin(std::uint64_t session_id);
    void finish();
    void clear();
    void push(VisualFrame frame);
    void push_detail(const VisualDetail& detail);

private:
    void publish();
    void publish_details();

    struct StoredFrame { std::uint64_t sequence; VisualFrame frame; };
    struct StoredDetail { std::uint64_t sequence; VisualDetail detail; };
    LocalFeed feed_;
    LocalFeed detail_;
    bool details_;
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
                          const MemoryReport& report);

}  // namespace neurovision
