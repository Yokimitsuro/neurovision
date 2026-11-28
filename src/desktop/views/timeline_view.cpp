#include "desktop/views/timeline_view.hpp"
#include "desktop/text/text_format.hpp"
#include "desktop/views/control_ids.hpp"
#include "desktop/views/event_text.hpp"

#include <windowsx.h>

#include <algorithm>

namespace neurovision::desktop {
namespace {

using namespace style;

constexpr int list_top = grid::content_top + tab_height + 42;
constexpr int filter_height = 26, filter_gap = 10, filter_above_list = 5;
constexpr int text_filter_width = 118, marks_filter_width = 144;
constexpr int details_height = 98, details_bottom_margin = 37, details_gap = 47;
constexpr int details_title_above = 30, details_title_width = 270, details_title_height = 25;
constexpr int time_column_width = 104, kind_column_width = 184;
constexpr int evidence_column_min = 100, fixed_columns_width = 311;  // Includes the list's borders and gaps.
constexpr int initial_column_width = 100;

constexpr COLORREF alternate_row = RGB(245, 249, 253);
constexpr COLORREF error_text = RGB(158, 45, 36);
constexpr COLORREF notice_text = RGB(119, 75, 10);

enum Column { time_column, kind_column, evidence_column };

}  // namespace

void TimelineView::create(Controls& controls) {
    text_filter_ = controls.checkbox(text_filter_id);
    marks_filter_ = controls.checkbox(marks_filter_id);
    list_ = controls.list_view(timeline_list_id, LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS | LVS_OWNERDATA |
                                                     LVS_NOSORTHEADER);
    ListView_SetExtendedListViewStyle(list_, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER);
    ListView_SetTextColor(list_, ink);
    ListView_SetTextBkColor(list_, white);
    ListView_SetBkColor(list_, white);
    int column = 0;
    for (const auto key : {Text::time, Text::activity, Text::event_evidence}) {
        LVCOLUMNW info{};
        info.mask = LVCF_TEXT | LVCF_WIDTH;
        info.pszText = const_cast<wchar_t*>(t_(key));
        info.cx = initial_column_width;
        ListView_InsertColumn(list_, column++, &info);
    }
    details_title_ = controls.label(Tone::body, FontRole::heading);
    details_ = controls.text_view();
}

void TimelineView::layout(const Placer& place, const Frame& frame) const {
    const int left = grid::content_left;
    const int width = frame.content_width();
    const int filters_top = list_top - filter_height - filter_above_list;
    const int marks_filter_left = left + width - marks_filter_width;
    place(text_filter_, marks_filter_left - filter_gap - text_filter_width, filters_top, text_filter_width, filter_height);
    place(marks_filter_, marks_filter_left, filters_top, marks_filter_width, filter_height);
    const int details_top = frame.height - details_bottom_margin - details_height;
    place(list_, left, list_top, width, details_top - details_gap - list_top);
    const auto& scale = place.scale();
    ListView_SetColumnWidth(list_, time_column, scale(time_column_width));
    ListView_SetColumnWidth(list_, kind_column, scale(kind_column_width));
    ListView_SetColumnWidth(list_, evidence_column, scale(std::max(evidence_column_min, width - fixed_columns_width)));
    place(details_title_, left, details_top - details_title_above, details_title_width, details_title_height);
    place(details_, left, details_top, width, details_height);
}

void TimelineView::relabel() const {
    SetWindowTextW(text_filter_, t_(Text::only_text));
    SetWindowTextW(marks_filter_, t_(Text::marks_only));
    SetWindowTextW(details_title_, t_(Text::details));
    int column = 0;
    for (const auto key : {Text::time, Text::activity, Text::event_evidence}) {
        LVCOLUMNW info{};
        info.mask = LVCF_TEXT;
        info.pszText = const_cast<wchar_t*>(t_(key));
        ListView_SetColumn(list_, column++, &info);
    }
}

void TimelineView::show(bool visible) const {
    show_controls({text_filter_, marks_filter_, list_, details_title_, details_}, visible);
}

bool TimelineView::handles(int control_id) const {
    return control_id == text_filter_id || control_id == marks_filter_id;
}

void TimelineView::toggle_filter(int control_id, const TimelineRows& rows) {
    const auto clicked = control_id == text_filter_id ? text_filter_ : marks_filter_;
    const auto other = control_id == text_filter_id ? marks_filter_ : text_filter_;
    if (Button_GetCheck(clicked) == BST_CHECKED) {
        Button_SetCheck(other, BST_UNCHECKED);
    }
    render(rows);
}

void TimelineView::start_session(bool video) {
    if (video_session_ != video) {
        Button_SetCheck(text_filter_, BST_UNCHECKED);
        Button_SetCheck(marks_filter_, video ? BST_CHECKED : BST_UNCHECKED);
    }
    video_session_ = video;
    selected_ = 0;
}

void TimelineView::render(const TimelineRows& rows) {
    const bool text_only = Button_GetCheck(text_filter_) == BST_CHECKED;
    const bool markers_only = Button_GetCheck(marks_filter_) == BST_CHECKED;
    std::vector<std::uint64_t> next;
    for (auto row = rows.rbegin(); row != rows.rend(); ++row) {
        const bool has_text = !row->second.readings.empty() || row->second.speech;
        if ((!text_only || has_text) && (!markers_only || row->second.marker())) {
            next.push_back(row->first);
        }
    }
    std::ranges::sort(next, std::greater{}, [&](const auto key) {
        return std::pair{rows.at(key).event.activity.first_seen, key};
    });
    if (next != visible_) {
        refreshing_ = true;
        visible_ = std::move(next);
        ListView_SetItemCountEx(list_, static_cast<int>(visible_.size()), LVSICF_NOSCROLL);
        ListView_SetItemState(list_, -1, 0, LVIS_SELECTED | LVIS_FOCUSED);
        const auto position = std::ranges::find(visible_, selected_);
        if (position != visible_.end()) {
            ListView_SetItemState(list_, static_cast<int>(position - visible_.begin()),
                                  LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        } else {
            selected_ = 0;
        }
        refreshing_ = false;
    }
    InvalidateRect(list_, nullptr, FALSE);
    show_details(rows);
}

void TimelineView::show_details(const TimelineRows& rows) const {
    const auto found = rows.find(selected_);
    const auto text = found == rows.end() ? std::wstring(t_(Text::pick_event)) : details(found->second);
    if (control_text(details_) != text) {
        SetWindowTextW(details_, text.c_str());  // Rewriting the same text would reset the scroll position.
    }
}

std::wstring TimelineView::details(const Row& row) const {
    if (row.camera) {
        const auto& mark = *row.camera;
        return session_time(mark.time) + L"   ·   " + t_(kind_label(mark)) + L"\r\n" + camera_summary(t_, mark) +
               L"\r\n" + t_(Text::alignment) + L"   " + std::to_wstring(mark.match_improvement_percent) + L" %\r\n\r\n" +
               t_(Text::camera_detail);
    }
    if (row.scene) {
        const auto& mark = *row.scene;
        return session_time(mark.time) + L"   ·   " + t_(kind_label(mark.kind)) + L"\r\n" + scene_summary(t_, mark) +
               L"\r\n\r\n" + t_(Text::scene_detail);
    }
    if (row.speech) {
        const auto& words = *row.speech;
        return session_time(words.start) + L"  →  " + session_time(words.end) + L"   ·   " + t_(Text::speech_kind) +
               (words.language.empty() ? L"" : L"   ·   " + words.language) + L"\r\n" + words.text + L"\r\n\r\n" +
               t_(Text::speech_detail);
    }
    const auto& activity = row.event.activity;
    const auto& area = activity.latest;
    auto text = session_time(activity.first_seen) + L"  →  " + session_time(activity.last_seen) + L"   |   " +
                std::to_wstring(activity.observations) + L" " + t_(Text::observations) + L"   |   " + t_(Text::region) +
                L" " + std::to_wstring(area.left) + L", " + std::to_wstring(area.top) + L"   ·   " +
                std::to_wstring(area.right - area.left) + L" × " + std::to_wstring(area.bottom - area.top) + L" px\r\n";
    for (const auto& reading : row.readings) {
        text += L"\r\n" + session_time(reading.request.time) + L"  ·  " + t_(kind_label(reading.kind)) + L"\r\n" +
                reading.text;
    }
    if (row.readings.empty()) {
        text += std::wstring(L"\r\n") + t_(Text::no_event_text);
    }
    return text;
}

std::wstring TimelineView::cell(const Row& row, int column) const {
    const auto* reading = row.preferred();
    if (column == time_column) {
        return session_time(row.event.activity.first_seen);
    }
    if (column == kind_column) {
        if (row.camera) return t_(kind_label(*row.camera));
        if (row.scene) return t_(kind_label(row.scene->kind));
        if (row.speech) return t_(Text::speech_kind);
        if (reading) return t_(kind_label(reading->kind));
        return t_(row.event.phase == Phase::updated ? Text::active_change : Text::visual_change);
    }
    if (row.camera) return camera_summary(t_, *row.camera);
    if (row.scene) return scene_summary(t_, *row.scene);
    if (row.speech) return preview(row.speech->text);
    return reading ? preview(reading->text) : std::wstring{};
}

LRESULT TimelineView::notify(NMHDR& notification, const TimelineRows& rows) {
    if (notification.hwndFrom != list_) {
        return 0;
    }
    switch (notification.code) {
    case LVN_GETEMPTYMARKUP: {
        auto& empty = reinterpret_cast<NMLVEMPTYMARKUP&>(notification);
        empty.dwFlags = EMF_CENTERED;
        const auto message = Button_GetCheck(marks_filter_) == BST_CHECKED ? Text::marks_empty :
                             Button_GetCheck(text_filter_) == BST_CHECKED ? Text::no_text_yet : Text::no_changes_yet;
        wcscpy_s(empty.szMarkup, t_(message));
        return TRUE;
    }
    case NM_CUSTOMDRAW: {
        // Alternate row shading, and the kind column coloured by importance.
        auto& draw = reinterpret_cast<NMLVCUSTOMDRAW&>(notification);
        if (draw.nmcd.dwDrawStage == CDDS_PREPAINT) {
            return CDRF_NOTIFYITEMDRAW;
        }
        const auto index = static_cast<std::size_t>(draw.nmcd.dwItemSpec);
        if (draw.nmcd.dwDrawStage == CDDS_ITEMPREPAINT && index < visible_.size() &&
            !(draw.nmcd.uItemState & CDIS_SELECTED)) {
            draw.clrTextBk = index % 2 ? alternate_row : white;
            draw.clrText = ink;
            return CDRF_NOTIFYSUBITEMDRAW;
        }
        if (draw.nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM) && draw.iSubItem == kind_column &&
            index < visible_.size()) {
            const auto row = rows.find(visible_[index]);
            const auto* reading = row == rows.end() ? nullptr : row->second.preferred();
            if (row != rows.end() && (row->second.marker() || row->second.speech)) {
                draw.clrText = teal;
            } else if (reading) {
                draw.clrText = reading->kind == ReadingKind::possible_error ? error_text :
                               reading->kind == ReadingKind::notice ? notice_text : teal;
            }
        }
        return CDRF_DODEFAULT;
    }
    case LVN_GETDISPINFOW: {
        auto& item = reinterpret_cast<NMLVDISPINFOW&>(notification).item;
        if ((item.mask & LVIF_TEXT) && item.iItem >= 0 && static_cast<std::size_t>(item.iItem) < visible_.size()) {
            if (const auto row = rows.find(visible_[item.iItem]); row != rows.end()) {
                lstrcpynW(item.pszText, cell(row->second, item.iSubItem).c_str(), item.cchTextMax);
            }
        }
        return 0;
    }
    case LVN_ITEMCHANGED: {
        const auto& change = reinterpret_cast<const NMLISTVIEW&>(notification);
        if (!refreshing_ && (change.uNewState & LVIS_SELECTED) && change.iItem >= 0 &&
            static_cast<std::size_t>(change.iItem) < visible_.size()) {
            selected_ = visible_[change.iItem];
            show_details(rows);
        }
        return 0;
    }
    default:
        return 0;
    }
}

}  // namespace neurovision::desktop
