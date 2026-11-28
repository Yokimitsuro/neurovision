#include "integrations/local_feed.hpp"
#include "integrations/jpeg_image.hpp"
#include "integrations/json_text.hpp"

#include <sddl.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <string>
#include <sstream>
#include <type_traits>

namespace neurovision {
namespace {

constexpr FeedMapping names(FeedKind kind) { return feed_mapping(kind); }
constexpr std::uint32_t magic = 0x3146564E;  // NVF1

struct Header {
    std::uint32_t marker, length;
    volatile LONG active;
};
static_assert(sizeof(Header) == 12);

// Writes little-endian fields and pixel data in order into a buffer that already has room for them.
class Writer {
public:
    explicit Writer(char* target) : at_(target) {}

    template<typename Integer>
    void number(Integer value) {
        auto bytes = static_cast<std::make_unsigned_t<Integer>>(value);
        for (std::size_t i = 0; i < sizeof(Integer); ++i) {
            *at_++ = static_cast<char>(bytes & 0xff);
            bytes >>= 8;
        }
    }

    void pixels(const std::vector<std::uint8_t>& rgb) {
        if (!rgb.empty()) {
            std::memcpy(at_, rgb.data(), rgb.size());
            at_ += rgb.size();
        }
    }

private:
    char* at_;
};

// Reads the little-endian fields that a client wrote, in order.
class Reader {
public:
    explicit Reader(std::string_view source) : at_(source.data()) {}

    template<typename Integer>
    Integer number() {
        std::make_unsigned_t<Integer> bytes = 0;
        for (std::size_t i = 0; i < sizeof(Integer); ++i) {
            bytes |= static_cast<std::make_unsigned_t<Integer>>(static_cast<unsigned char>(*at_++)) << (8 * i);
        }
        return static_cast<Integer>(bytes);
    }

private:
    const char* at_;
};

constexpr std::size_t frame_header_size = 8 + 8 + 2 + 2 + 2;
constexpr std::size_t detail_header_size = 8 + 8 + 8 + 4 + 4 + 2 + 2 + 2 + 1;
constexpr std::size_t focus_request_size = 8 + 4 * 4 + 2;           // id, region, longest edge.
// id, time, region, image size, rotation, source size, source rectangle on the desktop, source window.
constexpr std::size_t focus_header_size = 8 + 8 + 4 * 4 + 2 * 5 + 4 * 4 + 8;
constexpr std::size_t memory_header_size = 8 + 4;                     // session, keyframe count.
constexpr std::size_t audio_header_size = 8 + 4 + 4 + 8 + 8;          // session, rate, capacity, written, origin.
constexpr std::uint32_t audio_sample_rate = 16000;
constexpr std::size_t keyframe_header_size = 8 + 8 + 2 + 2 + 2 + 4;    // sequence, time, size, rotation, length.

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

const char* source_kind_name(SourceKind kind) {
    switch (kind) {
    case SourceKind::video_file: return "video_file";
    case SourceKind::window: return "window";
    case SourceKind::region: return "region";
    case SourceKind::camera: return "camera";
    case SourceKind::monitor: break;
    }
    return "monitor";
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
    const auto data_name = std::wstring(mapping.name) + suffix_;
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
    publish(payload.size(), [&](char* target) {
        if (!payload.empty()) {
            std::memcpy(target, payload.data(), payload.size());
        }
    });
}

bool LocalFeed::publish(std::size_t size, const std::function<void(char*)>& write) {
    if (!enabled() || size > names(kind_).size - sizeof(Header)) {
        return false;
    }
    // A new image follows within 70 ms, so a busy reader only costs one visual frame. The event snapshot is
    // republished only when it changes, so it waits briefly instead of leaving readers a stale state. A focus
    // answer is waited for by a client, so it waits longest.
    const DWORD patience = kind_ == FeedKind::visual ? 0 :
                           kind_ == FeedKind::detail ? 15 :
                           kind_ == FeedKind::focus ? 60 : 20;
    const auto locked = WaitForSingleObject(mutex_, patience);
    if (locked != WAIT_OBJECT_0 && locked != WAIT_ABANDONED) {
        return false;
    }
    auto& header = *static_cast<Header*>(view_);
    header.marker = magic;
    header.length = static_cast<std::uint32_t>(size);
    write(static_cast<char*>(view_) + sizeof(Header));
    InterlockedExchange(&header.active, 1);
    ReleaseMutex(mutex_);
    return true;
}

void AudioFeed::begin(std::uint64_t session_id, Milliseconds origin) {
    session_id_ = session_id;
    origin_ = origin;
    written_ = 0;
    pending_.clear();
    write({});
}

void AudioFeed::write(std::span<const std::int16_t> samples) {
    if (!enabled()) {
        return;
    }
    pending_.insert(pending_.end(), samples.begin(), samples.end());
    if (pending_.size() > capacity) {
        // Only the newest minute fits; the rest counts as written so later samples keep their time.
        written_ += pending_.size() - capacity;
        pending_.erase(pending_.begin(), pending_.end() - capacity);
    }
    const bool published = feed_.publish(audio_header_size + capacity * sizeof(std::int16_t), [&](char* target) {
        auto* ring = target + audio_header_size;
        std::size_t position = written_ % capacity;
        for (std::size_t done = 0; done < pending_.size();) {
            const auto count = std::min<std::size_t>(pending_.size() - done, capacity - position);
            std::memcpy(ring + position * sizeof(std::int16_t), pending_.data() + done, count * sizeof(std::int16_t));
            done += count;
            position = (position + count) % capacity;
        }
        written_ += pending_.size();
        Writer header(target);
        header.number(session_id_);
        header.number(static_cast<std::uint32_t>(audio_sample_rate));
        header.number(capacity);
        header.number(written_);
        header.number(origin_);
    });
    if (published) {
        pending_.clear();
    }
}

std::optional<std::string> LocalFeed::read() const {
    if (!enabled()) {
        return std::nullopt;
    }
    const auto locked = WaitForSingleObject(mutex_, 0);
    if (locked != WAIT_OBJECT_0 && locked != WAIT_ABANDONED) {
        return std::nullopt;
    }
    std::optional<std::string> payload;
    const auto& header = *static_cast<const Header*>(view_);
    // An abandoned lock means the writer stopped midway, so its payload may be incomplete.
    if (locked == WAIT_OBJECT_0 && header.marker == magic && header.active == 1 &&
        header.length <= names(kind_).size - sizeof(Header)) {
        payload.emplace(static_cast<const char*>(view_) + sizeof(Header), header.length);
    }
    ReleaseMutex(mutex_);
    return payload;
}

bool FocusChannel::enable() {
    const std::lock_guard guard(lock_);
    if (!requests_.enable()) {
        return false;
    }
    if (!images_.enable()) {
        requests_.disable();
        return false;
    }
    last_request_ = 0;  // A new request feed starts counting again.
    return true;
}

void FocusChannel::disable() {
    const std::lock_guard guard(lock_);
    requests_.disable();
    images_.disable();
}

bool FocusChannel::enabled() const {
    const std::lock_guard guard(lock_);
    return images_.enabled();
}

std::optional<FocusRequest> FocusChannel::next() {
    const std::lock_guard guard(lock_);
    const auto payload = requests_.read();
    if (!payload || payload->size() != focus_request_size) {
        return std::nullopt;
    }
    Reader fields(*payload);
    FocusRequest request;
    request.id = fields.number<std::uint64_t>();
    request.region.left = fields.number<std::int32_t>();
    request.region.top = fields.number<std::int32_t>();
    request.region.right = fields.number<std::int32_t>();
    request.region.bottom = fields.number<std::int32_t>();
    request.max_edge = fields.number<std::uint16_t>();
    if (request.id <= last_request_) {
        return std::nullopt;
    }
    last_request_ = request.id;
    return request;
}

void FocusChannel::answer(const FocusRequest& request, const FocusReply& reply) {
    const std::lock_guard guard(lock_);
    const auto& image = reply.image;
    const auto& region = reply.region;
    const auto& screen = reply.place.screen;
    images_.publish(focus_header_size + image.rgb.size(), [&](char* target) {
        Writer payload(target);
        payload.number(request.id);
        payload.number(image.time);
        for (const auto edge : {region.left, region.top, region.right, region.bottom}) {
            payload.number(static_cast<std::int32_t>(edge));
        }
        payload.number(static_cast<std::uint16_t>(image.width));
        payload.number(static_cast<std::uint16_t>(image.height));
        payload.number(static_cast<std::uint16_t>(image.rotation));
        payload.number(static_cast<std::uint16_t>(reply.source_width));
        payload.number(static_cast<std::uint16_t>(reply.source_height));
        for (const auto edge : {screen.left, screen.top, screen.right, screen.bottom}) {
            payload.number(static_cast<std::int32_t>(edge));
        }
        payload.number(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(reply.place.window)));
        payload.pixels(image.rgb);
    });
}

FocusPort FocusChannel::port() {
    return {[this] { return next(); },
            [this](const FocusRequest& request, const FocusReply& reply) { answer(request, reply); }};
}

bool MemoryFeed::enable() {
    if (!feed_.enable()) {
        return false;
    }
    publish();
    return true;
}

void MemoryFeed::disable() {
    feed_.disable();
    kept_.clear();
    bytes_ = 0;
}

void MemoryFeed::begin(std::uint64_t session_id) {
    session_id_ = session_id;
    sequence_ = 0;
    kept_.clear();
    bytes_ = 0;
    publish();
}

void MemoryFeed::remember(const VisualFrame& image) {
    if (!enabled()) {
        return;
    }
    auto jpeg = encode_jpeg(image);
    const auto size = keyframe_header_size + jpeg.size();
    const auto capacity = names(FeedKind::memory).size - sizeof(Header) - memory_header_size;
    if (jpeg.empty() || size > capacity) {
        return;
    }
    while (!kept_.empty() && bytes_ + size > capacity) {
        bytes_ -= keyframe_header_size + kept_.front().jpeg.size();
        kept_.pop_front();
    }
    kept_.push_back({++sequence_, VisualFrame{image.time, image.width, image.height, image.rotation, {}}, std::move(jpeg)});
    bytes_ += size;
    publish();
}

void MemoryFeed::publish() {
    if (!enabled()) {
        return;
    }
    feed_.publish(memory_header_size + bytes_, [&](char* target) {
        Writer payload(target);
        payload.number(session_id_);
        payload.number(static_cast<std::uint32_t>(kept_.size()));
        for (const auto& stored : kept_) {
            payload.number(stored.sequence);
            payload.number(stored.shape.time);
            payload.number(static_cast<std::uint16_t>(stored.shape.width));
            payload.number(static_cast<std::uint16_t>(stored.shape.height));
            payload.number(static_cast<std::uint16_t>(stored.shape.rotation));
            payload.number(static_cast<std::uint32_t>(stored.jpeg.size()));
            payload.pixels(stored.jpeg);
        }
    });
}

bool VisualFeed::enable() {
    if (!feed_.enable()) {
        return false;
    }
    if ((details_ && !detail_.enable()) || (focus_wanted_ && (!focus_.enable() || !memory_.enable()))) {
        disable();
        return false;
    }
    publish();
    return true;
}

void VisualFeed::disable() {
    feed_.disable();
    detail_.disable();
    focus_.disable();
    memory_.disable();
    frames_.clear();
    detail_frames_.clear();
}

void VisualFeed::begin(std::uint64_t session_id) {
    session_id_ = session_id;
    sequence_ = 0;
    detail_sequence_ = 0;
    live_ = true;
    memory_.begin(session_id);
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
    if (!enabled() || frame.width <= 0 || frame.width > visual_frame_max_width || frame.height <= 0 ||
        frame.height > visual_frame_max_height ||
        frame.rgb.size() != static_cast<std::size_t>(frame.width * frame.height * 3)) {
        return;
    }
    if (frames_.size() == shared_frame_limit) {
        frames_.pop_front();
    }
    frames_.push_back({++sequence_, std::move(frame)});
    publish();
}

void VisualFeed::push_detail(const VisualDetail& focus) {
    if (!detail_.enabled() || !live_) return;
    if (detail_frames_.size() == shared_detail_limit) {
        detail_frames_.pop_front();
    }
    detail_frames_.push_back({++detail_sequence_, focus});
    publish_details();
}

void VisualFeed::publish_details() {
    if (!detail_.enabled()) return;
    std::size_t length = 12;
    for (const auto& stored : detail_frames_) {
        length += detail_header_size + stored.detail.before.rgb.size() + stored.detail.after.rgb.size();
    }
    detail_.publish(length, [&](char* target) {
        Writer payload(target);
        payload.number(session_id_);
        payload.number(static_cast<std::uint32_t>(detail_frames_.size()));
        for (const auto& stored : detail_frames_) {
            const auto& focus = stored.detail;
            const auto& before = focus.before;
            const auto& after = focus.after;
            payload.number(stored.sequence);
            payload.number(before.time);
            payload.number(after.time);
            payload.number(static_cast<std::uint32_t>(focus.region.left));
            payload.number(static_cast<std::uint32_t>(focus.region.top));
            payload.number(static_cast<std::uint16_t>(after.width));
            payload.number(static_cast<std::uint16_t>(after.height));
            payload.number(static_cast<std::uint16_t>(after.rotation));
            payload.number(static_cast<std::uint8_t>(focus.brief));
            payload.pixels(before.rgb);
            payload.pixels(after.rgb);
        }
    });
}

void VisualFeed::publish() {
    if (!enabled()) {
        return;
    }
    std::size_t length = 16;
    for (const auto& stored : frames_) {
        length += frame_header_size + stored.frame.rgb.size();
    }
    feed_.publish(length, [&](char* target) {
        Writer payload(target);
        payload.number(session_id_);
        payload.number(static_cast<std::uint32_t>(frames_.size()));
        payload.number(static_cast<std::uint32_t>(live_));
        for (const auto& stored : frames_) {
            const auto& frame = stored.frame;
            payload.number(stored.sequence);
            payload.number(frame.time);
            payload.number(static_cast<std::uint16_t>(frame.width));
            payload.number(static_cast<std::uint16_t>(frame.height));
            payload.number(static_cast<std::uint16_t>(frame.rotation));
            payload.pixels(frame.rgb);
        }
    });
}

std::string feed_snapshot(std::string_view state, std::uint64_t session_id, Milliseconds time,
                          const std::optional<SourceInfo>& source, const SessionStats& stats,
                          const std::optional<ReaderStatus>& reader, std::span<const Event> events,
                          const MemoryReport& report, HearingState hearing, std::span<const Speech> speech) {
    std::ostringstream output;
    output << "{\"schema_version\":1,\"available\":true,\"state\":\"" << state << "\",\"session_id\":" << session_id
           << ",\"session_time_ms\":" << time << ",\"frames_processed\":" << stats.frames
           << ",\"frames_coalesced\":" << stats.coalesced << ",\"source\":";
    if (source) {
        output << "{\"width\":" << source->width << ",\"height\":" << source->height
               << ",\"dxgi_rotation\":" << source->rotation << ",\"kind\":\""
               << source_kind_name(source->kind)
               << "\",\"duration_ms\":" << source->duration << ",\"screen\":";
        const auto& screen = source->place.screen;
        if (screen.right > screen.left && screen.bottom > screen.top) {
            rectangle(output, Rect{screen.left, screen.top, screen.right, screen.bottom});
        } else {
            output << "null";
        }
        output << ",\"window\":";
        if (source->place.window) {
            output << reinterpret_cast<std::uintptr_t>(source->place.window);
        } else {
            output << "null";
        }
        output << '}';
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
    output << "],\"hearing\":\"" << hearing_state_name(hearing) << "\",\"speech\":[";
    comma = false;
    for (const auto& words : speech.last(std::min<std::size_t>(speech.size(), 40))) {
        output << (comma ? "," : "") << "{\"speech_id\":" << words.id << ",\"start_ms\":" << words.start
               << ",\"end_ms\":" << words.end << ",\"language\":";
        write_json_text(output, words.language);
        output << ",\"text\":";
        write_json_text(output, std::wstring_view(words.text).substr(0, 600));
        output << '}';
        comma = true;
    }
    const bool truncated = events.size() > 100 || evidence.size() > 64 || sequences.size() > 8 || marks.size() > 32 ||
                           scenes.size() > 32 || speech.size() > 40;
    output << "],\"truncated\":" << (truncated ? "true" : "false") << '}';
    return output.str();
}

}  // namespace neurovision
