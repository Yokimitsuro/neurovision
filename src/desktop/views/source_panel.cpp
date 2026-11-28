#include "desktop/views/source_panel.hpp"
#include "desktop/text/choices.hpp"
#include "desktop/text/text_format.hpp"
#include "desktop/ui/painting.hpp"
#include "desktop/views/control_ids.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cwchar>

namespace neurovision::desktop {
namespace {

using namespace style;

constexpr int left = grid::sidebar_control_left;
constexpr int width = sidebar_control_width;
constexpr int title_top = 137, title_height = 25;
constexpr int source_list_top = 170, source_list_height = 220;  // The height includes the open drop-down.
constexpr int read_text_top = 211, check_height = 26;
constexpr int start_top = 252, start_height = 45;
constexpr int alerts_switch_top = 306;
constexpr int connections_top = 345, connections_height = 35;
constexpr int resolution_top = 395, resolution_height = 44;
constexpr int stats_top = 454, stats_row_height = 26, stats_text_height = 22;
constexpr int stat_label_left = 53, stat_label_width = 124;
constexpr int stat_value_left = 180, stat_value_width = 76;
constexpr RECT stats_card{41, 443, 268, 539};
constexpr int activity_bottom = 135, activity_height = 23;  // Measured from the bottom of the window.
constexpr int reader_bottom = 105, reader_height = 67;
constexpr std::size_t source_name_preview = 27;

}  // namespace

void SourcePanel::create(Controls& controls) {
    controls_ = &controls;
    title_ = controls.label(Tone::body, FontRole::heading);
    source_list_ = controls.drop_list(source_list_id, WS_VSCROLL);
    read_text_ = controls.checkbox(read_text_id);
    Button_SetCheck(read_text_, BST_CHECKED);
    start_ = controls.button(Look::primary, start_id);
    alerts_switch_ = controls.checkbox(alerts_switch_id);
    connections_ = controls.button(Look::secondary, connections_id);
    resolution_ = controls.label(Tone::muted);
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        stat_labels_[row] = controls.label(Tone::card_label, FontRole::regular, SS_LEFTNOWORDWRAP);
        stat_values_[row] = controls.label(Tone::card_value, FontRole::regular, SS_RIGHT);
    }
    reader_status_ = controls.label(Tone::muted);
    activity_ = controls.label(Tone::positive);
}

void SourcePanel::layout(const Placer& place, const Frame& frame) const {
    place(title_, left, title_top, width, title_height);
    place(source_list_, left, source_list_top, width, source_list_height);
    place(read_text_, left, read_text_top, width, check_height);
    place(start_, left, start_top, width, start_height);
    place(alerts_switch_, left, alerts_switch_top, width, check_height);
    place(connections_, left, connections_top, width, connections_height);
    place(resolution_, left, resolution_top, width, resolution_height);
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        const auto y = stats_top + static_cast<int>(row) * stats_row_height;
        place(stat_labels_[row], stat_label_left, y, stat_label_width, stats_text_height);
        place(stat_values_[row], stat_value_left, y, stat_value_width, stats_text_height);
    }
    place(activity_, left, frame.height - activity_bottom, width, activity_height);
    place(reader_status_, left, frame.height - reader_bottom, width, reader_height);
}

void SourcePanel::paint(HDC dc, const Theme& theme) const {
    const auto& scale = theme.scale();
    fill_rounded(dc, {scale(stats_card.left), scale(stats_card.top), scale(stats_card.right), scale(stats_card.bottom)},
                 scale(button_radius), stat_card_color, line_color);
}

void SourcePanel::relabel() const {
    SetWindowTextW(title_, t_(Text::source));
    SetWindowTextW(read_text_, t_(Text::read_text));
    SetWindowTextW(alerts_switch_, t_(Text::assistant_toggle));
    fill_source_list(std::max<LRESULT>(0, SendMessageW(source_list_, CB_GETCURSEL, 0, 0)));
}

void SourcePanel::fill_source_list(LRESULT selection) const {
    SendMessageW(source_list_, CB_RESETCONTENT, 0, 0);
    for (std::size_t index = 0; index < monitors_.size(); ++index) {
        const auto& rect = monitors_[index].description.DesktopCoordinates;
        const auto entry = std::wstring(t_(Text::monitor)) + L" " + std::to_wstring(index + 1) + L" · " +
                           std::to_wstring(rect.right - rect.left) + L" × " + std::to_wstring(rect.bottom - rect.top);
        SendMessageW(source_list_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(entry.c_str()));
    }
    for (const auto kind : extra_sources) {
        SendMessageW(source_list_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t_(source_label(kind))));
    }
    SendMessageW(source_list_, CB_SETCURSEL, static_cast<WPARAM>(selection), 0);
}

void SourcePanel::load_monitors() {
    try {
        monitors_ = neurovision::monitors();
        monitor_error_ = false;
    } catch (const std::exception&) {
        monitors_.clear();
        monitor_error_ = true;
    }
}

void SourcePanel::reload_monitors() {
    const auto kind = selected_kind();
    const auto previous = selected_monitor();
    load_monitors();
    LRESULT selection = 0;
    if (kind != SourceKind::monitor) {
        selection = static_cast<LRESULT>(monitors_.size() + position(extra_sources, kind));
    } else if (previous) {
        const auto same = std::ranges::find_if(monitors_, [&](const Monitor& monitor) {
            return std::wcscmp(previous->description.DeviceName, monitor.description.DeviceName) == 0;
        });
        selection = same == monitors_.end() ? 0 : same - monitors_.begin();
    }
    fill_source_list(selection);
}

SourceKind SourcePanel::selected_kind() const {
    const auto offset = SendMessageW(source_list_, CB_GETCURSEL, 0, 0) - static_cast<LRESULT>(monitors_.size());
    if (offset < 0 || static_cast<std::size_t>(offset) >= extra_sources.size()) return SourceKind::monitor;
    return extra_sources[static_cast<std::size_t>(offset)];
}

std::optional<Monitor> SourcePanel::selected_monitor() const {
    const auto index = SendMessageW(source_list_, CB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= monitors_.size()) return std::nullopt;
    return monitors_[static_cast<std::size_t>(index)];
}

void SourcePanel::select(SourceKind kind) const {
    SendMessageW(source_list_, CB_SETCURSEL, monitors_.size() + position(extra_sources, kind), 0);
}

void SourcePanel::select_monitor(std::size_t index) const {
    SendMessageW(source_list_, CB_SETCURSEL, index, 0);
}

bool SourcePanel::reads_text() const { return Button_GetCheck(read_text_) == BST_CHECKED; }
bool SourcePanel::alerts_on() const { return Button_GetCheck(alerts_switch_) == BST_CHECKED; }
void SourcePanel::set_alerts(bool on) const { Button_SetCheck(alerts_switch_, on ? BST_CHECKED : BST_UNCHECKED); }
void SourcePanel::enable_start(bool enabled) const { EnableWindow(start_, enabled); }

void SourcePanel::lock_source(bool locked) const {
    EnableWindow(source_list_, !locked);
    EnableWindow(read_text_, !locked);
}

void SourcePanel::show_connections(bool sharing, bool open) const {
    SetWindowTextW(connections_, t_(sharing ? Text::mcp_active : Text::advanced_connections));
    controls_->set_selected(connections_, sharing || open);
    InvalidateRect(connections_, nullptr, FALSE);
}

void SourcePanel::render(const CaptureSession& capture, Text activity) const {
    const auto stopping = capture.stopping();
    SetWindowTextW(start_, t_(stopping ? Text::stopping_button : (capture.running() ? Text::stop : start_label(selected_kind()))));
    controls_->set_active(start_, capture.running());
    SetWindowTextW(activity_, t_(activity));
    SetWindowTextW(resolution_, resolution_text(capture).c_str());

    auto reader = std::wstring(t_(Text::local_history));
    if (const auto& status = capture.reader()) {
        reader = status->available ? std::wstring(t_(Text::reader_on)) + L"\r\n" + status->message :
                                     std::wstring(t_(Text::reader_unavailable));
    } else if (capture.running()) {
        reader = t_(capture.reads_text() ? Text::reader_wait : Text::reader_off);
    }
    SetWindowTextW(reader_status_, reader.c_str());
    render_stats(capture);
}

// The line under the buttons: what went wrong, the source size, or what to do next.
std::wstring SourcePanel::resolution_text(const CaptureSession& capture) const {
    const auto choice = selected_kind();
    const auto& source = capture.source();
    if (capture.state() == CaptureState::failed) {
        return failure_text(capture);
    }
    if (capture.paused()) {
        return t_(Text::restore_window);
    }
    if (source && (capture.running() || source->kind == choice)) {
        auto text = std::to_wstring(source->width) + L" × " + std::to_wstring(source->height) + L" px";
        if (source->kind == SourceKind::video_file || source->kind == SourceKind::window || source->kind == SourceKind::camera) {
            return preview(capture.source_name(), source_name_preview) + L"\r\n" + text;
        }
        if (source->kind == SourceKind::region) {
            return t_(Text::region_active) + std::wstring(L"\r\n") + text;
        }
        if (capture.running() && !capture.window_excluded()) {
            text += std::wstring(L"\r\n") + t_(Text::use_other_monitor);
        }
        return text;
    }
    if (capture.running() || capture.state() == CaptureState::preparing) {
        return t_(capture.video() ? Text::loading_video : Text::connecting);
    }
    const auto monitor_hint = monitor_error_ ? Text::monitor_error : (monitors_.empty() ? Text::no_monitor : Text::pick_monitor);
    return t_(source_hint(choice, monitor_hint));
}

std::wstring SourcePanel::failure_text(const CaptureSession& capture) const {
    const auto failure = capture.failure();
    if (capture.video()) return t_(Text::video_failed);
    if (capture.camera()) return t_(failure == E_ACCESSDENIED ? Text::camera_denied : Text::camera_failed);
    if (failure == window_closed) return t_(Text::source_window_closed);
    if (failure == display_changed) return t_(Text::source_display_changed);
    if (failure == scope_unavailable) return t_(Text::scope_unavailable);
    if (failure == HRESULT_FROM_WIN32(ERROR_TIMEOUT)) return t_(Text::scope_no_images);
    if (failure == E_ACCESSDENIED) return t_(Text::denied);
    if (failure == S_OK) return t_(Text::capture_error);
    wchar_t code[24];
    swprintf_s(code, L"0x%08X", static_cast<unsigned>(failure));
    return std::wstring(t_(Text::capture_error_code)) + L" (" + code + L").";
}

// Frames, then skipped updates or elapsed video time, then elapsed or total time.
void SourcePanel::render_stats(const CaptureSession& capture) const {
    const auto& source = capture.source();
    const SessionStats stats = capture.stats().value_or(SessionStats{});
    const bool video = source && source->kind == SourceKind::video_file;
    const bool reports_skipped = !source || source->kind == SourceKind::monitor;
    const auto duration = video ? source->duration : Milliseconds{};
    const bool duration_known = duration > 0;
    const std::array labels{t_(Text::frames), t_(video ? Text::elapsed : Text::coalesced),
                            video && !duration_known ? L"" : t_(video ? Text::video_duration : Text::elapsed)};
    const std::array values{std::to_wstring(stats.frames),
                            video ? session_time(stats.time) : (reports_skipped ? std::to_wstring(stats.coalesced) : std::wstring(L"—")),
                            video && !duration_known ? std::wstring{} : session_time(video ? duration : stats.time)};
    for (std::size_t row = 0; row < stat_labels_.size(); ++row) {
        SetWindowTextW(stat_labels_[row], labels[row]);
        SetWindowTextW(stat_values_[row], values[row].c_str());
    }
}

}  // namespace neurovision::desktop
