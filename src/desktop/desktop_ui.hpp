#pragma once

#include "desktop/style.hpp"
#include "capture/camera_capture.hpp"
#include "desktop/locale.hpp"
#include "desktop/timeline_rows.hpp"
#include "integrations/assistant_process.hpp"
#include "integrations/local_feed.hpp"
#include "session/session.hpp"
#include "vision/temporal.hpp"

#include <commctrl.h>

#include <array>
#include <atomic>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace neurovision::desktop {

enum Control { monitor_id = 100, read_id, start_id, filter_id, history_id,
               language_id, timeline_id, memory_id, range_id, query_id, share_id, visual_id, marks_id,
               assistant_id, assistant_tab_id, provider_id, connections_id, test_connection_id };

enum class View { timeline, memory, assistant, connections };
inline constexpr UINT tray_message = WM_APP + 42;
inline constexpr UINT_PTR update_timer_id = 1;
inline constexpr UINT update_interval_ms = 100;
inline constexpr UINT_PTR close_timer_id = 2;
inline constexpr UINT close_timeout_ms = 10000;

struct Row {
    Event event;
    std::vector<Reading> readings;
    std::optional<CameraMark> camera;
    std::optional<SceneMark> scene;

    bool marker() const { return camera || scene; }

    const Reading* preferred() const {
        const Reading* best = nullptr;
        for (const auto& reading : readings) {
            if (!best || reading.kind >= best->kind) {
                best = &reading;
            }
        }
        return best;
    }
};

class DesktopUi {
public:
    explicit DesktopUi(HINSTANCE instance) : instance_(instance) {}
    int run(int show, const std::optional<std::filesystem::path>& video, std::optional<std::size_t> ai_monitor, bool ai_video);

private:
    struct CaptureError { HRESULT code; };
    struct ObserverExited {};
    struct AssistantUpdate { std::uint64_t generation; AssistantMessage message; };
    struct ConnectionUpdate { std::uint64_t generation; AssistantMessage message; };
    enum class CaptureState { idle, preparing, observing, reconnecting, stopping, failed };
    using UiUpdate = std::variant<SessionUpdate, CaptureError, ObserverExited, AssistantUpdate, ConnectionUpdate>;
    using CaptureChoice = std::variant<Monitor, std::filesystem::path, ScopedTarget, CameraDevice>;

    static LRESULT CALLBACK procedure(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);
    LRESULT handle(UINT message, WPARAM wparam, LPARAM lparam);
    HWND control(const wchar_t* type, const wchar_t* text, DWORD style = 0, int id = 0);
    void create_controls();
    void layout();
    void set_fonts();
    void paint();
    void paint_button(const DRAWITEMSTRUCT& item);
    void paint_capture_status(const DRAWITEMSTRUCT& item);
    void paint_language_button(const DRAWITEMSTRUCT& item);
    void populate_monitors();
    void choose_language();
    void refresh_language_selector();
    void select_provider();
    void refresh_assistant_controls();
    void refresh_labels();
    void refresh_status();
    void show_view(View view);
    void show_report();
    void toggle_feed();
    void toggle_visual();
    AssistantSettings assistant_settings() const;
    void start_assistant();
    void stop_assistant();
    void receive_assistant(const AssistantUpdate& update, std::vector<std::wstring>& notices);
    void test_connection();
    void reset_connection_test();
    void receive_connection(const ConnectionUpdate& update);
    void render_connection_test();
    std::wstring provider_error(std::wstring_view error) const;
    void render_alerts();
    void add_tray_icon();
    void queue_notices(std::vector<std::wstring> notices);
    void flush_notices();
    void notify_alert(const std::wstring& text);
    void refresh_monitors();
    void update_feed(bool force = false);
    SourceKind selected_kind() const;
    std::optional<std::filesystem::path> choose_video() const;
    void trim_rows();
    std::wstring camera_summary(const CameraMark& mark) const;
    std::wstring scene_summary(const SceneMark& mark) const;
    void start();
    void start_session(CaptureChoice choice);
    void stop();
    void post(UiUpdate update);
    void receive();
    void finish();
    [[noreturn]] void abandon();
    void render_rows();
    void show_details();
    LRESULT notify(NMHDR* notification);
    int scaled(int value) const { return MulDiv(value, static_cast<int>(dpi_), style::base_dpi); }
    const wchar_t* t(Text key) const { return translate(language_, key); }

    HINSTANCE instance_;
    HWND window_{}, title_{}, subtitle_{}, status_{}, source_title_{}, monitor_{}, read_{}, start_{};
    HWND resolution_{}, reader_status_{}, timeline_tab_{}, memory_tab_{}, filter_{}, history_{}, details_title_{}, details_{};
    std::array<HWND, 3> stat_labels_{}, stat_values_{};
    HWND language_label_{}, language_control_{}, local_status_{}, memory_title_{}, memory_hint_{}, range_label_{}, range_{}, query_{}, report_{}, share_{};
    HWND share_visual_{}, marks_filter_{}, assistant_switch_{}, assistant_tab_{}, alerts_title_{}, alerts_hint_{}, alerts_view_{};
    HWND connections_{}, connections_title_{}, connections_hint_{}, share_hint_{}, share_visual_hint_{};
    HWND provider_label_{}, provider_control_{}, mode_label_{}, mode_control_{};
    HWND endpoint_label_{}, endpoint_{}, model_label_{}, model_{}, key_label_{}, key_{};
    HWND test_button_{}, test_result_{};
    HFONT regular_{}, heading_{}, display_{};
    HICON header_logo_{};
    HBRUSH base_ = CreateSolidBrush(style::background), header_ = CreateSolidBrush(style::header_color), panel_ = CreateSolidBrush(style::white);
    HBRUSH stat_card_ = CreateSolidBrush(style::stat_card_color);
    UINT dpi_ = style::base_dpi;
    // Threads below post into this queue, so it is declared first and destroyed after all of them.
    std::mutex mutex_;
    std::deque<UiUpdate> updates_;
    std::size_t queued_images_ = 0;
    std::vector<Monitor> monitors_;
    std::map<std::uint64_t, Row> rows_;
    TemporalMemory memory_;
    LocalFeed feed_;
    VisualFeed visual_feed_;
    std::atomic_bool visual_enabled_{false};
    std::optional<VisualFeed> assistant_frames_;
    std::optional<LocalFeed> assistant_context_;
    std::atomic_bool assistant_pixels_{false};
    AssistantProcess assistant_process_;
    AssistantProcess connection_process_;
    AssistantProvider assistant_provider_ = AssistantProvider::local;
    AssistantSignal assistant_state_ = AssistantSignal::stopped;
    std::uint64_t assistant_generation_ = 0;
    std::uint64_t connection_generation_ = 0;
    std::wstring assistant_error_;
    AssistantMessage connection_result_{AssistantSignal::stopped, 0, {}};
    std::deque<AssistantMessage> alerts_;
    std::size_t remembered_alerts_ = 0;
    std::vector<std::wstring> pending_notices_;
    ULONGLONG next_notice_ = 0;
    struct ProviderInputs { std::wstring endpoint, model, key; };
    std::array<ProviderInputs, 4> provider_inputs_;
    bool monitors_changed_ = false;
    std::vector<std::uint64_t> visible_;
    std::uint64_t selected_ = 0;
    std::jthread observer_;
    std::optional<SourceInfo> source_;
    std::optional<ReaderStatus> reader_info_;
    std::optional<SessionStats> stats_;
    std::optional<MemoryReport> last_report_;
    Milliseconds memory_time_ = 0;
    std::uint64_t session_id_ = 0;
    ULONGLONG last_publish_ = 0;
    CaptureState state_ = CaptureState::idle;
    HRESULT failure_ = S_OK;
    std::optional<Language> language_preference_;
    Language language_ = Language::english;
    bool refreshing_ = false;
    bool closing_ = false;
    bool stopping_ = false;
    bool window_paused_ = false;
    bool exclude_window_ = false;
    bool read_enabled_ = false;
    bool monitor_error_ = false;
    View view_ = View::timeline;
    bool tray_present_ = false;
    bool feed_error_ = false;
    bool visual_error_ = false;
    bool video_session_ = false;
    bool camera_session_ = false;
    std::wstring source_name_;
};

}  // namespace neurovision::desktop
