#include "desktop/services/sharing.hpp"

namespace neurovision::desktop {

bool Sharing::share_events(bool on) {
    events_failed_ = false;
    if (!on) {
        events_.disable();
        return true;
    }
    events_failed_ = !events_.enable();
    return !events_failed_;
}

bool Sharing::share_images(bool on) {
    images_failed_ = false;
    if (on) {
        images_failed_ = !images_.enable();
    } else {
        images_.disable();
    }
    images_wanted_.store(images_.enabled());
    return !images_failed_;
}

Text Sharing::status() const {
    if (images_failed_) return Text::visual_error;
    if (images_on()) return Text::visual_on;
    if (events_on()) return Text::feed_on;
    if (events_failed_) return Text::feed_error;
    return Text::local_only;
}

void Sharing::close() {
    images_wanted_.store(false);
    images_.disable();
    events_.disable();
}

}  // namespace neurovision::desktop
