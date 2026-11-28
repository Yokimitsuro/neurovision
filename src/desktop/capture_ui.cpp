#include "desktop/desktop_ui.hpp"
#include "desktop/source_picker.hpp"
#include "desktop/text_format.hpp"

#include <commdlg.h>
#include <windowsx.h>
#include <winrt/base.h>

#include <algorithm>
#include <cwchar>
#include <limits>
#include <utility>

namespace neurovision::desktop {
namespace {

constexpr std::size_t pending_update_limit = 8192;
constexpr std::size_t pending_image_limit = 8;  // About 2 MB of reduced frames while the window is busy.

template <typename Update>
bool carries_image(const Update& item) {
    const auto* session = std::get_if<SessionUpdate>(&item);
    return session && (std::holds_alternative<VisualFrame>(*session) || std::holds_alternative<VisualDetail>(*session));
}

template <typename Update>
bool carries_activity(const Update& item) {
    const auto* session = std::get_if<SessionUpdate>(&item);
    return session && std::holds_alternative<Event>(*session);
}

}  // namespace

void DesktopUi::populate_monitors() {
    try {
        monitors_ = monitors();
        monitor_error_ = false;
    } catch (const std::exception&) {
        monitors_.clear();
        monitor_error_ = true;
    }
}

void DesktopUi::refresh_monitors() {
    // Keep the same monitor, or the same non-monitor source, selected when the list grows or shrinks.
    const auto selection = SendMessageW(monitor_, CB_GETCURSEL, 0, 0);
    std::wstring device;
    if (selection >= 0 && static_cast<std::size_t>(selection) < monitors_.size()) {
        device = monitors_[selection].description.DeviceName;
    }
    const auto kind = selected_kind();
    populate_monitors();
    monitors_changed_ = false;
    LRESULT restored = 0;
    if (kind != SourceKind::monitor) {
        constexpr std::array others{SourceKind::video_file, SourceKind::window, SourceKind::region, SourceKind::camera};
        restored = static_cast<LRESULT>(monitors_.size() + (std::ranges::find(others, kind) - others.begin()));
    } else {
        const auto same = std::ranges::find_if(monitors_, [&](const Monitor& monitor) {
            return device == monitor.description.DeviceName;
        });
        restored = same == monitors_.end() ? 0 : same - monitors_.begin();
    }
    refresh_labels();
    SendMessageW(monitor_, CB_SETCURSEL, static_cast<WPARAM>(restored), 0);
    refresh_status();
}

void DesktopUi::refresh_status() {
    Text status = Text::idle;
    switch (state_) {
    case CaptureState::idle: break;
    case CaptureState::preparing: status = Text::preparing; break;
    case CaptureState::observing: status = Text::active; break;
    case CaptureState::reconnecting: status = window_paused_ ? Text::window_paused : Text::reconnecting; break;
    case CaptureState::stopping: status = Text::stopping; break;
    case CaptureState::failed: status = Text::stopped_error; break;
    }
    SetWindowTextW(status_, t(status));
    const auto choice = selected_kind();
    constexpr std::array start_labels{Text::start, Text::open_video, Text::choose_window, Text::choose_region, Text::choose_camera};
    const auto idle_button = start_labels[static_cast<std::size_t>(choice)];
    SetWindowTextW(start_, t(stopping_ ? Text::stopping_button : (observer_.joinable() ? Text::stop : idle_button)));
    auto sharing = visual_error_ ? Text::visual_error : (visual_feed_.enabled() ? Text::visual_on :
                         (feed_.enabled() ? Text::feed_on : (feed_error_ ? Text::feed_error : Text::local_only)));
    if (window_paused_) sharing = Text::window_paused;
    else if (assistant_state_ == AssistantSignal::ready) sharing = Text::assistant_ready;
    else if (assistant_state_ == AssistantSignal::loading) sharing = Text::assistant_loading;
    else if (assistant_state_ == AssistantSignal::error) sharing = Text::assistant_error;
    else if (assistant_state_ == AssistantSignal::retrying) sharing = Text::assistant_retrying;
    SetWindowTextW(local_status_, t(sharing));
    SetWindowTextW(connections_, t(feed_.enabled() || visual_feed_.enabled() ? Text::mcp_active : Text::advanced_connections));
    InvalidateRect(connections_, nullptr, FALSE);

    std::wstring resolution;
    if (state_ == CaptureState::failed) {
        if (video_session_) {
            resolution = t(Text::video_failed);
        } else if (camera_session_) {
            resolution = t(failure_ == E_ACCESSDENIED ? Text::camera_denied : Text::camera_failed);
        } else if (failure_ == window_closed) {
            resolution = t(Text::source_window_closed);
        } else if (failure_ == display_changed) {
            resolution = t(Text::source_display_changed);
        } else if (failure_ == scope_unavailable) {
            resolution = t(Text::scope_unavailable);
        } else if (failure_ == HRESULT_FROM_WIN32(ERROR_TIMEOUT)) {
            resolution = t(Text::scope_no_images);
        } else if (failure_ == E_ACCESSDENIED) {
            resolution = t(Text::denied);
        } else if (failure_ != S_OK) {
            wchar_t code[24];
            swprintf_s(code, L"0x%08X", static_cast<unsigned>(failure_));
            resolution = std::wstring(t(Text::capture_error_code)) + L" (" + code + L").";
        } else {
            resolution = t(Text::capture_error);
        }
    } else if (window_paused_) {
        resolution = t(Text::restore_window);
    } else if (source_ && (observer_.joinable() || source_->kind == choice)) {
        resolution = std::to_wstring(source_->width) + L" × " + std::to_wstring(source_->height) + L" px";
        if (source_->kind == SourceKind::video_file || source_->kind == SourceKind::window || source_->kind == SourceKind::camera) {
            resolution = preview(source_name_, 27) + L"\r\n" + resolution;
        } else if (source_->kind == SourceKind::region) {
            resolution = t(Text::region_active) + std::wstring(L"\r\n") + resolution;
        } else if (observer_.joinable() && !exclude_window_) {
            resolution += std::wstring(L"\r\n") + t(Text::use_other_monitor);
        }
    } else if (observer_.joinable() || state_ == CaptureState::preparing) {
        resolution = t(video_session_ ? Text::loading_video : Text::connecting);
    } else {
        const auto monitor_hint = monitor_error_ ? Text::monitor_error : (monitors_.empty() ? Text::no_monitor : Text::pick_monitor);
        const std::array hints{monitor_hint, Text::select_video, Text::window_selection_hint, Text::region_selection_hint,
                               Text::camera_selection_hint};
        resolution = t(hints[static_cast<std::size_t>(choice)]);
    }
    SetWindowTextW(resolution_, resolution.c_str());

    auto info = std::wstring(t(Text::local_history));
    if (reader_info_) {
        info = reader_info_->available ? std::wstring(t(Text::reader_on)) + L"\r\n" + reader_info_->message :
                                        std::wstring(t(Text::reader_unavailable));
    } else if (observer_.joinable()) {
        info = t(read_enabled_ ? Text::reader_wait : Text::reader_off);
    }
    SetWindowTextW(reader_status_, info.c_str());

    const SessionStats stats = stats_.value_or(SessionStats{});
    const bool video = source_ && source_->kind == SourceKind::video_file;
    const bool reports_coalesced = !source_ || source_->kind == SourceKind::monitor;
    const auto duration = video ? source_->duration : Milliseconds{};
    const bool duration_known = duration > 0;
    const std::array labels{t(Text::frames), t(video ? Text::elapsed : Text::coalesced),
                            video && !duration_known ? L"" : t(video ? Text::video_duration : Text::elapsed)};
    const std::array values{std::to_wstring(stats.frames),
                            video ? session_time(stats.time) : (reports_coalesced ? std::to_wstring(stats.coalesced) : std::wstring(L"—")),
                            video && !duration_known ? std::wstring{} : session_time(video ? duration : stats.time)};
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        SetWindowTextW(stat_labels_[row], labels[row]);
        SetWindowTextW(stat_values_[row], values[row].c_str());
    }
    InvalidateRect(status_, nullptr, FALSE);
}

SourceKind DesktopUi::selected_kind() const {
    const auto offset = SendMessageW(monitor_, CB_GETCURSEL, 0, 0) - static_cast<LRESULT>(monitors_.size());
    if (offset == 0) return SourceKind::video_file;
    if (offset == 1) return SourceKind::window;
    if (offset == 2) return SourceKind::region;
    if (offset == 3) return SourceKind::camera;
    return SourceKind::monitor;
}

std::optional<std::filesystem::path> DesktopUi::choose_video() const {
    std::wstring path(32768, L'\0');
    auto filter = std::wstring(t(Text::video_filter));
    filter.push_back(L'\0');
    filter += L"*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv";
    filter.push_back(L'\0');
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window_;
    dialog.lpstrFilter = filter.c_str();
    dialog.lpstrFile = path.data();
    dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.lpstrTitle = t(Text::open_video);
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetOpenFileNameW(&dialog)) {
        return {};
    }
    return std::filesystem::path(path.c_str());
}

void DesktopUi::start() {
    switch (selected_kind()) {
    case SourceKind::video_file:
        if (auto file = choose_video()) start_session(std::move(*file));
        break;
    case SourceKind::window:
        if (auto window = choose_window(window_, language_)) start_session(ScopedTarget{std::move(*window)});
        break;
    case SourceKind::region:
        if (auto zone = choose_region(window_, language_)) start_session(ScopedTarget{std::move(*zone)});
        break;
    case SourceKind::camera:
        if (auto camera = choose_camera(window_, language_)) start_session(std::move(*camera));
        break;
    case SourceKind::monitor: {
        const auto index = SendMessageW(monitor_, CB_GETCURSEL, 0, 0);
        if (index >= 0 && static_cast<std::size_t>(index) < monitors_.size()) start_session(monitors_[index]);
        break;
    }
    }
}

void DesktopUi::start_session(CaptureChoice choice) {
    const auto* video = std::get_if<std::filesystem::path>(&choice);
    const auto* scope = std::get_if<ScopedTarget>(&choice);
    const auto* window = scope ? std::get_if<WindowTarget>(scope) : nullptr;
    const auto* camera = std::get_if<CameraDevice>(&choice);
    if (video_session_ != (video != nullptr)) {
        Button_SetCheck(filter_, BST_UNCHECKED);
        Button_SetCheck(marks_filter_, video ? BST_CHECKED : BST_UNCHECKED);
    }
    video_session_ = video != nullptr;
    camera_session_ = camera != nullptr;
    source_name_ = video ? video->filename().wstring() : (window ? window->title : (camera ? camera->name : std::wstring{}));
    window_paused_ = false;
    read_enabled_ = Button_GetCheck(read_) == BST_CHECKED;
    state_ = CaptureState::preparing;
    failure_ = S_OK;
    EnableWindow(monitor_, FALSE);
    EnableWindow(read_, FALSE);
    exclude_window_ = (video || window || camera) || SetWindowDisplayAffinity(window_, WDA_EXCLUDEFROMCAPTURE) != FALSE;
    rows_.clear();
    alerts_.clear();
    remembered_alerts_ = 0;
    stop_assistant();
    memory_.clear();
    memory_time_ = 0;
    session_id_ = GetTickCount64();
    visual_feed_.begin(session_id_);
    source_.reset();
    reader_info_.reset();
    stats_.reset();
    last_report_.reset();
    selected_ = 0;
    render_rows();
    show_report();
    render_alerts();
    observer_ = std::jthread([this, choice = std::move(choice), read_text = read_enabled_](std::stop_token stop_token) {
        try {
            const auto should_stop = [&] { return stop_token.stop_requested(); };
            const auto sink = [&](SessionUpdate update) { post(std::move(update)); };
            const auto share = [this] { return visual_enabled_.load() || assistant_pixels_.load(); };
            const auto details = [this] { return assistant_pixels_.load(); };
            if (const auto* file = std::get_if<std::filesystem::path>(&choice)) {
                observe_video(*file, read_text, should_stop, sink, VideoPlayback::real_time, share, details);
            } else if (const auto* target = std::get_if<ScopedTarget>(&choice)) {
                observe_scoped(*target, read_text, should_stop, sink, share, details);
            } else if (const auto* camera = std::get_if<CameraDevice>(&choice)) {
                observe_camera(*camera, read_text, should_stop, sink, share, details);
            } else {
                observe_monitor(std::get<Monitor>(choice), read_text, std::numeric_limits<Milliseconds>::max(),
                                should_stop, sink, share, details);
            }
        } catch (const GraphicsError& error) {
            post(CaptureError{error.code()});
        } catch (const winrt::hresult_error& error) {
            post(CaptureError{error.code()});
        } catch (const std::exception&) {
            post(CaptureError{S_OK});
        } catch (...) {
            post(CaptureError{E_UNEXPECTED});
        }
        // Everything the session opened is closed by now; the window joins this thread only after this message.
        post(ObserverExited{});
    });
    if (Button_GetCheck(assistant_switch_) == BST_CHECKED) {
        start_assistant();
    }
    refresh_status();
    update_feed(true);
    InvalidateRect(start_, nullptr, FALSE);
}

void DesktopUi::stop() {
    if (observer_.joinable() && !stopping_) {
        stopping_ = true;
        state_ = CaptureState::stopping;
        stop_assistant();
        refresh_status();
        update_feed(true);
        EnableWindow(start_, FALSE);
        observer_.request_stop();
    }
}

void DesktopUi::post(UiUpdate update) {
    const std::lock_guard lock(mutex_);
    // While the window is busy, keep only the newest images and drop activity updates before anything else:
    // source, error, end-of-session and assistant messages are never discarded.
    if (carries_image(update)) {
        if (queued_images_ == pending_image_limit) {
            updates_.erase(std::ranges::find_if(updates_, [](const UiUpdate& item) { return carries_image(item); }));
            --queued_images_;
        }
        ++queued_images_;
    } else if (updates_.size() - queued_images_ >= pending_update_limit) {
        const auto oldest = std::ranges::find_if(updates_, [](const UiUpdate& item) { return carries_activity(item); });
        if (oldest != updates_.end()) {
            updates_.erase(oldest);
        }
    }
    updates_.push_back(std::move(update));
}

void DesktopUi::receive() {
    std::deque<UiUpdate> pending;
    {
        const std::lock_guard lock(mutex_);
        pending.swap(updates_);
        queued_images_ = 0;
    }
    bool changed = false;
    bool status_changed = false;
    std::vector<std::wstring> notices;
    for (auto& item : pending) {
        if (const auto* assistant = std::get_if<AssistantUpdate>(&item)) {
            receive_assistant(*assistant, notices);
            continue;
        }
        if (const auto* connection = std::get_if<ConnectionUpdate>(&item)) {
            receive_connection(*connection);
            continue;
        }
        if (std::holds_alternative<ObserverExited>(item)) {
            // The capture thread has released its devices, so joining cannot stall the window.
            finish();
            status_changed = true;
            continue;
        }
        auto* update = std::get_if<SessionUpdate>(&item);
        if (!update) {
            state_ = CaptureState::failed;
            failure_ = std::get<CaptureError>(item).code;
            status_changed = true;
            continue;
        }
        if (const auto* source = std::get_if<SourceInfo>(update)) {
            source_ = *source;
            if (!stopping_) {
                state_ = CaptureState::observing;
                if (window_paused_) {
                    window_paused_ = false;
                    session_id_ = GetTickCount64();
                    visual_feed_.begin(session_id_);
                    if (Button_GetCheck(assistant_switch_) == BST_CHECKED) start_assistant();
                }
            }
            status_changed = true;
        } else if (const auto* disconnected = std::get_if<Disconnected>(update)) {
            visual_feed_.clear();
            if (disconnected->hidden_window && !stopping_) {
                window_paused_ = true;
                visual_feed_.finish();
                stop_assistant();
                render_alerts();
            } else if (assistant_frames_) {
                assistant_frames_->clear();
            }
            if (!stopping_) {
                state_ = CaptureState::reconnecting;
                status_changed = true;
            }
        } else if (const auto* event = std::get_if<Event>(update)) {
            memory_time_ = std::max(memory_time_, event->timestamp);
            auto [row, inserted] = rows_.try_emplace(event->activity.id, Row{*event, {}, {}, {}});
            if (!inserted) {
                row->second.event = *event;
            }
            trim_rows();
            changed = true;
        } else if (const auto* mark = std::get_if<CameraMark>(update)) {
            memory_.remember(*mark);
            memory_time_ = std::max(memory_time_, mark->return_time.value_or(mark->time));
            const auto key = camera_row_tag | mark->id;
            const auto last = mark->return_time.value_or(mark->time);
            const Activity activity{key, {}, {}, mark->time, last, last, 1};
            rows_.insert_or_assign(key, Row{Event{Phase::ended, last, activity}, {}, *mark, {}});
            trim_rows();
            changed = true;
        } else if (const auto* scene = std::get_if<SceneMark>(update)) {
            memory_.remember(*scene);
            const auto last = scene->end_time.value_or(scene->time);
            memory_time_ = std::max(memory_time_, last);
            const auto key = scene_row_tag | scene->id;
            const Activity activity{key, {}, {}, scene->time, last, last, 1};
            rows_.insert_or_assign(key, Row{Event{Phase::ended, last, activity}, {}, {}, *scene});
            trim_rows();
            changed = true;
        } else if (auto* frame = std::get_if<VisualFrame>(update)) {
            if (assistant_frames_) {
                assistant_frames_->push(*frame);
            }
            visual_feed_.push(std::move(*frame));
        } else if (const auto* detail = std::get_if<VisualDetail>(update)) {
            if (assistant_frames_) {
                assistant_frames_->push_detail(*detail);
            }
        } else if (const auto* reading = std::get_if<Reading>(update)) {
            memory_.remember(*reading);
            memory_time_ = std::max(memory_time_, reading->request.time);
            if (auto row = rows_.find(reading->request.id); row != rows_.end()) {
                auto& readings = row->second.readings;
                if (readings.size() < 8) {
                    readings.push_back(*reading);
                }
                changed = true;
            }
        } else if (const auto* reader = std::get_if<ReaderStatus>(update)) {
            reader_info_ = *reader;
            status_changed = true;
        } else if (const auto* stats = std::get_if<SessionStats>(update)) {
            stats_ = *stats;
            memory_time_ = std::max(memory_time_, stats->time);
            status_changed = true;
        }
    }
    if (status_changed) {
        refresh_status();
    }
    if (changed) {
        render_rows();
    }
    if (status_changed || changed) {
        update_feed(!observer_.joinable());
    }
    if (!notices.empty()) {
        queue_notices(std::move(notices));
    }
    flush_notices();
    if (closing_ && !observer_.joinable()) {
        DestroyWindow(window_);
    }
}

void DesktopUi::finish() {
    if (observer_.joinable()) {
        observer_.join();
    }
    stopping_ = false;
    window_paused_ = false;
    if (state_ != CaptureState::failed) {
        state_ = CaptureState::idle;
    }
    stop_assistant();
    render_alerts();
    visual_feed_.finish();
    SetWindowDisplayAffinity(window_, WDA_NONE);
    EnableWindow(start_, TRUE);
    EnableWindow(read_, TRUE);
    EnableWindow(monitor_, TRUE);
    InvalidateRect(start_, nullptr, TRUE);
    if (monitors_changed_) {
        refresh_monitors();
    }
}

}  // namespace neurovision::desktop
