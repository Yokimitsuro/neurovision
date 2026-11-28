#include "integrations/local_feed.hpp"
#include "integrations/json_text.hpp"

#include <sddl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>
#include <type_traits>

namespace neurovision {
namespace {

struct Mapping { const wchar_t* data; DWORD size; };

constexpr Mapping names(FeedKind kind) {
    if (kind == FeedKind::visual) {
        return {L"Local\\NeuroVisionVisualV1", 4 * 1024 * 1024};
    }
    if (kind == FeedKind::detail) {
        return {L"Local\\NeuroVisionDetailV2", 2 * 1024 * 1024};
    }
    return {L"Local\\NeuroVisionFeedV1", 512 * 1024};
}
constexpr std::uint32_t magic = 0x3146564E;  // NVF1

struct Header {
    std::uint32_t marker, length;
    volatile LONG active;
};
static_assert(sizeof(Header) == 12);

template<typename Integer>
void append_number(std::string& payload, Integer value) {
    auto bytes = static_cast<std::make_unsigned_t<Integer>>(value);
    for (std::size_t i = 0; i < sizeof(Integer); ++i) {
        payload.push_back(static_cast<char>(bytes & 0xff));
        bytes >>= 8;
    }
}

PSECURITY_DESCRIPTOR private_descriptor() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return nullptr;
    }
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<std::uint8_t> buffer(size);
    const bool read = size && GetTokenInformation(token, TokenUser, buffer.data(), size, &size);
    CloseHandle(token);
    if (!read) {
        return nullptr;
    }
    wchar_t* sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &sid)) {
        return nullptr;
    }
    const auto sddl = std::wstring(L"D:P(A;;GA;;;") + sid + L")";
    LocalFree(sid);
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) {
        return nullptr;
    }
    return descriptor;
}

void rectangle(std::ostream& output, const Rect& rect) {
    output << '[' << rect.left << ',' << rect.top << ',' << rect.right << ',' << rect.bottom << ']';
}

void reading(std::ostream& output, const Reading& item) {
    const auto kind = item.kind == ReadingKind::possible_error ? "possible_error" :
                      item.kind == ReadingKind::notice ? "notice" : "text";
    output << "{\"event_id\":" << item.request.id << ",\"time_ms\":" << item.request.time << ",\"kind\":\""
           << kind << "\",\"region\":";
    rectangle(output, item.request.region);
    output << ",\"text\":";
    write_json_text(output, std::wstring_view(item.text).substr(0, 360));
    output << '}';
}

const char* phase_name(Phase phase) {
    switch (phase) {
    case Phase::started: return "started";
    case Phase::updated: return "updated";
    case Phase::ended: return "ended";
    case Phase::interrupted: return "interrupted";
    }
    return "unknown";
}

}  // namespace

LocalFeed::~LocalFeed() { disable(); }

bool LocalFeed::enable() {
    if (enabled()) {
        return true;
    }
    const auto descriptor = private_descriptor();
    if (!descriptor) {
        return false;
    }
    SECURITY_ATTRIBUTES security{sizeof(security), descriptor, FALSE};
    const auto mapping = names(kind_);
    const auto data_name = std::wstring(mapping.data) + suffix_;
    const auto lock_name = data_name + L"_lock";
    mutex_ = CreateMutexW(&security, FALSE, lock_name.c_str());
    if (mutex_) {
        mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, &security, PAGE_READWRITE, 0, mapping.size, data_name.c_str());
        if (mapping_ && GetLastError() != ERROR_ALREADY_EXISTS) {
            view_ = MapViewOfFile(mapping_, FILE_MAP_WRITE, 0, 0, mapping.size);
        }
    }
    LocalFree(descriptor);
    if (!view_) {
        disable();
        return false;
    }
    return true;
}

void LocalFeed::disable() {
    if (view_) {
        InterlockedExchange(&static_cast<Header*>(view_)->active, 0);
        UnmapViewOfFile(view_);
        view_ = nullptr;
    }
    if (mapping_) {
        CloseHandle(mapping_);
        mapping_ = nullptr;
    }
    if (mutex_) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

void LocalFeed::publish(std::string_view payload) {
    if (!enabled() || payload.size() > names(kind_).size - sizeof(Header)) {
        return;
    }
    const auto locked = WaitForSingleObject(mutex_, kind_ == FeedKind::detail ? 15 : 0);
    if (locked != WAIT_OBJECT_0 && locked != WAIT_ABANDONED) {
        return;
    }
    auto& header = *static_cast<Header*>(view_);
    header.marker = magic;
    header.length = static_cast<std::uint32_t>(payload.size());
    if (!payload.empty()) {
        std::memcpy(static_cast<char*>(view_) + sizeof(Header), payload.data(), payload.size());
    }
    InterlockedExchange(&header.active, 1);
    ReleaseMutex(mutex_);
}

bool VisualFeed::enable() {
    if (!feed_.enable()) {
        return false;
    }
    if (details_ && !detail_.enable()) {
        feed_.disable();
        return false;
    }
    publish();
    return true;
}

void VisualFeed::disable() {
    feed_.disable();
    detail_.disable();
    frames_.clear();
    detail_frames_.clear();
}

void VisualFeed::begin(std::uint64_t session_id) {
    session_id_ = session_id;
    sequence_ = 0;
    detail_sequence_ = 0;
    live_ = true;
    clear();
}

void VisualFeed::finish() {
    live_ = false;
    publish();
    detail_frames_.clear();
    publish_details();
}

void VisualFeed::clear() {
    frames_.clear();
    detail_frames_.clear();
    publish_details();
    publish();
}

void VisualFeed::push(VisualFrame frame) {
    if (!enabled() || frame.width <= 0 || frame.width > 384 || frame.height <= 0 || frame.height > 216 ||
        frame.rgb.size() != static_cast<std::size_t>(frame.width * frame.height * 3)) {
        return;
    }
    if (frames_.size() == 12) {
        frames_.pop_front();
    }
    frames_.push_back({++sequence_, std::move(frame)});
    publish();
}

void VisualFeed::push_detail(const VisualDetail& focus) {
    if (!detail_.enabled() || !live_) return;
    if (detail_frames_.size() == 4) {
        detail_frames_.pop_front();
    }
    detail_frames_.push_back({++detail_sequence_, focus});
    publish_details();
}

void VisualFeed::publish_details() {
    if (!detail_.enabled()) return;
    std::string payload;
    std::size_t length = 12;
    for (const auto& stored : detail_frames_) {
        length += 39 + stored.detail.before.rgb.size() + stored.detail.after.rgb.size();
    }
    payload.reserve(length);
    append_number(payload, session_id_);
    append_number(payload, static_cast<std::uint32_t>(detail_frames_.size()));
    for (const auto& stored : detail_frames_) {
        const auto& focus = stored.detail;
        const auto& before = focus.before;
        const auto& after = focus.after;
        append_number(payload, stored.sequence);
        append_number(payload, before.time);
        append_number(payload, after.time);
        append_number(payload, static_cast<std::uint32_t>(focus.region.left));
        append_number(payload, static_cast<std::uint32_t>(focus.region.top));
        append_number(payload, static_cast<std::uint16_t>(after.width));
        append_number(payload, static_cast<std::uint16_t>(after.height));
        append_number(payload, static_cast<std::uint16_t>(after.rotation));
        append_number(payload, static_cast<std::uint8_t>(focus.brief));
        payload.append(reinterpret_cast<const char*>(before.rgb.data()), before.rgb.size());
        payload.append(reinterpret_cast<const char*>(after.rgb.data()), after.rgb.size());
    }
    detail_.publish(payload);
}

void VisualFeed::publish() {
    if (!enabled()) {
        return;
    }
    std::string payload;
    if (!frames_.empty()) {
        payload.reserve(16 + frames_.size() * (22 + frames_.back().frame.rgb.size()));
    }
    append_number(payload, session_id_);
    append_number(payload, static_cast<std::uint32_t>(frames_.size()));
    append_number(payload, static_cast<std::uint32_t>(live_));
    for (const auto& stored : frames_) {
        const auto& frame = stored.frame;
        append_number(payload, stored.sequence);
        append_number(payload, frame.time);
        append_number(payload, static_cast<std::uint16_t>(frame.width));
        append_number(payload, static_cast<std::uint16_t>(frame.height));
        append_number(payload, static_cast<std::uint16_t>(frame.rotation));
        payload.append(reinterpret_cast<const char*>(frame.rgb.data()), frame.rgb.size());
    }
    feed_.publish(payload);
}

std::string feed_snapshot(std::string_view state, std::uint64_t session_id, Milliseconds time,
                          const std::optional<SourceInfo>& source, const SessionStats& stats,
                          const std::optional<ReaderStatus>& reader, std::span<const Event> events,
                          const MemoryReport& report) {
    std::ostringstream output;
    output << "{\"schema_version\":1,\"available\":true,\"state\":\"" << state << "\",\"session_id\":" << session_id
           << ",\"session_time_ms\":" << time << ",\"frames_processed\":" << stats.frames
           << ",\"frames_coalesced\":" << stats.coalesced << ",\"source\":";
    if (source) {
        constexpr std::array kind_names{"monitor", "video_file", "window", "region", "camera"};
        output << "{\"width\":" << source->width << ",\"height\":" << source->height
               << ",\"dxgi_rotation\":" << source->rotation << ",\"kind\":\""
               << kind_names[static_cast<std::size_t>(source->kind)]
               << "\",\"duration_ms\":" << source->duration << '}';
    } else {
        output << "null";
    }
    output << ",\"ocr_available\":" << (reader && reader->available ? "true" : "false") << ",\"activity\":[";
    bool comma = false;
    for (const auto& event : events.last(std::min<std::size_t>(events.size(), 100))) {
        const auto& item = event.activity;
        output << (comma ? "," : "") << "{\"event_id\":" << item.id << ",\"phase\":\"" << phase_name(event.phase)
               << "\",\"first_seen_ms\":" << item.first_seen << ",\"last_seen_ms\":" << item.last_seen
               << ",\"observations\":" << item.observations << ",\"first_region\":";
        rectangle(output, item.first);
        output << ",\"last_region\":";
        rectangle(output, item.latest);
        output << '}';
        comma = true;
    }
    output << "],\"readings\":[";
    comma = false;
    const auto evidence = std::span(report.evidence);
    for (const auto& item : evidence.last(std::min<std::size_t>(evidence.size(), 64))) {
        output << (comma ? "," : "");
        reading(output, item);
        comma = true;
    }
    output << "],\"connection_sequences\":[";
    comma = false;
    const auto sequences = std::span(report.interruptions);
    for (const auto& sequence : sequences.last(std::min<std::size_t>(sequences.size(), 8))) {
        output << (comma ? "," : "") << "{\"loss\":";
        reading(output, sequence.loss);
        output << ",\"retry\":";
        if (sequence.retry) {
            reading(output, *sequence.retry);
        } else {
            output << "null";
        }
        output << ",\"recovery\":";
        if (sequence.recovery) {
            reading(output, *sequence.recovery);
            output << ",\"time_between_notices_ms\":" << sequence.recovery->request.time - sequence.loss.request.time;
        } else {
            output << "null,\"time_between_notices_ms\":null";
        }
        output << '}';
        comma = true;
    }
    output << "],\"camera_marks\":[";
    comma = false;
    const auto marks = std::span(report.camera_marks);
    for (const auto& mark : marks.last(std::min<std::size_t>(marks.size(), 32))) {
        output << (comma ? ",{" : "{");
        write_camera_mark(output, mark);
        output << '}';
        comma = true;
    }
    output << "],\"scene_marks\":[";
    comma = false;
    const auto scenes = std::span(report.scene_marks);
    for (const auto& mark : scenes.last(std::min<std::size_t>(scenes.size(), 32))) {
        output << (comma ? ",{" : "{");
        write_scene_mark(output, mark);
        output << '}';
        comma = true;
    }
    const bool truncated = events.size() > 100 || evidence.size() > 64 || sequences.size() > 8 || marks.size() > 32 || scenes.size() > 32;
    output << "],\"truncated\":" << (truncated ? "true" : "false") << '}';
    return output.str();
}

}  // namespace neurovision
