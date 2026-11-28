#pragma once

#include "desktop/model/session_record.hpp"
#include "desktop/services/assistant_controller.hpp"
#include "desktop/services/capture_session.hpp"
#include "desktop/services/listening.hpp"
#include "desktop/services/notifications.hpp"
#include "desktop/services/sharing.hpp"
#include "desktop/services/update_queue.hpp"
#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/ui/theme.hpp"
#include "desktop/views/alerts_view.hpp"
#include "desktop/views/connections_view.hpp"
#include "desktop/views/header_bar.hpp"
#include "desktop/views/memory_view.hpp"
#include "desktop/views/source_panel.hpp"
#include "desktop/views/timeline_view.hpp"
#include "desktop/views/view_tabs.hpp"

#include <windows.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace neurovision::desktop {

// Command-line requests that start an observation as soon as the window opens.
struct LaunchOptions {
    std::optional<std::filesystem::path> video;
    bool video_alerts = false;                   // --video PATH --watch-ai
    std::optional<std::size_t> alerts_monitor;  // --watch-ai [INDEX]
};

// The NeuroVision window. It routes Windows messages to the views and coordinates the capture session,
// the AI observer and MCP sharing, which each live in their own class.
class MainWindow {
public:
    explicit MainWindow(HINSTANCE instance) : instance_(instance), theme_(instance) {}
    int run(int show, const LaunchOptions& options);

private:
    static constexpr UINT_PTR update_timer_id = 1;
    static constexpr UINT update_interval_ms = 100;
    static constexpr UINT_PTR close_timer_id = 2;
    static constexpr UINT close_timeout_ms = 10000;
    static constexpr ULONGLONG snapshot_interval_ms = 250;

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam);

    // Window setup and appearance.
    void create();
    void start_from(const LaunchOptions& options);
    void layout();
    void paint();
    void relabel();
    void change_dpi(UINT dpi, const RECT& suggested);
    void reload_monitors();
    void show_view(View view);
    void choose_language();
    void command(int id, int code, HWND control);

    // Capture.
    void start_capture();
    void start_session(CaptureChoice choice);
    void stop_capture();
    void finish_capture();
    void drain_updates();
    bool apply_capture_update(SessionUpdate& update);  // Returns true when the status changed.

    // AI observer.
    void toggle_alerts();
    void start_assistant();
    void stop_assistant();
    void receive_assistant(const AssistantUpdate& update, std::vector<std::wstring>& alerts);
    void change_provider();
    void test_connection();
    void refresh_alerts() const;
    void render_alerts() const;

    // Listening to the system audio.
    void toggle_listening();
    void start_listening(Milliseconds origin);
    void refresh_listening() const;

    // Sharing and status.
    void toggle_events();
    void toggle_images();
    void publish_snapshot(bool force);
    void refresh_status();
    Text status_text() const;
    Text activity_text() const;

    void close();
    [[noreturn]] void abandon();

    HINSTANCE instance_;
    HWND window_ = nullptr;
    bool created_ = false;
    bool closing_ = false;
    bool monitors_changed_ = false;
    Translator t_;
    LanguagePreference language_preference_;
    Theme theme_;
    Controls controls_;
    View view_ = View::timeline;

    HeaderBar header_{t_};
    SourcePanel sources_{t_};
    ViewTabs tabs_{t_};
    TimelineView timeline_{t_};
    MemoryView memory_{t_};
    AlertsView alerts_view_{t_};
    ConnectionsView connections_{t_};

    // Worker threads post into the queue, so it is declared before them and destroyed after them.
    UpdateQueue queue_;
    SessionRecord record_;
    Sharing sharing_;
    AssistantController assistant_{queue_};
    Listening listening_{queue_};
    CaptureSession capture_{queue_, sharing_.images_wanted(), assistant_.watching(), sharing_.images().focus().port()};
    Notifications notifications_;
    ULONGLONG last_snapshot_ = 0;
};

}  // namespace neurovision::desktop
