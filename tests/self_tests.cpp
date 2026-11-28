// Self-tests for the capture and vision core. They run under CTest and are kept out of the shipped CLI.
#include "session/session.hpp"
#include "audio/system_audio.hpp"
#include "vision/keyframes.hpp"
#include "vision/temporal.hpp"
#include "integrations/json_text.hpp"
#include "integrations/local_feed.hpp"
#include "integrations/ui_structure.hpp"

#include <d3d11_1.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace neurovision;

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

RegionPixels rendered_text(std::uint64_t id, const wchar_t* text, int font_size = 48, int width = 480, int height = 96);

// The synthetic source behind the test feed's focus answers: 640 × 480 pixels whose red and green values are
// the column and row, so a client can check which pixels it received, with a banner of text for reading.
// Its place on the desktop is far outside any monitor, so the mouse pointer is never inside it.
constexpr int synthetic_width = 640, synthetic_height = 480;
constexpr Rect synthetic_banner{80, 400, 560, 480};
constexpr RECT synthetic_screen{-90000, -90000, -90000 + synthetic_width, -90000 + synthetic_height};

std::array<std::uint8_t, 3> synthetic_pixel(const RegionPixels& banner, int x, int y, bool flipped) {
    const auto& area = synthetic_banner;
    if (x >= area.left && x < area.right && y >= area.top && y < area.bottom) {
        const auto* bgra = banner.bgra.data() +
                           (static_cast<std::size_t>(y - area.top) * (area.right - area.left) + (x - area.left)) * 4;
        return {bgra[2], bgra[1], bgra[0]};
    }
    return {static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(flipped ? 255 : 128)};
}

VisualFrame solid_frame(Milliseconds time, int width, int height, std::uint8_t value) {
    return {time, width, height, DXGI_MODE_ROTATION_IDENTITY,
            std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 3, value)};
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
    visual.remember(Keyframe{solid_frame(1000, 64, 36, 40)});
    visual.remember(Keyframe{solid_frame(3000, 64, 36, 200)});
    constexpr Rect region{64, 32, 520, 96};
    TemporalMemory memory;
    memory.remember({{1, 1000, region}, ReadingKind::notice, L"CONEXIÓN PERDIDA"});
    memory.remember({{2, 2000, region}, ReadingKind::text, L"RECONECTANDO"});
    memory.remember({{3, 4000, region}, ReadingKind::text, L"CONEXIÓN RESTABLECIDA"});
    memory.remember(CameraMark{1, 2800, 125, -20, 84, 2900});
    memory.remember(SceneMark{1, SceneKind::dark, 3200, 3850});
    const std::array events{Event{Phase::ended, 1200, Activity{1, region, region, 1000, 1100, 1000, 2}}};
    // An audio ring that has wrapped: sample N holds N % 1000, so a reader can check order and position.
    AudioFeed audio(suffix);
    expect(audio.enable(), "Unable to open the audio test feed");
    audio.begin(1, 2000);
    std::vector<std::int16_t> samples(AudioFeed::capacity + 500);
    for (std::size_t index = 0; index < samples.size(); ++index) {
        samples[index] = static_cast<std::int16_t>(index % 1000);
    }
    audio.write(std::span(samples).first(AudioFeed::capacity));
    audio.write(std::span(samples).subspan(AudioFeed::capacity));
    const std::array heard{Speech{0, 4100, 4900, L"es", L"La descarga ha terminado"}};
    const SourcePlace place{synthetic_screen};
    feed.publish(feed_snapshot("observing", 1, 5000,
                               SourceInfo{0, synthetic_width, synthetic_height, DXGI_MODE_ROTATION_IDENTITY,
                                          SourceKind::monitor, 0, place},
                               SessionStats{5000, 16, 0, 1, false}, ReaderStatus{true, L"Test"}, events,
                               memory.review(5000, 5000), HearingState::listening, heard));
    std::cout << "Synthetic feed ready\n" << std::flush;

    // Until an empty line, answer focus requests from the synthetic source. Each "flip" line switches the
    // blue channel of its gradient, which lets the client watch a region change.
    std::atomic_bool done{false};
    std::atomic_bool flipped{false};
    std::thread input([&] {
        std::string line;
        while (std::getline(std::cin, line) && !line.empty()) {
            if (line == "flip") flipped = !flipped;
        }
        done = true;
    });
    const auto& banner_area = synthetic_banner;
    const auto banner = rendered_text(0, L"NEUROVISION 42", 40, banner_area.right - banner_area.left,
                                      banner_area.bottom - banner_area.top);
    while (!done) {
        if (const auto request = visual.focus().next()) {
            FocusReply reply{Rect{0, 0, synthetic_width, synthetic_height}, VisualFrame{5000, 0, 0, DXGI_MODE_ROTATION_IDENTITY, {}},
                             synthetic_width, synthetic_height, place};
            if (const auto area = focus_area(request->region, request->max_edge, synthetic_width, synthetic_height)) {
                const auto& covered = area->region;
                auto& image = reply.image;
                reply.region = covered;
                image.width = area->width;
                image.height = area->height;
                image.rgb.resize(static_cast<std::size_t>(area->width) * area->height * 3);
                for (int y = 0; y < area->height; ++y) {
                    for (int x = 0; x < area->width; ++x) {
                        const auto pixel = synthetic_pixel(banner,
                            covered.left + x * (covered.right - covered.left) / area->width,
                            covered.top + y * (covered.bottom - covered.top) / area->height, flipped);
                        std::ranges::copy(pixel, image.rgb.begin() + (static_cast<std::ptrdiff_t>(y) * area->width + x) * 3);
                    }
                }
            }
            visual.focus().answer(*request, reply);
        }
        Sleep(5);
    }
    input.join();
}

RegionPixels rendered_text(std::uint64_t id, const wchar_t* text, int font_size, int width, int height) {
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

    // A focus at its native size copies the pixels exactly; a larger one is reduced within the focus limits.
    AreaSampler focus(gpu);
    const auto native = focus_area(Rect{100, 0, 140, 8}, focus_max_edge, 3840, 2160);
    expect(native && native->width == 40 && native->height == 8, "A small focus must keep its native size");
    const auto close_up = focus.sample(wide_source.latest_view(), native->region, native->width, native->height, 3100,
                                       DXGI_MODE_ROTATION_IDENTITY);
    bool exact = true;
    for (int y = 0; y < native->height; ++y) {
        for (int x = 0; x < native->width; ++x) {
            exact &= close_up.rgb[(y * native->width + x) * 3] == ((100 + x) % 10 == 0 ? 255 : 0);
        }
    }
    expect(exact, "A native focus must copy every source pixel exactly");
    const auto whole = focus_area(Rect{}, focus_max_edge, 3840, 2160);
    expect(whole && whole->region == Rect{0, 0, 3840, 2160} && whole->width == 1920 && whole->height == 1080,
           "An empty focus must cover the whole source within the focus limits");
    const auto overview = focus.sample(wide_source.latest_view(), whole->region, whole->width, whole->height, 3200,
                                       DXGI_MODE_ROTATION_IDENTITY);
    expect(overview.rgb[0] >= 120 && overview.rgb[0] <= 135 && overview.rgb[3] < 5,
           "Halving a source must average both pixels under each output pixel");
    const auto edge = focus_area(Rect{3800, 2100, 4000, 2300}, focus_max_edge, 3840, 2160);
    expect(edge && edge->region == Rect{3800, 2100, 3840, 2160} && edge->width == 40 && edge->height == 60,
           "A focus crossing the border must be clamped to the source");
    expect(!focus_area(Rect{4000, 0, 4100, 10}, focus_max_edge, 3840, 2160), "A focus outside the source has no area");
    const auto square = focus_area(Rect{0, 0, 2000, 2000}, focus_max_edge, 3840, 2160);
    expect(square && square->width == square->height && square->width * square->height <= focus_max_pixels &&
               square->width > 1400, "A large square focus must respect the pixel limit");
    const auto capped = focus_area(Rect{0, 0, 1000, 500}, 256, 3840, 2160);
    expect(capped && capped->width == 256 && capped->height == 128, "A focus must respect the requested longest edge");
    std::cout << "GPU self-test passed: brief flash, fast and slow motion, quiet scene, event memory and native detail.\n";
}

// A window with a named button and a password field, run on its own thread so UI Automation can query it
// without waiting on this one.
void self_test_structure() {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    std::atomic<HWND> created{nullptr};
    std::thread owner([&] {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW type{};
        type.lpfnWndProc = DefWindowProcW;
        type.hInstance = instance;
        type.lpszClassName = L"NeuroVisionStructureTest";
        RegisterClassW(&type);
        const auto window = CreateWindowExW(WS_EX_NOACTIVATE, type.lpszClassName, L"NeuroVision structure test",
                                            WS_OVERLAPPEDWINDOW | WS_VISIBLE, 120, 120, 420, 220, nullptr, nullptr, instance, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Start the test", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 20, 20, 180, 40, window,
                        nullptr, instance, nullptr);
        CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"hunter2", WS_CHILD | WS_VISIBLE | ES_PASSWORD, 20, 80, 180, 30,
                        window, nullptr, instance, nullptr);
        created = window;
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        DestroyWindow(window);
    });
    while (!created) {
        Sleep(10);
    }
    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    UiQuery query;
    query.window = created;
    GetWindowRect(created, &query.area);
    const auto windows = describe_ui(query);
    PostThreadMessageW(GetThreadId(owner.native_handle()), WM_QUIT, 0, 0);
    owner.join();
    if (SUCCEEDED(apartment)) {
        CoUninitialize();
    }
    expect(windows.size() == 1 && windows[0].title == L"NeuroVision structure test", "The window must be described");
    const auto& elements = windows[0].elements;
    const auto button = std::ranges::find_if(elements, [](const UiElement& element) {
        return element.role == L"button" && element.name == L"Start the test";
    });
    expect(button != elements.end() && button->bounds.right - button->bounds.left >= 150,
           "UI Automation must report the named button with its size");
    expect(std::ranges::none_of(elements, [](const UiElement& element) { return element.value.find(L"hunter2") != std::wstring::npos; }),
           "A password field must never report its value");
    std::cout << "Window structure self-test passed.\n";
}

// Prints the loudness of the system audio every half second for `seconds`, never its content, to check
// loopback capture by hand while something plays.
void measure_loopback(unsigned seconds) {
    std::mutex lock;
    double energy = 0;
    std::size_t count = 0;
    SystemAudio audio([&](std::span<const std::int16_t> samples) {
        const std::lock_guard guard(lock);
        for (const auto sample : samples) {
            energy += static_cast<double>(sample) * sample;
        }
        count += samples.size();
    });
    for (unsigned half = 0; half < seconds * 2; ++half) {
        Sleep(500);
        const std::lock_guard guard(lock);
        const auto level = count ? 10 * std::log10(energy / count / (32768.0 * 32768.0) + 1e-12) : -120.0;
        std::cout << (half + 1) * 500 << " ms  " << count << " samples  " << static_cast<int>(level) << " dBFS\n" << std::flush;
        energy = 0;
        count = 0;
    }
}

void self_test_keyframes() {
    KeyframePicker picker;
    CameraImage dark, light;
    light.luma.fill(200);
    auto nudged = light;
    std::fill_n(nudged.luma.begin(), nudged.luma.size() / 100, std::uint8_t{0});  // 1% of the pixels.
    expect(picker.due(0, dark), "The first picture must start the visual memory");
    expect(!picker.due(500, light), "Keyframes must be at least a second apart");
    expect(picker.due(1500, light), "A noticeable change must add a keyframe");
    expect(!picker.due(3000, light), "An unchanged picture must add nothing");
    expect(!picker.due(5000, nudged), "A small change must wait for the longest gap");
    expect(picker.due(1500 + KeyframePicker::longest_gap, nudged), "A small change must refresh an old memory");
    std::cout << "Visual memory self-test passed.\n";
}

void print_layout() {
    const auto mapping = [](const char* key, FeedKind kind) {
        const auto [name, size] = feed_mapping(kind);
        std::cout << '"' << key << "\":{\"name\":";
        write_json_text(std::cout, name);
        std::cout << ",\"size\":" << size << '}';
    };
    std::cout << '{';
    mapping("events", FeedKind::events);
    std::cout << ',';
    mapping("visual", FeedKind::visual);
    std::cout << ',';
    mapping("detail", FeedKind::detail);
    std::cout << ',';
    mapping("focus_request", FeedKind::focus_request);
    std::cout << ',';
    mapping("focus", FeedKind::focus);
    std::cout << ',';
    mapping("memory", FeedKind::memory);
    std::cout << ',';
    mapping("audio", FeedKind::audio);
    std::cout << ",\"audio_capacity\":" << AudioFeed::capacity << ",\"frames\":" << shared_frame_limit << ",\"details\":" << shared_detail_limit
              << ",\"width\":" << visual_frame_max_width << ",\"height\":" << visual_frame_max_height
              << ",\"focus_edge\":" << focus_max_edge << ",\"focus_pixels\":" << focus_max_pixels << "}\n";
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "";
        if (mode == "--gpu" && argc == 2) {
            self_test();
        } else if (mode == "--memory" && argc == 2) {
            self_test_memory();
        } else if (mode == "--feed" && (argc == 2 || argc == 3)) {
            self_test_feed(argc == 3 ? std::string_view(argv[2]) : std::string_view{});
        } else if (mode == "--camera" && argc == 2) {
            self_test_camera();
        } else if (mode == "--scenes" && argc == 2) {
            self_test_scenes();
        } else if (mode == "--reader" && argc == 2) {
            self_test_reader();
        } else if (mode == "--layout" && argc == 2) {
            print_layout();
        } else if (mode == "--keyframes" && argc == 2) {
            self_test_keyframes();
        } else if (mode == "--structure" && argc == 2) {
            self_test_structure();
        } else if (mode == "--loopback" && argc == 3) {
            measure_loopback(static_cast<unsigned>(std::stoul(argv[2])));
        } else {
            std::cerr << "Usage: neurovision_selftest --gpu | --memory | --feed [ID] | --camera | --scenes | --reader"
                         " | --keyframes | --structure | --layout\n";
            return 2;
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "NeuroVision self-test: " << error.what() << '\n';
        return 1;
    }
}
