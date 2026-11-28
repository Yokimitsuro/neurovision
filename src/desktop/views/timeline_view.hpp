#pragma once

#include "desktop/model/session_record.hpp"
#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

#include <commctrl.h>

#include <cstdint>
#include <vector>

namespace neurovision::desktop {

// The timeline tab: filters, the list of activities and markers, and the details of the selected row.
class TimelineView {
public:
    explicit TimelineView(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel() const;
    void show(bool visible) const;

    void render(const TimelineRows& rows);
    LRESULT notify(NMHDR& notification, const TimelineRows& rows);
    bool handles(int control_id) const;  // The two filters, which exclude each other.
    void toggle_filter(int control_id, const TimelineRows& rows);

    void start_session(bool video);  // Videos open on the markers filter.
    void clear_selection() { selected_ = 0; }

private:
    void show_details(const TimelineRows& rows) const;
    std::wstring details(const Row& row) const;
    std::wstring cell(const Row& row, int column) const;

    const Translator& t_;
    HWND text_filter_{}, marks_filter_{}, list_{}, details_title_{}, details_{};
    std::vector<std::uint64_t> visible_;  // Row keys in list order, newest first.
    std::uint64_t selected_ = 0;
    bool refreshing_ = false;  // Ignores selection changes caused by refilling the list.
    bool video_session_ = false;
};

}  // namespace neurovision::desktop
