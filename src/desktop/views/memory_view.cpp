#include "desktop/views/memory_view.hpp"
#include "desktop/text/text_format.hpp"
#include "desktop/views/control_ids.hpp"
#include "desktop/views/event_text.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace neurovision::desktop {
namespace {

constexpr int title_top = 200, title_height = 27;
constexpr int hint_top = 234, hint_height = 45;
constexpr int range_label_top = 284, range_label_width = 196, range_label_height = 20;
constexpr int range_top = 309, range_width = 203, range_height = 134;  // The height includes the open drop-down.
constexpr int query_offset = 220, query_top = 303, query_width = 168, query_height = 36;
constexpr int report_top = 357, report_bottom_margin = 37;

constexpr std::array<Milliseconds, 3> lookbacks{30000, 60000, 120000};
constexpr std::array range_names{Text::last_30, Text::last_60, Text::last_120};
constexpr std::size_t marks_shown = 12;
constexpr std::size_t sequences_shown = 6;
constexpr std::size_t readings_shown = 14;

}  // namespace

void MemoryView::create(Controls& controls) {
    title_ = controls.label(Tone::body, FontRole::heading);
    hint_ = controls.label(Tone::muted);
    range_label_ = controls.label();
    range_ = controls.drop_list(memory_range_id);
    query_ = controls.button(Look::primary, memory_query_id);
    report_ = controls.text_view();
}

void MemoryView::layout(const Placer& place, const Frame& frame) const {
    const int left = grid::content_left;
    const int width = frame.content_width();
    place(title_, left, title_top, width, title_height);
    place(hint_, left, hint_top, width, hint_height);
    place(range_label_, left, range_label_top, range_label_width, range_label_height);
    place(range_, left, range_top, range_width, range_height);
    place(query_, left + query_offset, query_top, query_width, query_height);
    place(report_, left, report_top, width, frame.height - report_top - report_bottom_margin);
}

void MemoryView::relabel() const {
    SetWindowTextW(title_, t_(Text::memory_title));
    SetWindowTextW(hint_, t_(Text::memory_hint));
    SetWindowTextW(range_label_, t_(Text::memory_scope));
    SetWindowTextW(query_, t_(Text::query));
    const auto selection = std::max<LRESULT>(0, SendMessageW(range_, CB_GETCURSEL, 0, 0));
    SendMessageW(range_, CB_RESETCONTENT, 0, 0);
    for (const auto name : range_names) {
        SendMessageW(range_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t_(name)));
    }
    SendMessageW(range_, CB_SETCURSEL, static_cast<WPARAM>(selection), 0);
}

void MemoryView::show(bool visible) const {
    show_controls({title_, hint_, range_label_, range_, query_, report_}, visible);
}

bool MemoryView::is_query(int control_id) const { return control_id == memory_query_id; }
bool MemoryView::is_range(int control_id) const { return control_id == memory_range_id; }

void MemoryView::query(const SessionRecord& record) {
    const auto selected = SendMessageW(range_, CB_GETCURSEL, 0, 0);
    if (selected >= 0 && static_cast<std::size_t>(selected) < lookbacks.size()) {
        report_data_ = record.review(lookbacks[static_cast<std::size_t>(selected)]);
        render();
    }
}

void MemoryView::range_changed() {
    if (report_data_) {
        clear();
    }
}

void MemoryView::clear() {
    report_data_.reset();
    render();
}

void MemoryView::render() const {
    if (!report_data_) {
        SetWindowTextW(report_, t_(Text::memory_initial));
        return;
    }
    const auto& report = *report_data_;
    if (report.evidence.empty() && report.camera_marks.empty() && report.scene_marks.empty()) {
        SetWindowTextW(report_, t_(Text::no_readings));
        return;
    }

    std::wstring text;
    if (!report.camera_marks.empty()) {
        text = std::wstring(t_(Text::camera_section)) + L"  " + std::to_wstring(report.camera_marks.size()) + L"\r\n";
        for (const auto& mark : std::span(report.camera_marks).last(std::min(marks_shown, report.camera_marks.size()))) {
            text += session_time(mark.time) + L"  ·  " + t_(kind_label(mark)) + L"  ·  " + camera_summary(t_, mark) + L"\r\n";
        }
        text += L"\r\n";
    }
    if (!report.scene_marks.empty()) {
        text += std::wstring(t_(Text::visual_marks)) + L"  " + std::to_wstring(report.scene_marks.size()) + L"\r\n";
        for (const auto& mark : std::span(report.scene_marks).last(std::min(marks_shown, report.scene_marks.size()))) {
            text += session_time(mark.time) + L"  ·  " + t_(kind_label(mark.kind)) + L"  ·  " + scene_summary(t_, mark) +
                    L"\r\n";
        }
        text += L"\r\n";
    }
    if (report.evidence.empty()) {
        SetWindowTextW(report_, text.c_str());
        return;
    }

    // Connection sequences: a loss notice, an optional retry and an optional recovery.
    text += std::wstring(t_(Text::reading_count)) + L"  " + std::to_wstring(report.evidence.size()) + L"\r\n\r\n" +
            t_(Text::connection_title) + L"\r\n";
    const auto line = [&](Text name, const Reading& reading) {
        return std::wstring(t_(name)) + L"  ·  " + session_time(reading.request.time) + L"  ·  " + preview(reading.text) +
               L"\r\n";
    };
    if (report.interruptions.empty()) {
        text += std::wstring(t_(Text::no_connection)) + L"\r\n";
    }
    const auto shown = std::min(report.interruptions.size(), sequences_shown);
    for (auto current = report.interruptions.end() - static_cast<std::ptrdiff_t>(shown); current != report.interruptions.end();
         ++current) {
        text += t_(current->recovery ? Text::recovered : Text::unresolved);
        if (current->recovery) {
            text += std::wstring(L"  ·  ") + t_(Text::observed_gap) + L"  " +
                    session_time(current->recovery->request.time - current->loss.request.time);
        }
        text += L"\r\n" + line(Text::loss, current->loss);
        if (current->retry) {
            text += line(Text::retry, *current->retry);
        }
        if (current->recovery) {
            text += line(Text::recovery, *current->recovery);
        }
        text += L"\r\n";
    }

    text += std::wstring(L"\r\n") + t_(Text::evidence) + L"\r\n";
    const auto readings = std::min(report.evidence.size(), readings_shown);
    if (readings < report.evidence.size()) {
        text += std::wstring(t_(Text::more)) + L"\r\n";
    }
    for (auto reading = report.evidence.end() - static_cast<std::ptrdiff_t>(readings); reading != report.evidence.end();
         ++reading) {
        text += session_time(reading->request.time) + L"   " + preview(reading->text) + L"\r\n";
    }
    SetWindowTextW(report_, text.c_str());
}

}  // namespace neurovision::desktop
