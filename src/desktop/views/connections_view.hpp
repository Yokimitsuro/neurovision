#pragma once

#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

namespace neurovision::desktop {

// The connections view: switches that share events and images with MCP clients, and the one that listens
// to the system audio.
class ConnectionsView {
public:
    explicit ConnectionsView(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel() const;
    void show(bool visible) const;

    bool events_checked() const;
    bool images_checked() const;
    bool listening_checked() const;
    void uncheck_events() const;
    void uncheck_images() const;
    void show_listening(Text status) const;  // The line under the listening switch.

private:
    const Translator& t_;
    HWND title_{}, hint_{}, share_events_{}, events_hint_{}, share_images_{}, images_hint_{}, listen_{}, listen_hint_{};
    mutable Text listen_status_ = Text::listen_hint;
};

}  // namespace neurovision::desktop
