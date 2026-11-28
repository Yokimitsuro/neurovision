#pragma once

#include "desktop/model/session_record.hpp"
#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

#include <optional>

namespace neurovision::desktop {

// The memory tab: a summary of what was read and marked during the last seconds of the session.
class MemoryView {
public:
    explicit MemoryView(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel() const;
    void show(bool visible) const;

    bool is_query(int control_id) const;
    bool is_range(int control_id) const;
    void query(const SessionRecord& record);
    void range_changed();  // A summary for another range is out of date.
    void clear();
    void render() const;

private:
    const Translator& t_;
    HWND title_{}, hint_{}, range_label_{}, range_{}, query_{}, report_{};
    std::optional<MemoryReport> report_data_;
};

}  // namespace neurovision::desktop
