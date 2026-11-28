#include "desktop/desktop_ui.hpp"
#include "desktop/text_format.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cwchar>

namespace neurovision::desktop {

namespace {

constexpr COLORREF alternate_timeline_row = RGB(245, 249, 253);
constexpr COLORREF event_error = RGB(158, 45, 36);
constexpr COLORREF event_notice = RGB(119, 75, 10);

Text label(ReadingKind kind) {
    switch (kind) {
    case ReadingKind::possible_error: return Text::possible_error;
    case ReadingKind::notice: return Text::notice;
    case ReadingKind::text: return Text::text;
    }
    return Text::text;
}

Text label(SceneKind kind) {
    switch (kind) {
    case SceneKind::change: return Text::scene_change;
    case SceneKind::dark: return Text::scene_dark;
    case SceneKind::still: return Text::scene_still;
    }
    return Text::scene_change;
}

std::wstring signed_percent(int per_mille) {
    const auto value = std::abs(per_mille);
    return std::wstring(per_mille < 0 ? L"−" : L"+") + std::to_wstring(value / 10) + L"." +
           std::to_wstring(value % 10) + L" %";
}

}  // namespace

void DesktopUi::show_report() {
    if (!last_report_) {
        SetWindowTextW(report_, t(Text::memory_initial));
        return;
    }
    const auto& report = *last_report_;
    if (report.evidence.empty() && report.camera_marks.empty() && report.scene_marks.empty()) {
        SetWindowTextW(report_, t(Text::no_readings));
        return;
    }

    std::wstring text;
    if (!report.camera_marks.empty()) {
        text = std::wstring(t(Text::camera_section)) + L"  " + std::to_wstring(report.camera_marks.size()) + L"\r\n";
        for (const auto& mark : std::span(report.camera_marks).last(std::min<std::size_t>(12, report.camera_marks.size()))) {
            text += session_time(mark.time) + L"  ·  " + t(mark.return_time ? Text::camera_return : Text::camera_jump) +
                    L"  ·  " + camera_summary(mark) + L"\r\n";
        }
        text += L"\r\n";
    }
    if (!report.scene_marks.empty()) {
        text += std::wstring(t(Text::visual_marks)) + L"  " + std::to_wstring(report.scene_marks.size()) + L"\r\n";
        for (const auto& mark : std::span(report.scene_marks).last(std::min<std::size_t>(12, report.scene_marks.size()))) {
            text += session_time(mark.time) + L"  ·  " + t(label(mark.kind)) + L"  ·  " + scene_summary(mark) + L"\r\n";
        }
        text += L"\r\n";
    }
    if (report.evidence.empty()) {
        SetWindowTextW(report_, text.c_str());
        return;
    }
    text += std::wstring(t(Text::reading_count)) + L"  " + std::to_wstring(report.evidence.size()) +
            L"\r\n\r\n" + t(Text::connection_title) + L"\r\n";
    const auto line = [&](Text name, const Reading& reading) {
        return std::wstring(t(name)) + L"  ·  " + session_time(reading.request.time) + L"  ·  " +
               preview(reading.text) + L"\r\n";
    };
    if (report.interruptions.empty()) {
        text += std::wstring(t(Text::no_connection)) + L"\r\n";
    }
    const auto shown_interruptions = std::min<std::size_t>(report.interruptions.size(), 6);
    for (auto current = report.interruptions.end() - shown_interruptions; current != report.interruptions.end(); ++current) {
        text += t(current->recovery ? Text::recovered : Text::unresolved);
        if (current->recovery) {
            text += std::wstring(L"  ·  ") + t(Text::observed_gap) + L"  " +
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
    text += std::wstring(L"\r\n") + t(Text::evidence) + L"\r\n";
    const auto shown_readings = std::min<std::size_t>(report.evidence.size(), 14);
    if (shown_readings < report.evidence.size()) {
        text += std::wstring(t(Text::more)) + L"\r\n";
    }
    for (auto reading = report.evidence.end() - shown_readings; reading != report.evidence.end(); ++reading) {
        text += session_time(reading->request.time) + L"   " + preview(reading->text) + L"\r\n";
    }
    SetWindowTextW(report_, text.c_str());
}

void DesktopUi::trim_rows() {
    while (rows_.size() > 220) {
        // Activity keys precede camera markers, so dense motion cannot displace a camera result.
        rows_.erase(rows_.begin());
    }
}

std::wstring DesktopUi::camera_summary(const CameraMark& mark) const {
    auto summary = std::wstring(t(Text::apparent_motion)) + L"   X " + signed_percent(mark.x_per_mille) +
                   L"   Y " + signed_percent(mark.y_per_mille);
    if (mark.return_time) {
        summary += std::wstring(L"   ·   ") + t(Text::return_after) + L" " + session_time(*mark.return_time - mark.time);
    }
    return summary;
}

std::wstring DesktopUi::scene_summary(const SceneMark& mark) const {
    if (mark.kind == SceneKind::change) {
        return std::wstring(t(Text::changed_screen)) + L"   " + std::to_wstring(mark.changed_percent) + L" %";
    }
    if (mark.end_time) {
        return session_time(mark.time) + L"  →  " + session_time(*mark.end_time);
    }
    return t(Text::interval_open);
}

void DesktopUi::render_rows() {
    std::vector<std::uint64_t> next;
    const bool text_only = Button_GetCheck(filter_) == BST_CHECKED;
    const bool markers_only = Button_GetCheck(marks_filter_) == BST_CHECKED;
    for (auto row = rows_.rbegin(); row != rows_.rend(); ++row) {
        if ((!text_only || !row->second.readings.empty()) && (!markers_only || row->second.marker())) {
            next.push_back(row->first);
        }
    }
    std::ranges::sort(next, std::greater{}, [&](const auto key) {
        return std::pair{rows_.at(key).event.activity.first_seen, key};
    });
    if (next != visible_) {
        refreshing_ = true;
        visible_ = std::move(next);
        ListView_SetItemCountEx(history_, static_cast<int>(visible_.size()), LVSICF_NOSCROLL);
        ListView_SetItemState(history_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        const auto position = std::ranges::find(visible_, selected_);
        if (position != visible_.end()) {
            ListView_SetItemState(history_, static_cast<int>(position - visible_.begin()),
                                 LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        } else {
            selected_ = 0;
        }
        refreshing_ = false;
    }
    InvalidateRect(history_, nullptr, FALSE);
    show_details();
}

void DesktopUi::show_details() {
    std::wstring text = t(Text::pick_event);
    if (const auto found = rows_.find(selected_); found != rows_.end()) {
        const auto& row = found->second;
        const auto& a = row.event.activity;
        const auto& r = a.latest;
        if (row.camera) {
            const auto& mark = *row.camera;
            text = session_time(mark.time) + L"   ·   " + t(mark.return_time ? Text::camera_return : Text::camera_jump) +
                   L"\r\n" + camera_summary(mark) + L"\r\n" + t(Text::alignment) + L"   " +
                   std::to_wstring(mark.match_improvement_percent) + L" %\r\n\r\n" + t(Text::camera_detail);
        } else if (row.scene) {
            const auto& mark = *row.scene;
            text = session_time(mark.time) + L"   ·   " + t(label(mark.kind)) + L"\r\n" +
                   scene_summary(mark) + L"\r\n\r\n" + t(Text::scene_detail);
        } else {
            text = session_time(a.first_seen) + L"  →  " + session_time(a.last_seen) + L"   |   " +
               std::to_wstring(a.observations) + L" " + t(Text::observations) + L"   |   " + t(Text::region) +
               L" " + std::to_wstring(r.left) + L", " +
               std::to_wstring(r.top) + L"   ·   " + std::to_wstring(r.right - r.left) + L" × " +
               std::to_wstring(r.bottom - r.top) + L" px\r\n";
            for (const auto& reading : row.readings) {
                text += L"\r\n" + session_time(reading.request.time) + L"  ·  " + t(label(reading.kind)) + L"\r\n" + reading.text;
            }
            if (row.readings.empty()) {
                text += std::wstring(L"\r\n") + t(Text::no_event_text);
            }
        }
    }
    const auto current_length = GetWindowTextLengthW(details_);
    std::wstring current(static_cast<std::size_t>(current_length) + 1, L'\0');
    GetWindowTextW(details_, current.data(), current_length + 1);
    current.resize(current_length);
    if (current != text) {
        SetWindowTextW(details_, text.c_str());
    }
}

LRESULT DesktopUi::notify(NMHDR* notification) {
    if (notification->hwndFrom != history_) {
        return 0;
    }
    if (notification->code == LVN_GETEMPTYMARKUP) {
        auto* empty = reinterpret_cast<NMLVEMPTYMARKUP*>(notification);
        empty->dwFlags = EMF_CENTERED;
        const auto message = Button_GetCheck(marks_filter_) == BST_CHECKED ? Text::marks_empty :
            Button_GetCheck(filter_) == BST_CHECKED ? Text::no_text_yet : Text::no_changes_yet;
        wcscpy_s(empty->szMarkup, t(message));
        return TRUE;
    }
    if (notification->code == NM_CUSTOMDRAW) {
        auto& draw = *reinterpret_cast<NMLVCUSTOMDRAW*>(notification);
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) {
            return CDRF_NOTIFYITEMDRAW;
        }
        const auto index = static_cast<std::size_t>(draw.nmcd.dwItemSpec);
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && index < visible_.size() &&
            !(draw.nmcd.uItemState & CDIS_SELECTED)) {
            draw.clrTextBk = index % 2 ? alternate_timeline_row : style::white;
            draw.clrText = style::ink;
            return CDRF_NOTIFYSUBITEMDRAW;
        }
        if (draw.nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM) && draw.iSubItem == 1 && index < visible_.size()) {
            const auto row = rows_.find(visible_[index]);
            const auto* reading = row == rows_.end() ? nullptr : row->second.preferred();
            if (row != rows_.end() && row->second.marker()) {
                draw.clrText = style::teal;
            } else if (reading) {
                draw.clrText = reading->kind == ReadingKind::possible_error ? event_error :
                               reading->kind == ReadingKind::notice ? event_notice : style::teal;
            }
        }
        return CDRF_DODEFAULT;
    }
    if (notification->code == LVN_GETDISPINFOW) {
        auto& item = reinterpret_cast<NMLVDISPINFOW*>(notification)->item;
        if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && static_cast<std::size_t>(item.iItem) < visible_.size()) {
            const auto found = rows_.find(visible_[item.iItem]);
            if (found == rows_.end()) {
                return 0;
            }
            const auto& row = found->second;
            const auto* reading = row.preferred();
            std::wstring text;
            if (item.iSubItem == 0) {
                text = session_time(row.event.activity.first_seen);
            } else if (item.iSubItem == 1) {
                if (row.camera) {
                    text = t(row.camera->return_time ? Text::camera_return : Text::camera_jump);
                } else if (row.scene) {
                    text = t(label(row.scene->kind));
                } else {
                    text = t(reading ? label(reading->kind) : (row.event.phase == Phase::updated ? Text::active_change : Text::visual_change));
                }
            } else if (row.camera) {
                text = camera_summary(*row.camera);
            } else if (row.scene) {
                text = scene_summary(*row.scene);
            } else if (reading) {
                text = preview(reading->text);
            }
            lstrcpynW(item.pszText, text.c_str(), item.cchTextMax);
        }
    } else if (notification->code == LVN_ITEMCHANGED && !refreshing_) {
        const auto* change = reinterpret_cast<NMLISTVIEW*>(notification);
        if ((change->uNewState & LVIS_SELECTED) && change->iItem >= 0 &&
            static_cast<std::size_t>(change->iItem) < visible_.size()) {
            selected_ = visible_[change->iItem];
            show_details();
        }
    }
    return 0;
}

}  // namespace neurovision::desktop
