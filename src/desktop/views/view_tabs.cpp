#include "desktop/views/view_tabs.hpp"
#include "desktop/views/control_ids.hpp"

namespace neurovision::desktop {
namespace {

using namespace style;

constexpr int tab_count = 3;
constexpr int tabs_width = tab_count * tab_width + (tab_count - 1) * tab_gap;

}  // namespace

void ViewTabs::create(Controls& controls) {
    controls_ = &controls;
    timeline_ = controls.button(Look::secondary, timeline_tab_id);
    memory_ = controls.button(Look::secondary, memory_tab_id);
    alerts_ = controls.button(Look::secondary, alerts_tab_id);
}

void ViewTabs::layout(const Placer& place, const Frame& frame) const {
    int left = grid::content_left + (frame.content_width() - tabs_width) / 2;
    for (const auto tab : {timeline_, memory_, alerts_}) {
        place(tab, left, grid::content_top, tab_width, tab_height);
        left += tab_width + tab_gap;
    }
}

void ViewTabs::relabel() const {
    SetWindowTextW(timeline_, t_(Text::timeline));
    SetWindowTextW(memory_, t_(Text::memory));
    SetWindowTextW(alerts_, t_(Text::assistant_alerts));
}

void ViewTabs::select(View view) const {
    controls_->set_selected(timeline_, view == View::timeline);
    controls_->set_selected(memory_, view == View::memory);
    controls_->set_selected(alerts_, view == View::alerts);
}

std::optional<View> ViewTabs::view_for(int control_id) {
    switch (control_id) {
    case timeline_tab_id: return View::timeline;
    case memory_tab_id: return View::memory;
    case alerts_tab_id: return View::alerts;
    case connections_id: return View::connections;
    default: return std::nullopt;
    }
}

}  // namespace neurovision::desktop
