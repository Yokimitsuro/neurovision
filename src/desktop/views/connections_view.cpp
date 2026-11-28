#include "desktop/views/connections_view.hpp"
#include "desktop/views/control_ids.hpp"

#include <windowsx.h>

#include <tuple>

namespace neurovision::desktop {
namespace {

constexpr int title_top = 200, title_height = 27;
constexpr int hint_top = 234, hint_height = 47;
constexpr int events_top = 293, images_top = 384, listen_top = 475, switch_height = 26;
constexpr int switch_hint_offset = 30, switch_hint_indent = 20, switch_hint_height = 44;  // Hints sit under their switch.

}  // namespace

void ConnectionsView::create(Controls& controls) {
    title_ = controls.label(Tone::body, FontRole::heading);
    hint_ = controls.label(Tone::muted);
    share_events_ = controls.checkbox(share_events_id);
    events_hint_ = controls.label(Tone::muted);
    share_images_ = controls.checkbox(share_images_id);
    images_hint_ = controls.label(Tone::muted);
    listen_ = controls.checkbox(listen_audio_id);
    listen_hint_ = controls.label(Tone::muted);
}

void ConnectionsView::layout(const Placer& place, const Frame& frame) const {
    const int left = grid::content_left;
    const int width = frame.content_width();
    place(title_, left, title_top, width, title_height);
    place(hint_, left, hint_top, width, hint_height);
    for (const auto [control, hint, top] : {std::tuple{share_events_, events_hint_, events_top},
                                            std::tuple{share_images_, images_hint_, images_top},
                                            std::tuple{listen_, listen_hint_, listen_top}}) {
        place(control, left, top, width, switch_height);
        place(hint, left + switch_hint_indent, top + switch_hint_offset, width - switch_hint_indent, switch_hint_height);
    }
}

void ConnectionsView::relabel() const {
    SetWindowTextW(title_, t_(Text::advanced_connections));
    SetWindowTextW(hint_, t_(Text::advanced_hint));
    SetWindowTextW(share_events_, t_(Text::share_local));
    SetWindowTextW(events_hint_, t_(Text::share_hint));
    SetWindowTextW(share_images_, t_(Text::share_visual));
    SetWindowTextW(images_hint_, t_(Text::share_visual_hint));
    SetWindowTextW(listen_, t_(Text::listen_audio));
    SetWindowTextW(listen_hint_, t_(listen_status_));
}

void ConnectionsView::show(bool visible) const {
    show_controls({title_, hint_, share_events_, events_hint_, share_images_, images_hint_, listen_, listen_hint_},
                  visible);
}

void ConnectionsView::show_listening(Text status) const {
    listen_status_ = status;
    SetWindowTextW(listen_hint_, t_(status));
}

bool ConnectionsView::events_checked() const { return Button_GetCheck(share_events_) == BST_CHECKED; }
bool ConnectionsView::images_checked() const { return Button_GetCheck(share_images_) == BST_CHECKED; }
bool ConnectionsView::listening_checked() const { return Button_GetCheck(listen_) == BST_CHECKED; }
void ConnectionsView::uncheck_events() const { Button_SetCheck(share_events_, BST_UNCHECKED); }
void ConnectionsView::uncheck_images() const { Button_SetCheck(share_images_, BST_UNCHECKED); }

}  // namespace neurovision::desktop
