#include "desktop/desktop_ui.hpp"
#include "desktop/resource.h"
#include "desktop/text_format.hpp"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <utility>

namespace neurovision::desktop {
namespace {

constexpr std::size_t alert_history_limit = 80;
constexpr ULONGLONG feed_publish_interval_ms = 250;
constexpr wchar_t default_claude_model[] = L"claude-haiku-5-5";
constexpr ULONGLONG notice_interval_ms = 15000;

std::wstring start_failure(AssistantStart result) {
    switch (result) {
    case AssistantStart::missing_python: return L"missing_python";
    case AssistantStart::missing_script: return L"missing_script";
    default: return {};
    }
}

}  // namespace

void DesktopUi::select_provider() {
    const auto selected = SendMessageW(provider_control_, CB_GETCURSEL, 0, 0);
    if (selected < 0 || selected > static_cast<int>(AssistantProvider::compatible)) {
        return;
    }
    const auto next = static_cast<AssistantProvider>(selected);
    if (next == assistant_provider_) {
        return;
    }
    // Arrow keys and the mouse wheel change the selection one step at a time. Each provider keeps its own
    // fields in memory, so a key is never sent to another provider and browsing does not erase it.
    provider_inputs_[static_cast<std::size_t>(assistant_provider_)] = {control_text(endpoint_), control_text(model_),
                                                                       control_text(key_)};
    assistant_provider_ = next;
    stop_assistant();
    reset_connection_test();
    remembered_alerts_ = 0;
    Button_SetCheck(assistant_switch_, BST_UNCHECKED);
    const auto& restored = provider_inputs_[static_cast<std::size_t>(next)];
    const bool default_model = restored.model.empty() && next == AssistantProvider::claude;
    SetWindowTextW(endpoint_, restored.endpoint.c_str());
    SetWindowTextW(key_, restored.key.c_str());
    SetWindowTextW(model_, default_model ? default_claude_model : restored.model.c_str());
    refresh_assistant_controls();
    layout();
    refresh_status();
    render_alerts();
}

void DesktopUi::refresh_assistant_controls() {
    const bool visible = view_ == View::assistant;
    const bool compatible = assistant_provider_ == AssistantProvider::compatible;
    const bool credentials = compatible || assistant_provider_ == AssistantProvider::claude;
    const bool editable = !assistant_pixels_.load();
    constexpr std::array hints{Text::assistant_hint, Text::observer_codex_hint, Text::observer_claude_hint,
                               Text::observer_compatible_hint};
    SetWindowTextW(alerts_hint_, t(hints[static_cast<std::size_t>(assistant_provider_)]));
    SetWindowTextW(key_label_, t(compatible ? Text::observer_optional_key : Text::observer_key));
    for (const auto child : {alerts_title_, alerts_hint_, alerts_view_, provider_label_, provider_control_, mode_label_, mode_control_,
                             test_button_, test_result_}) {
        ShowWindow(child, visible ? SW_SHOW : SW_HIDE);
    }
    for (const auto child : {endpoint_label_, endpoint_}) {
        ShowWindow(child, visible && compatible ? SW_SHOW : SW_HIDE);
    }
    for (const auto child : {model_label_, model_, key_label_, key_}) {
        ShowWindow(child, visible && credentials ? SW_SHOW : SW_HIDE);
    }
    for (const auto child : {provider_control_, mode_control_, endpoint_, model_, key_}) {
        EnableWindow(child, editable);
    }
    render_connection_test();
}

void DesktopUi::toggle_feed() {
    feed_error_ = false;
    if (Button_GetCheck(share_) == BST_CHECKED) {
        if (feed_.enable()) {
            update_feed(true);
        } else {
            feed_error_ = true;
            Button_SetCheck(share_, BST_UNCHECKED);
        }
    } else {
        feed_.disable();
    }
    refresh_status();
}

void DesktopUi::toggle_visual() {
    visual_error_ = false;
    if (Button_GetCheck(share_visual_) == BST_CHECKED) {
        if (!visual_feed_.enable()) {
            Button_SetCheck(share_visual_, BST_UNCHECKED);
            visual_error_ = true;
        }
    } else {
        visual_feed_.disable();
    }
    visual_enabled_.store(visual_feed_.enabled());
    refresh_status();
}

AssistantSettings DesktopUi::assistant_settings() const {
    AssistantSettings settings;
    settings.provider = assistant_provider_;
    settings.narrative = SendMessageW(mode_control_, CB_GETCURSEL, 0, 0) == 0;
    if (assistant_provider_ == AssistantProvider::claude || assistant_provider_ == AssistantProvider::compatible) {
        settings.endpoint = control_text(endpoint_);
        settings.model = control_text(model_);
        settings.key = control_text(key_);
    }
    return settings;
}

void DesktopUi::start_assistant() {
    stop_assistant();
    if (connection_result_.signal == AssistantSignal::loading) reset_connection_test();
    auto settings = assistant_settings();
    const auto recent = alerts_.end() - static_cast<std::ptrdiff_t>(remembered_alerts_);
    for (auto alert = recent; alert != alerts_.end(); ++alert) {
        settings.history.push_back({AssistantSignal::alert, alert->time, preview(alert->text)});
    }
    const auto identifier = private_feed_identifier();
    std::wstring failure;
    if (!identifier.empty()) {
        const auto suffix = L"." + identifier;
        assistant_frames_.emplace(suffix, true);
        assistant_context_.emplace(FeedKind::events, suffix);
        if (assistant_frames_->enable() && assistant_context_->enable()) {
            assistant_frames_->begin(session_id_);
            update_feed(true);
            const auto lang = language_codes[static_cast<std::size_t>(language_)];
            const auto generation = assistant_generation_;
            const auto started = assistant_process_.start(identifier, lang, settings, [this, generation](AssistantMessage message) {
                post(AssistantUpdate{generation, std::move(message)});
            });
            if (started == AssistantStart::started) {
                assistant_state_ = AssistantSignal::loading;
                assistant_pixels_.store(true);
                refresh_assistant_controls();
                refresh_status();
                render_alerts();
                return;
            }
            failure = start_failure(started);
        }
    }
    stop_assistant();
    assistant_state_ = AssistantSignal::error;
    assistant_error_ = std::move(failure);
    Button_SetCheck(assistant_switch_, BST_UNCHECKED);
    refresh_status();
    render_alerts();
}

void DesktopUi::stop_assistant() {
    ++assistant_generation_;
    assistant_pixels_.store(false);
    assistant_process_.stop();
    assistant_frames_.reset();
    assistant_context_.reset();
    assistant_state_ = AssistantSignal::stopped;
    assistant_error_.clear();
    refresh_assistant_controls();
}

void DesktopUi::receive_assistant(const AssistantUpdate& update, std::vector<std::wstring>& notices) {
    if (update.generation != assistant_generation_) {
        return;
    }
    const auto& message = update.message;
    if (message.signal == AssistantSignal::alert) {
        if (alerts_.size() == alert_history_limit) {
            alerts_.pop_front();
        }
        alerts_.push_back(message);
        remembered_alerts_ = std::min(remembered_alerts_ + 1, alerts_.size());
        notices.push_back(message.text);
    } else if (message.signal == AssistantSignal::ready) {
        assistant_state_ = AssistantSignal::ready;
        assistant_error_.clear();
    } else if (message.signal == AssistantSignal::retrying) {
        assistant_state_ = AssistantSignal::retrying;
        assistant_error_ = message.text;
    } else if (message.signal == AssistantSignal::error || message.signal == AssistantSignal::stopped) {
        stop_assistant();
        assistant_state_ = AssistantSignal::error;
        assistant_error_ = message.text;
        Button_SetCheck(assistant_switch_, BST_UNCHECKED);
    }
    refresh_status();
    render_alerts();
}

void DesktopUi::test_connection() {
    if (assistant_pixels_.load() || connection_result_.signal == AssistantSignal::loading) return;
    auto settings = assistant_settings();
    settings.test_connection = true;
    const auto generation = ++connection_generation_;
    const auto language = language_codes[static_cast<std::size_t>(language_)];
    const auto started = connection_process_.start({}, language, settings, [this, generation](AssistantMessage message) {
        post(ConnectionUpdate{generation, std::move(message)});
    });
    connection_result_ = started == AssistantStart::started ? AssistantMessage{AssistantSignal::loading, 0, {}} :
                                                              AssistantMessage{AssistantSignal::error, 0, start_failure(started)};
    render_connection_test();
}

void DesktopUi::reset_connection_test() {
    ++connection_generation_;
    connection_process_.stop();
    connection_result_ = {AssistantSignal::stopped, 0, {}};
    render_connection_test();
}

void DesktopUi::receive_connection(const ConnectionUpdate& update) {
    if (update.generation != connection_generation_ || connection_result_.signal != AssistantSignal::loading) return;
    connection_result_ = update.message;
    if (connection_result_.signal == AssistantSignal::stopped) connection_result_.signal = AssistantSignal::error;
    connection_process_.stop();
    render_connection_test();
}

void DesktopUi::render_connection_test() {
    const auto signal = connection_result_.signal;
    EnableWindow(test_button_, !assistant_pixels_.load() && signal != AssistantSignal::loading);
    std::wstring result;
    if (signal == AssistantSignal::loading) result = t(Text::test_running);
    if (signal == AssistantSignal::ready) result = t(Text::test_passed);
    if (signal == AssistantSignal::error) {
        result = connection_result_.text.empty() ? t(Text::test_failed) : provider_error(connection_result_.text);
    }
    SetWindowTextW(test_result_, result.c_str());
}

std::wstring DesktopUi::provider_error(std::wstring_view error) const {
    constexpr std::array errors{
        std::pair{L"invalid_endpoint", Text::observer_invalid_endpoint},
        std::pair{L"missing_model", Text::observer_missing_model},
        std::pair{L"missing_key", Text::observer_missing_key},
        std::pair{L"invalid_key", Text::observer_invalid_key},
        std::pair{L"missing_codex", Text::observer_missing_codex},
        std::pair{L"codex_failed", Text::observer_codex_failed},
        std::pair{L"codex_ended", Text::observer_connection},
        std::pair{L"connection", Text::observer_connection},
        std::pair{L"invalid_reply", Text::observer_invalid_reply},
        std::pair{L"vision_probe_failed", Text::observer_vision_failed},
        std::pair{L"http|401", Text::observer_auth_failed},
        std::pair{L"http|403", Text::observer_auth_failed},
        std::pair{L"missing_python", Text::observer_missing_python},
        std::pair{L"missing_script", Text::observer_missing_script},
        std::pair{L"missing_engine", Text::observer_missing_engine},
        std::pair{L"engine_exited", Text::observer_engine_exited},
        std::pair{L"engine_timeout", Text::observer_engine_timeout},
    };
    const auto found = std::ranges::find_if(errors, [&](const auto& entry) { return error == entry.first; });
    if (found != errors.end()) return t(found->second);
    if (error.starts_with(L"http|")) return L"HTTP " + std::wstring(error.substr(5));
    return std::wstring(error);
}

void DesktopUi::render_alerts() {
    std::wstring text;
    if (assistant_state_ == AssistantSignal::error || assistant_state_ == AssistantSignal::retrying) {
        text = t(assistant_state_ == AssistantSignal::retrying ? Text::assistant_retrying : Text::assistant_error);
        if (!assistant_error_.empty()) {
            text += L"\r\n" + provider_error(assistant_error_);
        }
        text += L"\r\n\r\n";
    } else if (assistant_state_ == AssistantSignal::loading) {
        text = std::wstring(t(Text::assistant_loading)) + L"\r\n\r\n";
    }
    if (alerts_.empty()) {
        text += t(Text::assistant_empty);
    }
    for (auto alert = alerts_.rbegin(); alert != alerts_.rend(); ++alert) {
        text += session_time(alert->time) + L"  ·  " + alert->text + L"\r\n\r\n";
    }
    SetWindowTextW(alerts_view_, text.c_str());
}

void DesktopUi::add_tray_icon() {
    NOTIFYICONDATAW notification{};
    notification.cbSize = sizeof(notification);
    notification.hWnd = window_;
    notification.uID = 1;
    notification.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    notification.uCallbackMessage = tray_message;
    // The small metric picks the icon size for the taskbar's DPI instead of shrinking the 32 px icon.
    if (FAILED(LoadIconMetric(instance_, MAKEINTRESOURCEW(IDI_NEUROVISION), LIM_SMALL, &notification.hIcon))) {
        notification.hIcon = nullptr;
    }
    wcscpy_s(notification.szTip, L"NeuroVision");
    tray_present_ = Shell_NotifyIconW(NIM_ADD, &notification) != FALSE;
    if (notification.hIcon) {
        DestroyIcon(notification.hIcon);  // The shell keeps its own copy.
    }
}

void DesktopUi::queue_notices(std::vector<std::wstring> notices) {
    // Alerts on screen need no toast; the rest are grouped so that a busy scene cannot flood Windows.
    const bool visible = GetForegroundWindow() == window_ && !IsIconic(window_) && view_ == View::assistant;
    if (closing_ || visible) {
        return;
    }
    for (auto& notice : notices) {
        if (pending_notices_.size() < 12) {
            pending_notices_.push_back(std::move(notice));
        }
    }
}

void DesktopUi::flush_notices() {
    const auto now = GetTickCount64();
    if (pending_notices_.empty() || closing_ || now < next_notice_) {
        return;
    }
    std::wstring body;
    const auto count = std::min<std::size_t>(pending_notices_.size(), 3);
    for (std::size_t index = 0; index < count; ++index) {
        if (index) body += L"\r\n";
        body += preview(pending_notices_[index], 248 / count);
    }
    if (pending_notices_.size() > count) body += L"\r\n…";
    pending_notices_.clear();
    next_notice_ = now + notice_interval_ms;
    notify_alert(body);
}

void DesktopUi::notify_alert(const std::wstring& text) {
    if (!tray_present_) {
        add_tray_icon();
    }
    if (tray_present_) {
        NOTIFYICONDATAW notification{};
        notification.cbSize = sizeof(notification);
        notification.hWnd = window_;
        notification.uID = 1;
        notification.uFlags = NIF_INFO;
        notification.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME | NIIF_NOSOUND;
        wcscpy_s(notification.szInfoTitle, L"NeuroVision");
        wcsncpy_s(notification.szInfo, text.c_str(), _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &notification);
    }
}

void DesktopUi::update_feed(bool force) {
    const auto now = GetTickCount64();
    if ((!feed_.enabled() && !assistant_context_) || (!force && now - last_publish_ < feed_publish_interval_ms)) {
        return;
    }
    std::string_view state;
    switch (state_) {
    case CaptureState::idle: state = "idle"; break;
    case CaptureState::preparing: state = "starting"; break;
    case CaptureState::observing: state = "observing"; break;
    case CaptureState::reconnecting: state = window_paused_ ? "paused" : "reconnecting"; break;
    case CaptureState::stopping: state = "stopping"; break;
    case CaptureState::failed: state = "failed"; break;
    }
    std::vector<Event> events;
    for (const auto& [id, row] : rows_) {
        if (!row.marker() && row.event.activity.last_seen >= memory_time_ - 120000) {
            events.push_back(row.event);
        }
    }
    const auto snapshot = feed_snapshot(state, session_id_, memory_time_, source_, stats_.value_or(SessionStats{}),
                                        reader_info_, events, memory_.review(memory_time_, 120000));
    feed_.publish(snapshot);
    if (assistant_context_) {
        assistant_context_->publish(snapshot);
    }
    last_publish_ = now;
}

}  // namespace neurovision::desktop
