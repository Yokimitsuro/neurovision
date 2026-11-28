#pragma once

#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

namespace neurovision::desktop {

// The connections view: switches that share events and images with MCP clients.
class ConnectionsView {
public:
    explicit ConnectionsView(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel() const;
    void show(bool visible) const;

    bool events_checked() const;
    bool images_checked() const;
    void uncheck_events() const;
    void uncheck_images() const;

private:
    const Translator& t_;
    HWND title_{}, hint_{}, share_events_{}, events_hint_{}, share_images_{}, images_hint_{};
};

}  // namespace neurovision::desktop
