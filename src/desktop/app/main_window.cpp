#include "desktop/app/main_window.hpp"
#include "desktop/dialogs/source_picker.hpp"
#include "desktop/resources/resource.h"
#include "desktop/text/preferences.hpp"
#include "desktop/ui/painting.hpp"
#include "desktop/views/control_ids.hpp"

#include <commctrl.h>
#include <shellapi.h>

#include <cstdlib>

namespace neurovision::desktop {
namespace {

using namespace style;

constexpr wchar_t window_class[] = L"NeuroVisionDesktop";
constexpr int logo_left = 19;

}  // namespace

// ---- Window setup and appearance --------------------------------------------------------------

int MainWindow::run(int show, const LaunchOptions& options) {
    WNDCLASSW type{};
    type.hInstance = instance_;
    type.lpfnWndProc = procedure;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.hIcon = LoadIconW(instance_, MAKEINTRESOURCEW(IDI_NEUROVISION));
    type.lpszClassName = window_class;
    const INITCOMMONCONTROLSEX common{sizeof(common), ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&common) || !RegisterClassW(&type)) {
        return 1;
    }
    const Scale system(GetDpiForSystem());
    if (!CreateWindowExW(WS_EX_CONTROLPARENT, window_class, L"NeuroVision", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                         CW_USEDEFAULT, CW_USEDEFAULT, system(window_width), system(window_height), nullptr, nullptr,
                         instance_, this)) {
        return 1;
    }
    ShowWindow(window_, show);
    start_from(options);
    MSG message{};
    BOOL result;
    while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
        if (!IsDialogMessageW(window_, &message)) {  // Tab and arrow keys move between controls.
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return result < 0 ? 1 : static_cast<int>(message.wParam);
}

LRESULT CALLBACK MainWindow::procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<MainWindow*>(reinterpret_cast<CREATESTRUCTW*>(lparam)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handle(message, wparam, lparam) : DefWindowProcW(window, message, wparam, lparam);
}

LRESULT MainWindow::handle(UINT message, WPARAM wparam, LPARAM lparam) {
    // Explorer broadcasts this after it restarts; its notification area forgot every icon.
    static const UINT taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (message == taskbar_created && taskbar_created) {
        notifications_.restore_icon();
        return 0;
    }
    switch (message) {
    case WM_CREATE:
        create();
        return 0;
    case WM_SIZE:
        if (created_) layout();
        return 0;
    case WM_GETMINMAXINFO: {
        const auto& scale = theme_.scale();
        reinterpret_cast<MINMAXINFO*>(lparam)->ptMinTrackSize = {scale(minimum_window_width), scale(minimum_window_height)};
        return 0;
    }
    case WM_DPICHANGED:
        change_dpi(HIWORD(wparam), *reinterpret_cast<const RECT*>(lparam));
        return 0;
    case WM_DISPLAYCHANGE:
        // A running session keeps its monitor; the list is refreshed once it ends.
        monitors_changed_ = true;
        if (!capture_.running()) reload_monitors();
        return 0;
    case WM_COMMAND:
        command(LOWORD(wparam), HIWORD(wparam), reinterpret_cast<HWND>(lparam));
        return 0;
    case WM_NOTIFY:
        return timeline_.notify(*reinterpret_cast<NMHDR*>(lparam), record_.rows());
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lparam);
        if (const auto look = controls_.look(item.hwndItem)) {
            paint_control(item, *look, controls_.state(item.hwndItem), theme_);
            return TRUE;
        }
        break;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        const auto control = reinterpret_cast<HWND>(lparam);
        return reinterpret_cast<LRESULT>(color_label(reinterpret_cast<HDC>(wparam), controls_.tone(control), theme_));
    }
    case WM_ERASEBKGND:
        return TRUE;  // WM_PAINT fills the whole client area.
    case WM_PAINT:
        paint();
        return 0;
    case WM_TIMER:
        if (wparam == close_timer_id) abandon();
        drain_updates();
        return 0;
    case Notifications::icon_message:
        if (lparam == WM_LBUTTONUP || lparam == NIN_BALLOONUSERCLICK) {
            ShowWindow(window_, SW_RESTORE);
            SetForegroundWindow(window_);
            show_view(View::alerts);
        }
        return 0;
    case WM_CLOSE:
        close();
        return 0;
    case WM_DESTROY:
        assistant_.reset_test();
        assistant_.stop();
        notifications_.remove_icon();
        sharing_.close();
        KillTimer(window_, update_timer_id);
        KillTimer(window_, close_timer_id);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window_, message, wparam, lparam);
}

void MainWindow::create() {
    theme_.set_dpi(GetDpiForWindow(window_));
    controls_.attach(window_, instance_);
    notifications_.attach(window_, instance_);
    language_preference_ = read_language_preference(preferences_path());
    t_.set_language(language_preference_.value_or(system_ui_language()));
    // Creation order is the keyboard order: header, sidebar, tabs, then each view of the content card.
    header_.create(controls_);
    sources_.create(controls_);
    tabs_.create(controls_);
    timeline_.create(controls_);
    memory_.create(controls_);
    alerts_view_.create(controls_);
    connections_.create(controls_);
    controls_.apply_fonts(theme_);
    sources_.load_monitors();
    relabel();
    show_view(View::timeline);
    SetTimer(window_, update_timer_id, update_interval_ms, nullptr);
    created_ = true;
}

void MainWindow::start_from(const LaunchOptions& options) {
    const auto watch_with_alerts = [&] {
        alerts_view_.prefer_important_changes();
        sources_.set_alerts(true);
        show_view(View::alerts);
    };
    if (options.video) {
        sources_.select(SourceKind::video_file);
        if (options.video_alerts) watch_with_alerts();
        start_session(*options.video);
    } else if (options.alerts_monitor && *options.alerts_monitor < sources_.monitors().size()) {
        sources_.select_monitor(*options.alerts_monitor);
        watch_with_alerts();
        start_session(sources_.monitors()[*options.alerts_monitor]);
    }
}

void MainWindow::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const auto& scale = theme_.scale();
    const Frame frame{scale.to_units(client.right), scale.to_units(client.bottom)};
    const Placer place(scale);
    header_.layout(place, frame);
    sources_.layout(place, frame);
    tabs_.layout(place, frame);
    timeline_.layout(place, frame);
    memory_.layout(place, frame);
    alerts_view_.layout(place, frame);
    connections_.layout(place, frame);
    InvalidateRect(window_, nullptr, FALSE);
}

void MainWindow::paint() {
    PAINTSTRUCT paint_state{};
    const auto dc = BeginPaint(window_, &paint_state);
    RECT client{};
    GetClientRect(window_, &client);
    const auto& scale = theme_.scale();
    const RECT header{0, 0, client.right, scale(header_height)};
    const RECT sidebar{scale(panel_side_margin), scale(panel_top), scale(grid::sidebar_right),
                       client.bottom - scale(panel_bottom_margin)};
    const RECT content{scale(grid::content_card_left), scale(panel_top), client.right - scale(panel_side_margin),
                       client.bottom - scale(panel_bottom_margin)};
    FillRect(dc, &client, theme_.background());
    FillRect(dc, &header, theme_.header());
    fill_rounded(dc, sidebar, scale(card_radius), white, line_color);
    fill_rounded(dc, content, scale(card_radius), white, line_color);
    sources_.paint(dc, theme_);
    if (theme_.logo()) {
        DrawIconEx(dc, scale(logo_left), scale((header_height - header_logo_size) / 2), theme_.logo(),
                   scale(header_logo_size), scale(header_logo_size), 0, nullptr, DI_NORMAL);
    }
    EndPaint(window_, &paint_state);
}

void MainWindow::relabel() {
    header_.relabel(language_preference_);
    sources_.relabel();
    tabs_.relabel();
    timeline_.relabel();
    memory_.relabel();
    alerts_view_.relabel();
    connections_.relabel();
    refresh_alerts();
    refresh_status();
    timeline_.render(record_.rows());
    memory_.render();
    render_alerts();
}

void MainWindow::change_dpi(UINT dpi, const RECT& suggested) {
    theme_.set_dpi(dpi);
    SetWindowPos(window_, nullptr, suggested.left, suggested.top, suggested.right - suggested.left,
                 suggested.bottom - suggested.top, SWP_NOZORDER | SWP_NOACTIVATE);
    controls_.apply_fonts(theme_);
    layout();
}

void MainWindow::reload_monitors() {
    sources_.reload_monitors();
    monitors_changed_ = false;
    refresh_status();
}

void MainWindow::show_view(View view) {
    view_ = view;
    timeline_.show(view == View::timeline);
    memory_.show(view == View::memory);
    connections_.show(view == View::connections);
    refresh_alerts();
    tabs_.select(view);
    sources_.show_connections(sharing_.any_on(), view == View::connections);
    InvalidateRect(window_, nullptr, FALSE);
}

void MainWindow::choose_language() {
    const auto choice = header_.choose_language(window_, language_preference_, theme_.scale());
    if (!choice) return;
    language_preference_ = *choice;
    const auto previous = t_.language();
    t_.set_language(language_preference_.value_or(system_ui_language()));
    write_language_preference(preferences_path(), language_preference_);
    relabel();
    // The observer writes its alerts in the interface language.
    if (t_.language() != previous && capture_.running() && !capture_.stopping() && !assistant_.editable()) {
        start_assistant();
    }
}

void MainWindow::command(int id, int code, HWND control) {
    if (code == BN_CLICKED) {
        if (const auto view = ViewTabs::view_for(id)) return show_view(*view);
        if (timeline_.handles(id)) return timeline_.toggle_filter(id, record_.rows());
        if (memory_.is_query(id)) return memory_.query(record_);
        switch (id) {
        case start_id: return capture_.running() ? stop_capture() : start_capture();
        case language_id: return choose_language();
        case alerts_switch_id: return toggle_alerts();
        case test_connection_id: return test_connection();
        case share_events_id: return toggle_events();
        case share_images_id: return toggle_images();
        case listen_audio_id: return toggle_listening();
        default: return;
        }
    }
    if (code == CBN_SELCHANGE) {
        if (alerts_view_.is_provider_list(id)) change_provider();
        else if (id == source_list_id) refresh_status();
        else if (memory_.is_range(id)) memory_.range_changed();
    } else if (code == EN_CHANGE && alerts_view_.is_credential(control)) {
        // Edited settings start a new conversation and invalidate an earlier test.
        assistant_.forget_history();
        if (assistant_.test_result().signal != AssistantSignal::stopped) {
            assistant_.reset_test();
            refresh_alerts();
        }
    }
}

// ---- Capture ---------------------------------------------------------------------------------

void MainWindow::start_capture() {
    const auto language = t_.language();
    switch (sources_.selected_kind()) {
    case SourceKind::video_file:
        if (auto file = choose_video(window_, language)) start_session(std::move(*file));
        break;
    case SourceKind::window:
        if (auto window = choose_window(window_, language)) start_session(ScopedTarget{std::move(*window)});
        break;
    case SourceKind::region:
        if (auto zone = choose_region(window_, language)) start_session(ScopedTarget{std::move(*zone)});
        break;
    case SourceKind::camera:
        if (auto camera = choose_camera(window_, language)) start_session(std::move(*camera));
        break;
    case SourceKind::monitor:
        if (auto monitor = sources_.selected_monitor()) start_session(std::move(*monitor));
        break;
    }
}

void MainWindow::start_session(CaptureChoice choice) {
    const auto* scope = std::get_if<ScopedTarget>(&choice);
    const bool shows_desktop = std::holds_alternative<Monitor>(choice) || (scope && std::holds_alternative<RegionTarget>(*scope));
    // Observing the desktop would also capture this window; Windows can leave it out of the image.
    const bool excluded = !shows_desktop || SetWindowDisplayAffinity(window_, WDA_EXCLUDEFROMCAPTURE) != FALSE;
    timeline_.start_session(std::holds_alternative<std::filesystem::path>(choice));
    sources_.lock_source(true);
    record_.clear();
    assistant_.clear_alerts();
    stop_assistant();
    memory_.clear();
    capture_.start(std::move(choice), sources_.reads_text(), excluded);
    sharing_.images().begin(capture_.session_id());
    start_listening(0);
    timeline_.render(record_.rows());
    render_alerts();
    if (sources_.alerts_on()) start_assistant();
    refresh_status();
    publish_snapshot(true);
}

void MainWindow::stop_capture() {
    if (!capture_.running() || capture_.stopping()) return;
    capture_.stop();
    stop_assistant();
    listening_.stop();
    refresh_listening();
    refresh_status();
    publish_snapshot(true);
    sources_.enable_start(false);
}

void MainWindow::finish_capture() {
    capture_.finished();
    stop_assistant();
    listening_.stop();
    refresh_listening();
    render_alerts();
    sharing_.images().finish();
    SetWindowDisplayAffinity(window_, WDA_NONE);
    sources_.enable_start(true);
    sources_.lock_source(false);
    if (monitors_changed_) reload_monitors();
}

// Applies everything the worker threads posted since the last timer tick.
void MainWindow::drain_updates() {
    bool timeline_changed = false;
    bool status_changed = false;
    std::vector<std::wstring> alerts;
    for (auto& item : queue_.take_all()) {
        if (const auto* assistant = std::get_if<AssistantUpdate>(&item)) {
            receive_assistant(*assistant, alerts);
        } else if (const auto* test = std::get_if<ConnectionTestUpdate>(&item)) {
            assistant_.receive_test(*test);
            refresh_alerts();
        } else if (const auto* hearing = std::get_if<HearingUpdate>(&item)) {
            if (auto speech = listening_.receive(*hearing)) {
                record_.apply(std::move(*speech));
                timeline_changed = true;
            }
            refresh_listening();
        } else if (std::holds_alternative<CaptureFinished>(item)) {
            finish_capture();  // The worker released its devices, so joining cannot stall the window.
            status_changed = true;
        } else if (const auto* failure = std::get_if<CaptureFailed>(&item)) {
            capture_.fail(failure->code);
            status_changed = true;
        } else {
            auto& update = std::get<SessionUpdate>(item);
            timeline_changed |= record_.apply(update);
            status_changed |= apply_capture_update(update);
        }
    }
    if (status_changed) refresh_status();
    if (timeline_changed) timeline_.render(record_.rows());
    if (status_changed || timeline_changed) publish_snapshot(!capture_.running());

    // Alerts already on screen need no notification.
    const bool alerts_visible = GetForegroundWindow() == window_ && !IsIconic(window_) && view_ == View::alerts;
    if (!closing_) {
        if (!alerts_visible && !alerts.empty()) notifications_.queue(std::move(alerts));
        notifications_.flush();
    }
    if (closing_ && !capture_.running()) {
        DestroyWindow(window_);
    }
}

bool MainWindow::apply_capture_update(SessionUpdate& update) {
    if (const auto* source = std::get_if<SourceInfo>(&update)) {
        if (capture_.source_arrived(*source)) {
            // A hidden window is back: its images, the AI and listening start a new session.
            sharing_.images().begin(capture_.session_id());
            if (sources_.alerts_on()) start_assistant();
            start_listening(record_.time());
        }
        return true;
    }
    if (const auto* lost = std::get_if<Disconnected>(&update)) {
        sharing_.images().clear();
        if (capture_.source_lost(*lost)) {
            sharing_.images().finish();
            stop_assistant();
            listening_.stop();
            refresh_listening();
            render_alerts();
        } else {
            assistant_.clear_frames();
        }
        return !capture_.stopping();
    }
    if (auto* frame = std::get_if<VisualFrame>(&update)) {
        assistant_.push_frame(*frame);
        sharing_.images().push(std::move(*frame));
        return false;
    }
    if (const auto* detail = std::get_if<VisualDetail>(&update)) {
        assistant_.push_detail(*detail);
        return false;
    }
    if (const auto* keyframe = std::get_if<Keyframe>(&update)) {
        sharing_.images().remember(*keyframe);
        return false;
    }
    if (const auto* reader = std::get_if<ReaderStatus>(&update)) {
        capture_.reader_changed(*reader);
        return true;
    }
    if (const auto* stats = std::get_if<SessionStats>(&update)) {
        capture_.stats_changed(*stats);
        return true;
    }
    return false;
}

// ---- AI observer -----------------------------------------------------------------------------

void MainWindow::toggle_alerts() {
    if (sources_.alerts_on()) {
        show_view(View::alerts);
        if (capture_.running() && !capture_.stopping() && !capture_.paused()) start_assistant();
        return;
    }
    stop_assistant();
    refresh_status();
    render_alerts();
}

void MainWindow::start_assistant() {
    stop_assistant();
    if (assistant_.test_running()) assistant_.reset_test();
    bool started = false;
    if (assistant_.open_feeds(capture_.session_id())) {
        publish_snapshot(true);  // The observer finds a first snapshot when it starts.
        started = assistant_.launch(alerts_view_.settings(), t_.code());
    } else {
        assistant_.fail();
    }
    if (!started) sources_.set_alerts(false);
    refresh_alerts();
    refresh_status();
    render_alerts();
}

void MainWindow::stop_assistant() {
    assistant_.stop();
    refresh_alerts();
}

void MainWindow::receive_assistant(const AssistantUpdate& update, std::vector<std::wstring>& alerts) {
    const auto outcome = assistant_.receive(update);
    if (!outcome.current) return;
    if (outcome.alert) alerts.push_back(*outcome.alert);
    if (outcome.stopped) {
        sources_.set_alerts(false);
        refresh_alerts();
    }
    refresh_status();
    render_alerts();
}

void MainWindow::change_provider() {
    if (!alerts_view_.pick_provider()) return;
    stop_assistant();
    assistant_.reset_test();
    assistant_.forget_history();
    sources_.set_alerts(false);
    refresh_alerts();
    layout();  // Each provider shows different fields.
    refresh_status();
    render_alerts();
}

void MainWindow::test_connection() {
    assistant_.test_connection(alerts_view_.settings(), t_.code());
    refresh_alerts();
}

void MainWindow::refresh_alerts() const {
    alerts_view_.update(view_ == View::alerts, assistant_.editable());
    alerts_view_.render_test(assistant_.test_result(), !assistant_.editable());
}

void MainWindow::render_alerts() const {
    alerts_view_.render_alerts(assistant_.state(), assistant_.error(), assistant_.alerts());
}

// ---- Sharing and status ----------------------------------------------------------------------

void MainWindow::toggle_events() {
    const bool on = connections_.events_checked();
    if (!sharing_.share_events(on)) {
        connections_.uncheck_events();
    } else if (on) {
        publish_snapshot(true);
    }
    refresh_status();
}

void MainWindow::toggle_images() {
    if (!sharing_.share_images(connections_.images_checked())) {
        connections_.uncheck_images();
    }
    refresh_status();
}

// ---- Listening -------------------------------------------------------------------------------

void MainWindow::toggle_listening() {
    listening_.want(connections_.listening_checked());
    if (!listening_.wanted()) {
        listening_.stop();
    } else if (capture_.running() && !capture_.stopping() && !capture_.paused()) {
        start_listening(record_.time());
    }
    refresh_listening();
    publish_snapshot(true);
}

// Video files are analyzed without playing them, so there is nothing of theirs to hear.
void MainWindow::start_listening(Milliseconds origin) {
    if (capture_.video()) {
        listening_.stop();
    } else {
        listening_.start(capture_.session_id(), origin);
    }
    refresh_listening();
}

void MainWindow::refresh_listening() const {
    const bool video = listening_.wanted() && capture_.running() && capture_.video();
    connections_.show_listening(video ? Text::hearing_video : listening_.status());
}

// Publishes the session snapshot to MCP clients and to the AI observer, at most every 250 ms unless forced.
void MainWindow::publish_snapshot(bool force) {
    const auto now = GetTickCount64();
    if ((!sharing_.events_on() && !assistant_.reads_snapshots()) || (!force && now - last_snapshot_ < snapshot_interval_ms)) {
        return;
    }
    const auto speech = record_.recent_speech();
    const auto snapshot = feed_snapshot(capture_.feed_state(), capture_.session_id(), record_.time(), capture_.source(),
                                        capture_.stats().value_or(SessionStats{}), capture_.reader(),
                                        record_.recent_activity(), record_.review(SessionRecord::shared_window_ms),
                                        listening_.state(), speech);
    sharing_.publish(snapshot);
    assistant_.publish(snapshot);
    last_snapshot_ = now;
}

void MainWindow::refresh_status() {
    header_.show_status(status_text(), capture_.state() == CaptureState::observing);
    sources_.render(capture_, activity_text());
    sources_.show_connections(sharing_.any_on(), view_ == View::connections);
}

Text MainWindow::status_text() const {
    switch (capture_.state()) {
    case CaptureState::preparing: return Text::preparing;
    case CaptureState::observing: return Text::active;
    case CaptureState::reconnecting: return capture_.paused() ? Text::window_paused : Text::reconnecting;
    case CaptureState::stopping: return Text::stopping;
    case CaptureState::failed: return Text::stopped_error;
    case CaptureState::idle: break;
    }
    return Text::idle;
}

// The sidebar's activity line: a paused window, then the AI observer, then MCP sharing.
Text MainWindow::activity_text() const {
    if (capture_.paused()) return Text::window_paused;
    switch (assistant_.state()) {
    case AssistantSignal::ready: return Text::assistant_ready;
    case AssistantSignal::loading: return Text::assistant_loading;
    case AssistantSignal::error: return Text::assistant_error;
    case AssistantSignal::retrying: return Text::assistant_retrying;
    default: return sharing_.status();
    }
}

void MainWindow::close() {
    closing_ = true;
    if (!capture_.running()) {
        DestroyWindow(window_);
        return;
    }
    // The window closes once capture has released its devices; a capture that never returns
    // must not keep a hidden process alive forever.
    stop_capture();
    ShowWindow(window_, SW_HIDE);
    SetTimer(window_, close_timer_id, close_timeout_ms, nullptr);
}

void MainWindow::abandon() {
    // The capture thread still uses this object, so normal teardown would wait for it indefinitely.
    notifications_.remove_icon();
    TerminateProcess(GetCurrentProcess(), 0);
    std::abort();
}

}  // namespace neurovision::desktop
