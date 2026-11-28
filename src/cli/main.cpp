#include "session/session.hpp"
#include "capture/camera_capture.hpp"
#include "vision/temporal.hpp"
#include "integrations/json_text.hpp"
#include "integrations/local_feed.hpp"

#include <d3d11_1.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <iostream>
#include <limits>
#include <memory>
#include <mutex>
#include <string_view>

namespace {

using namespace neurovision;

std::atomic_bool stop_requested{false};
static_assert(decltype(stop_requested)::is_always_lock_free);

BOOL WINAPI stop_handler(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT) {
        stop_requested.store(true, std::memory_order_relaxed);
        return TRUE;
    }
    return FALSE;
}

// A consumer such as `| head` can close the pipe while the screen is quiet and nothing is printed.
bool output_closed() {
    static ULONGLONG next_check = 0;
    const auto now = GetTickCount64();
    if (now < next_check) {
        return false;
    }
    next_check = now + 500;
    const auto output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (output == INVALID_HANDLE_VALUE || !output || GetFileType(output) != FILE_TYPE_PIPE) {
        return false;
    }
    DWORD written = 0;
    if (WriteFile(output, "", 0, &written, nullptr)) {
        return false;
    }
    const auto error = GetLastError();
    return error == ERROR_NO_DATA || error == ERROR_BROKEN_PIPE;
}

bool should_stop() {
    if (!stop_requested.load(std::memory_order_relaxed) && output_closed()) {
        stop_requested.store(true, std::memory_order_relaxed);
    }
    return stop_requested.load(std::memory_order_relaxed);
}

const char* phase_name(Phase phase) {
    switch (phase) {
    case Phase::started: return "started";
    case Phase::updated: return "updated";
    case Phase::ended: return "ended";
    case Phase::interrupted: return "interrupted";
    }
    throw std::logic_error("Unknown event phase");
}

void print_rect(const Rect& rect) {
    std::cout << '[' << rect.left << ',' << rect.top << ',' << rect.right << ',' << rect.bottom << ']';
}

void print_update(const SessionUpdate& update, std::size_t index) {
    if (const auto* source = std::get_if<SourceInfo>(&update)) {
        std::cout << "{\"type\":\"source\",\"time_ms\":" << source->time;
        if (source->kind == SourceKind::video_file) {
            std::cout << ",\"source_kind\":\"video_file\",\"duration_ms\":" << source->duration;
        } else if (source->kind == SourceKind::monitor) {
            std::cout << ",\"monitor\":" << index;
        } else {
            const auto kind = source->kind == SourceKind::camera ? "camera" :
                              source->kind == SourceKind::window ? "window" : "region";
            std::cout << ",\"source_kind\":\"" << kind << '"';
        }
        std::cout << ",\"width\":" << source->width << ",\"height\":" << source->height
                  << ",\"dxgi_rotation\":" << source->rotation << '}';
    } else if (const auto* lost = std::get_if<Disconnected>(&update)) {
        std::cout << "{\"type\":\"source_disconnected\",\"time_ms\":" << lost->time << '}';
    } else if (const auto* event = std::get_if<Event>(&update)) {
        const auto& activity = event->activity;
        std::cout << "{\"type\":\"visual_activity\",\"phase\":\"" << phase_name(event->phase)
                  << "\",\"id\":" << activity.id << ",\"time_ms\":" << event->timestamp
                  << ",\"first_seen_ms\":" << activity.first_seen << ",\"last_seen_ms\":" << activity.last_seen
                  << ",\"observations\":" << activity.observations << ",\"first_region\":";
        print_rect(activity.first);
        std::cout << ",\"latest_region\":";
        print_rect(activity.latest);
        std::cout << '}';
    } else if (const auto* reading = std::get_if<Reading>(&update)) {
        const char* kind = "text";
        if (reading->kind == ReadingKind::notice) {
            kind = "notice";
        } else if (reading->kind == ReadingKind::possible_error) {
            kind = "possible_error";
        }
        std::cout << "{\"type\":\"reading\",\"id\":" << reading->request.id << ",\"time_ms\":"
                  << reading->request.time << ",\"kind\":\"" << kind << "\",\"region\":";
        print_rect(reading->request.region);
        std::cout << ",\"text\":";
        write_json_text(std::cout, reading->text);
        std::cout << '}';
    } else if (const auto* status = std::get_if<ReaderStatus>(&update)) {
        std::cout << "{\"type\":\"reader_status\",\"available\":" << (status->available ? "true" : "false")
                  << ",\"message\":";
        write_json_text(std::cout, status->message);
        std::cout << '}';
    } else if (const auto* camera = std::get_if<CameraMark>(&update)) {
        std::cout << "{\"type\":\"camera_mark\",";
        write_camera_mark(std::cout, *camera);
        std::cout << '}';
    } else if (const auto* scene = std::get_if<SceneMark>(&update)) {
        std::cout << "{\"type\":\"scene_mark\",";
        write_scene_mark(std::cout, *scene);
        std::cout << '}';
    } else if (const auto* stats = std::get_if<SessionStats>(&update); stats && stats->done) {
        std::cout << "{\"type\":\"session_end\",\"time_ms\":" << stats->time
                  << ",\"frames_processed\":" << stats->frames << ",\"frames_coalesced\":" << stats->coalesced
                  << ",\"retained_events\":" << stats->retained << '}';
    } else {
        return;
    }
    std::cout << '\n' << std::flush;
    if (!std::cout) {
        // Nobody reads the events any more, so observing further would only spend GPU time.
        stop_requested.store(true, std::memory_order_relaxed);
    }
}

int list_monitors() {
    const auto available = monitors();
    for (std::size_t index = 0; index < available.size(); ++index) {
        const auto& monitor = available[index];
        DXGI_ADAPTER_DESC1 adapter{};
        check(monitor.adapter->GetDesc1(&adapter), "Get adapter description");
        const auto& rect = monitor.description.DesktopCoordinates;
        std::wcout << index << L"  " << monitor.description.DeviceName << L"  "
                   << rect.right - rect.left << L'x' << rect.bottom - rect.top
                   << L"  " << adapter.Description << L'\n';
    }
    if (available.empty()) {
        std::cerr << "No attached monitors in this Windows session.\n";
        return 1;
    }
    return 0;
}

void open_visual_feed(VisualFeed& feed, bool share) {
    if (share) {
        if (!feed.enable()) {
            throw std::runtime_error("Unable to share the visual stream; another instance may already be sharing");
        }
        feed.begin(GetTickCount64());
    }
}

void watch(std::size_t monitor_index, Milliseconds duration, bool use_reader, bool share) {
    const auto available = monitors();
    if (monitor_index >= available.size()) {
        throw std::invalid_argument("Monitor unavailable. Run --list to find an attached monitor.");
    }
    if (!SetConsoleCtrlHandler(stop_handler, TRUE)) {
        throw std::runtime_error("Unable to install the Ctrl+C handler");
    }
    std::mutex output;
    VisualFeed feed;
    open_visual_feed(feed, share);
    observe_monitor(available[monitor_index], use_reader, duration, should_stop,
                    [&](SessionUpdate update) {
        const std::lock_guard lock(output);
        if (auto* frame = std::get_if<VisualFrame>(&update)) {
            feed.push(std::move(*frame));
        } else {
            if (std::holds_alternative<Disconnected>(update)) {
                feed.clear();
            }
            print_update(update, monitor_index);
        }
    }, [share] { return share; });
}

struct LiveOptions {
    unsigned seconds = 0;
    bool ocr = false;
    bool share = false;
};

std::wstring wide_argument(int index) {
    int count = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!arguments || index >= count) {
        throw std::runtime_error("Unable to read the command line");
    }
    return arguments.get()[index];
}

// Windows and cameras have no fixed duration in the session API, so the time limit lives in the stop check.
template <typename Observe>
void watch_live(const LiveOptions& options, Observe&& observe) {
    if (!SetConsoleCtrlHandler(stop_handler, TRUE)) {
        throw std::runtime_error("Unable to install the Ctrl+C handler");
    }
    std::mutex output;
    VisualFeed feed;
    open_visual_feed(feed, options.share);
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(options.seconds) * 1000;
    const auto stop = [&] { return should_stop() || (options.seconds && GetTickCount64() >= deadline); };
    observe(stop, [&](SessionUpdate update) {
        const std::lock_guard lock(output);
        if (auto* frame = std::get_if<VisualFrame>(&update)) {
            feed.push(std::move(*frame));
        } else {
            if (std::holds_alternative<Disconnected>(update)) {
                feed.clear();
            }
            print_update(update, 0);
        }
    }, [share = options.share] { return share; });
}

int list_windows() {
    const auto windows = capturable_windows();
    for (const auto& window : windows) {
        std::cout << "{\"title\":";
        write_json_text(std::cout, window.title);
        std::cout << ",\"process_id\":" << window.process << "}\n";
    }
    return windows.empty() ? 1 : 0;
}

int list_cameras() {
    const auto cameras = camera_devices();
    for (std::size_t index = 0; index < cameras.size(); ++index) {
        std::cout << "{\"index\":" << index << ",\"name\":";
        write_json_text(std::cout, cameras[index].name);
        std::cout << "}\n";
    }
    return cameras.empty() ? 1 : 0;
}

WindowTarget find_window(std::wstring text) {
    CharLowerBuffW(text.data(), static_cast<DWORD>(text.size()));
    for (auto& window : capturable_windows()) {
        auto title = window.title;
        CharLowerBuffW(title.data(), static_cast<DWORD>(title.size()));
        if (title.find(text) != std::wstring::npos) {
            return std::move(window);
        }
    }
    throw std::invalid_argument("No visible window title contains that text. Run --list-windows.");
}

void watch_video(bool use_reader, VideoPlayback speed, bool share) {
    int count;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> arguments(CommandLineToArgvW(GetCommandLineW(), &count), LocalFree);
    if (!arguments || count < 3) {
        throw std::runtime_error("Unable to read the video path");
    }
    if (!SetConsoleCtrlHandler(stop_handler, TRUE)) {
        throw std::runtime_error("Unable to install the Ctrl+C handler");
    }
    std::mutex output;
    VisualFeed feed;
    open_visual_feed(feed, share);
    observe_video(arguments.get()[2], use_reader, should_stop,
                  [&](SessionUpdate update) {
        const std::lock_guard lock(output);
        if (auto* frame = std::get_if<VisualFrame>(&update)) {
            feed.push(std::move(*frame));
        } else {
            print_update(update, 0);
        }
    }, speed, [share] { return share; });
}

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void self_test_memory() {
    TemporalMemory memory;
    const auto reading = [](std::uint64_t id, Milliseconds time, const wchar_t* words) {
        return Reading{{id, time, {0, 0, 100, 60}}, ReadingKind::text, words};
    };
    memory.remember(reading(4, 5480, L"Conexión restablecida"));
    memory.remember(reading(2, 4200, L"CONEXIÓN PERDIDA"));
    memory.remember(reading(1, 1000, L"Connexion rétablie"));
    memory.remember(reading(3, 4980, L"Reconectando…"));
    memory.remember(reading(6, 7350, L"Connection not restored"));
    memory.remember(reading(5, 7000, L"Perte de connexion"));
    memory.remember(reading(7, 7800, L"Reconnecting"));

    const auto report = memory.review(8000, 7200);
    expect(report.evidence.size() == 7 && report.evidence.front().request.id == 1 &&
           report.evidence.back().request.id == 7 && report.interruptions.size() == 2,
           "Temporal memory must order sightings by capture time");
    const auto& recovered = report.interruptions[0];
    expect(recovered.loss.request.id == 2 && recovered.retry && recovered.retry->request.id == 3 &&
           recovered.recovery && recovered.recovery->request.time - recovered.loss.request.time == 1280,
           "The loss, retry and recovery must be supported by their timestamped evidence");
    const auto& unresolved = report.interruptions[1];
    expect(unresolved.loss.request.id == 5 && unresolved.retry && !unresolved.recovery,
           "A negated recovery must leave the loss unresolved");
    expect(memory.review(6500, 1500).interruptions.empty(), "A recovery alone must not imply a loss");
    memory.clear();
    expect(memory.review(8000, 8000).evidence.empty(), "Starting a session must clear earlier readings");
    std::cout << "Temporal memory self-test passed.\n";
}

void self_test_feed(std::string_view identifier = {}) {
    if (!identifier.empty() && (identifier.size() != 32 || !std::ranges::all_of(identifier, [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        }))) {
        throw std::invalid_argument("Invalid test feed identifier");
    }
    const auto suffix = identifier.empty() ? std::wstring{} : L"." + std::wstring(identifier.begin(), identifier.end());
    LocalFeed feed(FeedKind::events, suffix);
    expect(feed.enable(), "Unable to open the local test feed; turn off sharing in NeuroVision before testing");
    VisualFeed visual(suffix, !suffix.empty());
    expect(visual.enable(), "Unable to open the visual test feed; turn off image sharing before testing");
    visual.begin(1);
    visual.push({2600, 2, 1, DXGI_MODE_ROTATION_IDENTITY, {255, 0, 0, 0, 255, 0}});
    visual.push({2700, 2, 1, DXGI_MODE_ROTATION_IDENTITY, {0, 255, 0, 0, 0, 255}});
    visual.push_detail(VisualDetail{{10, 20, 12, 21},
        {2600, 2, 1, DXGI_MODE_ROTATION_IDENTITY, {255, 0, 0, 0, 255, 0}},
        {2700, 2, 1, DXGI_MODE_ROTATION_IDENTITY, {0, 255, 0, 0, 0, 255}}});
    visual.push_detail(VisualDetail{{10, 20, 12, 21},
        {2700, 2, 1, DXGI_MODE_ROTATION_IDENTITY, {0, 255, 0, 0, 0, 255}},
        {2800, 2, 1, DXGI_MODE_ROTATION_IDENTITY, {255, 0, 0, 0, 255, 0}}, true});
    constexpr Rect region{64, 32, 520, 96};
    TemporalMemory memory;
    memory.remember({{1, 1000, region}, ReadingKind::notice, L"CONEXIÓN PERDIDA"});
    memory.remember({{2, 2000, region}, ReadingKind::text, L"RECONECTANDO"});
    memory.remember({{3, 4000, region}, ReadingKind::text, L"CONEXIÓN RESTABLECIDA"});
    memory.remember(CameraMark{1, 2800, 125, -20, 84, 2900});
    memory.remember(SceneMark{1, SceneKind::dark, 3200, 3850});
    const std::array events{Event{Phase::ended, 1200, Activity{1, region, region, 1000, 1100, 1000, 2}}};
    feed.publish(feed_snapshot("observing", 1, 5000, SourceInfo{0, 640, 480, DXGI_MODE_ROTATION_IDENTITY},
                               SessionStats{5000, 16, 0, 1, false}, ReaderStatus{true, L"Test"}, events,
                               memory.review(5000, 5000)));
    std::cout << "Synthetic feed ready\n" << std::flush;
    std::cin.get();
}

RegionPixels rendered_text(std::uint64_t id, const wchar_t* text, int font_size = 48, int width = 480, int height = 96) {
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits = nullptr;
    const auto dc = CreateCompatibleDC(nullptr);
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    const auto font = CreateFontW(-font_size, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                                  CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    if (!dc || !bitmap || !bits || !font) {
        throw std::runtime_error("Unable to draw the reader test image");
    }
    const auto old_bitmap = SelectObject(dc, bitmap);
    const auto old_font = SelectObject(dc, font);
    RECT area{0, 0, width, height};
    FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0, 0, 0));
    DrawTextW(dc, text, -1, &area, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    GdiFlush();
    const auto* first = static_cast<const std::uint8_t*>(bits);
    RegionPixels pixels{{id, 0, {0, 0, width, height}}, std::vector<std::uint8_t>(first, first + width * height * 4)};
    SelectObject(dc, old_font);
    SelectObject(dc, old_bitmap);
    DeleteObject(font);
    DeleteObject(bitmap);
    DeleteDC(dc);
    return pixels;
}

void self_test_reader() {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<Reading> readings;
    bool unavailable = false;
    RegionReader reader(
        [&](Reading reading) {
            const std::lock_guard guard(lock);
            readings.push_back(std::move(reading));
            changed.notify_all();
        },
        [&](bool available, std::wstring) {
            const std::lock_guard guard(lock);
            unavailable = !available;
            changed.notify_all();
        });
    for (int attempt = 0; attempt < 1000 && !reader.ready(); ++attempt) {
        {
            const std::lock_guard guard(lock);
            if (unavailable) {
                std::cout << "Windows OCR is unavailable; reader recovery self-test skipped.\n";
                return;
            }
        }
        Sleep(10);
    }
    expect(reader.ready(), "Windows OCR did not start");
    // Pixels that do not cover their region make Windows OCR reject the crop.
    expect(reader.enqueue({{1, 0, {0, 0, 64, 64}}, {}}), "The reader must accept the damaged crop");
    expect(reader.enqueue(rendered_text(2, L"WARNING 42")), "The reader must accept the valid crop");
    // Letters about seven pixels tall, which Windows OCR misses at their original size.
    expect(reader.enqueue(rendered_text(3, L"Retrying in 5s", 10, 220, 40)), "The reader must accept the small crop");
    std::unique_lock guard(lock);
    changed.wait_for(guard, std::chrono::seconds(20), [&] { return readings.size() >= 2 || unavailable; });
    expect(!unavailable && !readings.empty() && readings[0].request.id == 2,
           "One rejected crop must not stop local reading for the rest of the session");
    expect(readings.size() == 2 && readings[1].request.id == 3 && readings[1].text.find(L"Retrying") != std::wstring::npos,
           "Small text must be read through an enlarged second pass");
    std::cout << "Reader recovery and small text self-test passed.\n";
}

CameraImage test_scene(int dx, int dy, unsigned scene = 0) {
    CameraImage image;
    for (int y = 0; y < CameraImage::height; ++y) {
        for (int x = 0; x < CameraImage::width; ++x) {
            const double left = x - dx;
            const double top = y - dy;
            const double value = scene == 0 ?
                122 + 46 * std::sin(left * .18 + top * .07) + 34 * std::cos(top * .29 - left * .032) +
                37 * std::sin(left * .31 - top * .25) + 15 * std::cos((left + top) * .43) :
                114 + 64 * std::sin((left + top) * .32) + 62 * std::cos(left * .11 - top * .55);
            image.luma[y * CameraImage::width + x] = static_cast<std::uint8_t>(std::clamp(value, 0.0, 255.0));
        }
    }
    return image;
}

void self_test_camera() {
    CameraDetector detector;
    const auto stable = test_scene(0, 0);
    for (int frame = 0; frame < 5; ++frame) {
        expect(!detector.observe(frame * 33, stable), "A stationary camera must not produce a marker");
    }
    const auto shifted = test_scene(15, -7);
    const auto change = detector.observe(165, shifted);
    expect(change && change->time == 165 && change->x_per_mille == 93 && change->y_per_mille == -72 &&
               !change->return_time,
           "The abrupt coherent jump must retain its direction and onset time");
    expect(!detector.observe(198, shifted), "The same shot must not produce duplicate markers");
    const auto back = detector.observe(231, stable);
    expect(back && back->id == change->id && back->return_time == 231,
           "A rapid return updates the original camera marker");

    detector.reset();
    for (int frame = 0; frame < 20; ++frame) {
        expect(!detector.observe(frame * 40, test_scene(frame, 0)), "A gradual pan must not be marked as a jump");
    }
    expect(!detector.observe(800, test_scene(0, 0, 1)), "An unrelated shot must not be interpreted as a translation");
    for (int frame = 21; frame < 25; ++frame) {
        expect(!detector.observe(frame * 40, test_scene(0, 0, 1)), "A clean shot after a cut must remain quiet");
    }
    expect(!detector.observe(1300, test_scene(15, -7, 1)), "A gap in the input must not produce a camera marker");
    std::cout << "Camera detection self-test passed.\n";
}

void self_test_scenes() {
    CameraImage initial, brighter, black;
    initial.luma.fill(75);
    brighter.luma.fill(180);
    black.luma.fill(3);
    SceneDetector detector;
    std::vector<SceneMark> emitted;
    const auto feed = [&](Milliseconds time, const CameraImage& image, bool pan = false) {
        for (const auto& mark : detector.observe(time, image, pan)) {
            emitted.push_back(mark);
        }
    };
    for (Milliseconds time = 0; time <= 2575; time += 25) {
        const auto& frame = time == 150 ? brighter : (time < 500 ? initial : brighter);
        feed(time, frame);
    }
    expect(emitted.size() == 2 && emitted[0].kind == SceneKind::change && emitted[0].time == 500 &&
           emitted[1].kind == SceneKind::still && emitted[1].time == 500,
           "A flash must be rejected while a sustained cut and still scene retain their onset");
    for (Milliseconds time = 2600; time <= 3375; time += 25) {
        feed(time, time <= 3225 ? black : brighter);
    }
    expect(emitted.size() == 5 && emitted[2].id == emitted[1].id && emitted[2].end_time == 2600 &&
           emitted[3].kind == SceneKind::dark && emitted[3].time == 2600 &&
           emitted[4].id == emitted[3].id && emitted[4].end_time == 3250,
           "A confirmed interval must preserve its ID and close at the observed boundary");
    expect(detector.finish(3375).empty(), "Finishing must suppress unconfirmed intervals");

    emitted.clear();
    feed(0, initial);
    feed(25, brighter, true);
    feed(150, brighter);
    expect(emitted.empty(), "A matched camera shift must not also be marked as a scene change");
    std::cout << "Generic scene self-test passed.\n";
}

void self_test() {
    constexpr int width = 1921;
    constexpr int height = 1081;
    const Gpu gpu;
    TextureDelta detector(gpu);
    Perception perception;
    ComPtr<ID3D11DeviceContext1> context;
    check(gpu.context.As(&context), "Get Direct3D 11.1 context");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> target;
    check(gpu.device->CreateTexture2D(&desc, nullptr, &texture), "Create synthetic texture");
    check(gpu.device->CreateRenderTargetView(texture.Get(), nullptr, &target), "Create synthetic target");

    constexpr float background[]{0.02f, 0.04f, 0.10f, 1.0f};
    constexpr float accent[]{0.85f, 0.04f, 0.10f, 1.0f};
    const auto draw = [&](int x, bool flash, int block_width = tile_size) {
        context->ClearRenderTargetView(target.Get(), background);
        if (x >= 0) {
            const D3D11_RECT block{x, 224, x + block_width, 224 + tile_size};
            context->ClearView(target.Get(), accent, &block, 1);
        }
        if (flash) {
            const D3D11_RECT corner{width - 1, height - 1, width, height};
            context->ClearView(target.Get(), accent, &corner, 1);
        }
        return detector.scan(texture.Get());
    };
    expect(draw(-1, false).empty(), "The first frame should only establish the baseline");
    const auto first_grid = draw(320, true);
    expect(!first_grid.empty() && first_grid.back() == 1, "GPU failed to detect the one-pixel flash");
    const auto started = perception.observe(16, width, height, first_grid);
    expect(started.size() == 2 && started[0].phase == Phase::started && started[1].phase == Phase::started,
           "The moving block and flash should start separate events");
    const auto moving_id = started[0].activity.id;
    const auto flash_id = started[1].activity.id;
    perception.observe(32, width, height, draw(352, false));
    perception.observe(80, width, height, draw(384, false));
    const auto moved = perception.observe(144, width, height, draw(416, false));
    expect(moved.size() == 1 && moved[0].phase == Phase::updated && moved[0].activity.id == moving_id &&
               moved[0].activity.latest.left > moved[0].activity.first.left,
           "Moving region lost its identity");
    perception.observe(160, width, height, draw(-1, false));
    const auto still = draw(-1, false);
    expect(std::ranges::all_of(still, [](std::uint32_t count) { return count == 0; }),
           "Unchanged pixels must not produce activity");
    expect(perception.observe(192, width, height, still).empty(), "Static scene emitted an event");

    const auto flash_ended = perception.expire(300);
    expect(flash_ended.size() == 1 && flash_ended[0].phase == Phase::ended &&
               flash_ended[0].activity.id == flash_id && flash_ended[0].activity.first_seen == 16 &&
               flash_ended[0].activity.last_seen == 32,
           "The flash was forgotten or associated with the moving block");
    const auto movement_ended = perception.expire(420);
    expect(movement_ended.size() == 1 && movement_ended[0].phase == Phase::ended &&
               movement_ended[0].activity.id == moving_id && movement_ended[0].activity.observations == 5 &&
               perception.history().size() == 2,
           "The completed movement and flash must remain in memory");
    Perception slow_movement;
    for (int step = 0; step < 20; ++step) {
        slow_movement.observe(step * 24, width, height, draw(280 + step * 9, false, 46));
    }
    slow_movement.observe(20 * 24, width, height, draw(-1, false));
    const auto slow_ended = slow_movement.expire(750);
    expect(slow_ended.size() == 1 && slow_movement.history().size() == 1 &&
               slow_ended[0].activity.observations == 21 &&
               slow_ended[0].activity.latest.left - slow_ended[0].activity.first.left >= 150,
           "The changing edges of slow motion should remain in one region");
    DetailSampler detail(gpu);
    draw(-1, false);
    detail.observe(detector, draw(-1, true), 0, 100, DXGI_MODE_ROTATION_IDENTITY);
    expect(!detail.settle(detector, 600), "A one-pixel flash must not open the detail feed");
    draw(-1, false);
    detail.observe(detector, draw(640, false), 601, 650, DXGI_MODE_ROTATION_IDENTITY);
    expect(!detail.settle(detector, 800), "Visual detail must wait for the change to settle");
    const auto zoom = detail.settle(detector, 1100);
    expect(zoom && zoom->before.time == 601 && zoom->after.time == 1100,
           "The detail feed must retain the earlier texture and the settled change");
    const auto pixel = ((230 - zoom->region.top) * zoom->after.width + 650 - zoom->region.left) * 3;
    expect(zoom->before.rgb.at(pixel) < 15 && zoom->after.rgb.at(pixel) > 190,
           "Visual detail must read the changed pixels at their original scale and preserve RGB order");
    draw(-1, false);
    expect(!detail.observe(detector, draw(640, false), 1150, 1200, DXGI_MODE_ROTATION_IDENTITY),
           "A newly visible detail must start collecting evidence");
    const auto brief = detail.observe(detector, draw(-1, false), 1200, 1440, DXGI_MODE_ROTATION_IDENTITY);
    expect(brief && brief->brief && brief->after.time == 1200 && brief->after.rgb.at(pixel) > 190,
           "A short-lived detail must retain the old GPU texture when the region is replaced");
    expect(detail.settle(detector, 1900).has_value(),
           "A settled replacement must remain eligible after the brief detail");
    draw(640, true);
    TextureSlice crop(gpu);
    const auto scoped_texture = crop.copy(texture.Get(), RECT{620, 212, 684, 268});
    TextureDelta cropped(gpu);
    cropped.scan(scoped_texture.Get());
    VisualSampler sampler(gpu);
    const auto scoped_frame = sampler.sample(cropped, 2000, DXGI_MODE_ROTATION_IDENTITY);
    const auto scoped_index = (18 * scoped_frame.width + 30) * 3;
    expect(scoped_frame.width == 64 && scoped_frame.height == 56 && scoped_frame.rgb[0] < 15 &&
           scoped_frame.rgb[scoped_index] > 190, "A capture zone must contain only the selected GPU rectangle");
    bool rejected = false;
    try {
        crop.copy(texture.Get(), RECT{-1, 0, 64, 64});
    } catch (const GraphicsError&) {
        rejected = true;
    }
    expect(rejected, "An invalid zone must be rejected before any GPU copy");

    // A 4K source reduced ten times: one-pixel lines every ten pixels must stay visible as a faint tone
    // instead of vanishing between samples.
    D3D11_TEXTURE2D_DESC wide = desc;
    wide.Width = 3840;
    wide.Height = 2160;
    ComPtr<ID3D11Texture2D> lines;
    ComPtr<ID3D11RenderTargetView> lines_target;
    check(gpu.device->CreateTexture2D(&wide, nullptr, &lines), "Create line texture");
    check(gpu.device->CreateRenderTargetView(lines.Get(), nullptr, &lines_target), "Create line target");
    constexpr float black[]{0.0f, 0.0f, 0.0f, 1.0f};
    constexpr float white[]{1.0f, 1.0f, 1.0f, 1.0f};
    context->ClearRenderTargetView(lines_target.Get(), black);
    std::vector<D3D11_RECT> columns;
    for (int x = 0; x < 3840; x += 10) {
        columns.push_back({x, 0, x + 1, 2160});
    }
    context->ClearView(lines_target.Get(), white, columns.data(), static_cast<UINT>(columns.size()));
    TextureDelta wide_source(gpu);
    wide_source.scan(lines.Get());
    const auto reduced = sampler.sample(wide_source, 3000, DXGI_MODE_ROTATION_IDENTITY);
    expect(reduced.width == 384 && reduced.height == 216 &&
               std::ranges::all_of(reduced.rgb, [](std::uint8_t value) { return value >= 15 && value <= 40; }),
           "Reducing a large source must average every pixel it covers");
    std::cout << "GPU self-test passed: brief flash, fast and slow motion, quiet scene, event memory and native detail.\n";
}

unsigned number(std::string_view value) {
    unsigned result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size()) {
        throw std::invalid_argument("Expected a non-negative integer");
    }
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const std::string_view mode = argc > 1 ? argv[1] : "--help";
        if (mode == "--list" && argc == 2) {
            return list_monitors();
        }
        if (mode == "--self-test" && argc == 2) {
            self_test();
            return 0;
        }
        if (mode == "--self-test-memory" && argc == 2) {
            self_test_memory();
            return 0;
        }
        if (mode == "--self-test-feed" && (argc == 2 || argc == 3)) {
            self_test_feed(argc == 3 ? std::string_view(argv[2]) : std::string_view{});
            return 0;
        }
        if (mode == "--self-test-camera" && argc == 2) {
            self_test_camera();
            return 0;
        }
        if (mode == "--self-test-scenes" && argc == 2) {
            self_test_scenes();
            return 0;
        }
        if (mode == "--self-test-reader" && argc == 2) {
            self_test_reader();
            return 0;
        }
        if (mode == "--video" && argc >= 3) {
            bool use_reader = false;
            bool share = false;
            auto speed = VideoPlayback::real_time;
            for (int index = 3; index < argc; ++index) {
                const std::string_view flag = argv[index];
                if (flag == "--ocr" && !use_reader) {
                    use_reader = true;
                } else if (flag == "--share-visual" && !share) {
                    share = true;
                } else if (flag == "--fast" && speed == VideoPlayback::real_time) {
                    speed = VideoPlayback::as_fast_as_possible;
                } else {
                    throw std::invalid_argument("Unexpected video option; use --help");
                }
            }
            watch_video(use_reader, speed, share);
            return 0;
        }
        const auto live_options = [&] {
            LiveOptions options;
            for (int index = 3; index < argc; ++index) {
                const std::string_view option = argv[index];
                if (option == "--ocr" && !options.ocr) {
                    options.ocr = true;
                } else if (option == "--share-visual" && !options.share) {
                    options.share = true;
                } else if (option == "--seconds" && !options.seconds && index + 1 < argc) {
                    options.seconds = number(argv[++index]);
                    if (!options.seconds) {
                        throw std::invalid_argument("--seconds must be positive");
                    }
                } else {
                    throw std::invalid_argument("Unexpected option; use --help");
                }
            }
            return options;
        };
        if (mode == "--list-windows" && argc == 2) {
            return list_windows();
        }
        if (mode == "--list-cameras" && argc == 2) {
            return list_cameras();
        }
        if (mode == "--monitor" && argc >= 3) {
            const auto options = live_options();
            const auto duration = options.seconds ? static_cast<Milliseconds>(options.seconds) * 1000
                                                  : std::numeric_limits<Milliseconds>::max();
            watch(number(argv[2]), duration, options.ocr, options.share);
            return 0;
        }
        if (mode == "--window" && argc >= 3) {
            const auto options = live_options();
            const ScopedTarget target{find_window(wide_argument(2))};
            watch_live(options, [&](const auto& stop, const auto& sink, const auto& share) {
                observe_scoped(target, options.ocr, stop, sink, share);
            });
            return 0;
        }
        if (mode == "--camera" && argc >= 3) {
            const auto options = live_options();
            const auto cameras = camera_devices();
            const auto index = number(argv[2]);
            if (index >= cameras.size()) {
                throw std::invalid_argument("Camera unavailable. Run --list-cameras to find a camera.");
            }
            watch_live(options, [&](const auto& stop, const auto& sink, const auto& share) {
                observe_camera(cameras[index], options.ocr, stop, sink, share);
            });
            return 0;
        }
        std::cout << "Usage: neurovision --list | --list-windows | --list-cameras\n"
                     "       --monitor INDEX | --window TITLE_TEXT | --camera INDEX  [--seconds N] [--ocr] [--share-visual]\n"
                     "       --video PATH [--ocr] [--fast] [--share-visual]\n";
        return mode == "--help" ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << "NeuroVision: " << error.what() << '\n';
        return 1;
    }
}
