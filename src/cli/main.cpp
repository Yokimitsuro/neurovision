#include "session/session.hpp"
#include "audio/speech.hpp"
#include "audio/system_audio.hpp"
#include "capture/camera_capture.hpp"
#include "vision/temporal.hpp"
#include "integrations/assistant_process.hpp"
#include "integrations/json_text.hpp"
#include "integrations/local_feed.hpp"
#include "integrations/ui_structure.hpp"

#include <fcntl.h>
#include <io.h>
#include <objbase.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cstdio>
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

// With --listen, transcribes the system audio while the session runs: the audio goes into a private ring
// that neurovision_ear.py, next to this executable, reads with whisper.cpp. Speech is printed as NDJSON.
class ConsoleListener {
public:
    ConsoleListener(bool wanted, std::mutex& output) : output_(output) {
        if (!wanted) return;
        const auto identifier = private_feed_identifier();
        feed_.emplace(L"." + identifier);
        if (identifier.empty() || !feed_->enable()) {
            throw std::runtime_error("Unable to share the audio with the hearing helper");
        }
        feed_->begin(GetTickCount64(), 0);
        audio_ = std::make_unique<SystemAudio>([feed = &*feed_](std::span<const std::int16_t> samples) { feed->write(samples); });
        const auto folder = application_folder();
        const auto arguments = L"--private " + identifier + L" --engine-root \"" +
                               (folder.parent_path() / L"hearing-engine").native() + L"\"";
        const auto started = helper_.start(folder / L"neurovision_ear.py", arguments, {},
            [this](std::string_view line) { print(line); }, [] {});
        if (started == AssistantStart::missing_python) {
            throw std::runtime_error("Listening needs Python 3");
        }
        if (started != AssistantStart::started) {
            throw std::runtime_error("Unable to start neurovision_ear.py next to this executable");
        }
    }

    ~ConsoleListener() {
        helper_.stop();
        audio_.reset();
    }

private:
    void print(std::string_view line) {
        const auto message = parse_hearing_line(line);
        if (!message) return;
        const std::lock_guard lock(output_);
        if (const auto& speech = message->speech) {
            std::cout << "{\"type\":\"speech\",\"start_ms\":" << speech->start << ",\"end_ms\":" << speech->end
                      << ",\"language\":";
            write_json_text(std::cout, speech->language);
            std::cout << ",\"text\":";
            write_json_text(std::cout, speech->text);
            std::cout << "}\n" << std::flush;
        } else {
            std::cout << "{\"type\":\"hearing\",\"state\":\"" << hearing_state_name(message->state) << "\",\"problem\":";
            write_json_text(std::cout, message->problem);
            std::cout << "}\n" << std::flush;
        }
    }

    std::mutex& output_;
    std::optional<AudioFeed> feed_;
    std::unique_ptr<SystemAudio> audio_;
    PythonHelper helper_;
};

// Reduced frames, focus answers and keyframes go to MCP clients only with --share-visual; a closed feed takes
// no requests.
VisualSharing visual_sharing(VisualFeed& feed, bool share) {
    return {[share] { return share; }, {}, feed.focus().port(), [share] { return share; }};
}

// Sends images to the shared feed; everything else is printed. Returns false for updates it did not take.
bool share_image(VisualFeed& feed, SessionUpdate& update) {
    if (auto* frame = std::get_if<VisualFrame>(&update)) {
        feed.push(std::move(*frame));
        return true;
    }
    if (const auto* keyframe = std::get_if<Keyframe>(&update)) {
        feed.remember(*keyframe);
        return true;
    }
    return false;
}

void watch(std::size_t monitor_index, Milliseconds duration, bool use_reader, bool share, bool listen) {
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
    const ConsoleListener listener(listen, output);
    observe_monitor(available[monitor_index], use_reader, duration, should_stop,
                    [&](SessionUpdate update) {
        const std::lock_guard lock(output);
        if (!share_image(feed, update)) {
            if (std::holds_alternative<Disconnected>(update)) {
                feed.clear();
            }
            print_update(update, monitor_index);
        }
    }, visual_sharing(feed, share));
}

struct LiveOptions {
    unsigned seconds = 0;
    bool ocr = false;
    bool share = false;
    bool listen = false;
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
    const ConsoleListener listener(options.listen, output);
    const auto deadline = GetTickCount64() + static_cast<ULONGLONG>(options.seconds) * 1000;
    const auto stop = [&] { return should_stop() || (options.seconds && GetTickCount64() >= deadline); };
    observe(stop, [&](SessionUpdate update) {
        const std::lock_guard lock(output);
        if (!share_image(feed, update)) {
            if (std::holds_alternative<Disconnected>(update)) {
                feed.clear();
            }
            print_update(update, 0);
        }
    }, visual_sharing(feed, options.share));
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
        if (!share_image(feed, update)) {
            print_update(update, 0);
        }
    }, speed, visual_sharing(feed, share));
}

template <typename Integer = unsigned>
Integer number(std::string_view value) {
    Integer result = 0;
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size()) {
        throw std::invalid_argument("Expected an integer");
    }
    return result;
}

// Reads WIDTH × HEIGHT RGB pixels from stdin and prints the text Windows OCR finds, line by line with
// boxes in image pixels. The MCP connector uses it to read a closer look on demand.
int read_pixels(unsigned width, unsigned height) {
    if (!width || !height || width > focus_max_edge || height > focus_max_edge) {
        throw std::invalid_argument("Unexpected image size");
    }
    _setmode(_fileno(stdin), _O_BINARY);
    std::vector<std::uint8_t> rgb(static_cast<std::size_t>(width) * height * 3);
    if (std::fread(rgb.data(), 1, rgb.size(), stdin) != rgb.size()) {
        throw std::runtime_error("The image ended early");
    }
    std::vector<std::uint8_t> bgra(static_cast<std::size_t>(width) * height * 4);
    for (std::size_t pixel = 0; pixel < static_cast<std::size_t>(width) * height; ++pixel) {
        bgra[pixel * 4] = rgb[pixel * 3 + 2];
        bgra[pixel * 4 + 1] = rgb[pixel * 3 + 1];
        bgra[pixel * 4 + 2] = rgb[pixel * 3];
        bgra[pixel * 4 + 3] = 255;
    }
    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto layout = read_text(bgra, static_cast<int>(width), static_cast<int>(height));
    if (SUCCEEDED(apartment)) {
        CoUninitialize();
    }
    if (!layout) {
        std::cout << "{\"available\":false}\n";
        return 1;
    }
    std::cout << "{\"available\":true,\"language\":";
    write_json_text(std::cout, layout->language);
    std::cout << ",\"lines\":[";
    for (std::size_t index = 0; index < layout->lines.size(); ++index) {
        const auto& line = layout->lines[index];
        std::cout << (index ? ",{" : "{") << "\"text\":";
        write_json_text(std::cout, line.text);
        std::cout << ",\"box\":";
        print_rect(line.box);
        std::cout << '}';
    }
    std::cout << "]}\n";
    return 0;
}

// Prints the accessible elements of a desktop area: --ui-structure LEFT TOP RIGHT BOTTOM [--window HANDLE]
// [--max COUNT]. Coordinates are physical desktop pixels.
int ui_structure(int argc, char** argv) {
    UiQuery query;
    query.area = RECT{number<int>(argv[2]), number<int>(argv[3]), number<int>(argv[4]), number<int>(argv[5])};
    for (int index = 6; index < argc; ++index) {
        const std::string_view option = argv[index];
        if (option == "--window" && index + 1 < argc) {
            query.window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(number<std::uint64_t>(argv[++index])));
        } else if (option == "--max" && index + 1 < argc) {
            query.max_elements = std::clamp<std::size_t>(number(argv[++index]), 1, 500);
        } else {
            throw std::invalid_argument("Unexpected option; use --help");
        }
    }
    const auto apartment = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const auto windows = describe_ui(query);
    if (SUCCEEDED(apartment)) {
        CoUninitialize();
    }
    write_ui_json(std::cout, windows);
    std::cout << '\n';
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        const std::string_view mode = argc > 1 ? argv[1] : "--help";
        if (mode == "--list" && argc == 2) {
            return list_monitors();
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
                } else if (option == "--listen" && !options.listen) {
                    options.listen = true;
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
        if (mode == "--read-pixels" && argc == 4) {
            return read_pixels(number(argv[2]), number(argv[3]));
        }
        if (mode == "--ui-structure" && argc >= 6) {
            return ui_structure(argc, argv);
        }
        if (mode == "--list-cameras" && argc == 2) {
            return list_cameras();
        }
        if (mode == "--monitor" && argc >= 3) {
            const auto options = live_options();
            const auto duration = options.seconds ? static_cast<Milliseconds>(options.seconds) * 1000
                                                  : std::numeric_limits<Milliseconds>::max();
            watch(number(argv[2]), duration, options.ocr, options.share, options.listen);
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
                     "                                                            [--listen]\n"
                     "       --video PATH [--ocr] [--fast] [--share-visual]\n"
                     "       --read-pixels WIDTH HEIGHT < RGB_PIXELS\n"
                     "       --ui-structure LEFT TOP RIGHT BOTTOM [--window HANDLE] [--max COUNT]\n";
        return mode == "--help" ? 0 : 2;
    } catch (const std::exception& error) {
        std::cerr << "NeuroVision: " << error.what() << '\n';
        return 1;
    }
}
