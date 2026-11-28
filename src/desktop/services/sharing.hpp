#pragma once

#include "desktop/text/locale.hpp"
#include "integrations/local_feed.hpp"

#include <atomic>
#include <string_view>

namespace neurovision::desktop {

// The two MCP feeds the user can switch on: the event snapshot and the reduced live image.
class Sharing {
public:
    // Each returns false when Windows refused the shared memory, usually because another instance shares it.
    bool share_events(bool on);
    bool share_images(bool on);

    bool events_on() const { return events_.enabled(); }
    bool images_on() const { return images_.enabled(); }
    bool any_on() const { return events_on() || images_on(); }
    const std::atomic_bool& images_wanted() const { return images_wanted_; }  // Read by the capture thread.

    VisualFeed& images() { return images_; }
    void publish(std::string_view snapshot) { events_.publish(snapshot); }
    Text status() const;  // The sidebar line describing what is shared.
    void close();

private:
    LocalFeed events_;
    VisualFeed images_;
    std::atomic_bool images_wanted_{false};
    bool events_failed_ = false;
    bool images_failed_ = false;
};

}  // namespace neurovision::desktop
