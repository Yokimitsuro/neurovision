#include "desktop/services/update_queue.hpp"

#include <algorithm>
#include <utility>

namespace neurovision::desktop {
namespace {

bool carries_image(const WindowUpdate& item) {
    const auto* session = std::get_if<SessionUpdate>(&item);
    return session && (std::holds_alternative<VisualFrame>(*session) || std::holds_alternative<VisualDetail>(*session));
}

bool carries_activity(const WindowUpdate& item) {
    const auto* session = std::get_if<SessionUpdate>(&item);
    return session && std::holds_alternative<Event>(*session);
}

}  // namespace

void UpdateQueue::post(WindowUpdate update) {
    const std::lock_guard lock(mutex_);
    // While the window is busy, keep only the newest images and drop activity updates before anything else:
    // source, error, end-of-session and assistant messages are never discarded.
    if (carries_image(update)) {
        if (images_ == image_limit) {
            updates_.erase(std::ranges::find_if(updates_, carries_image));
            --images_;
        }
        ++images_;
    } else if (updates_.size() - images_ >= message_limit) {
        const auto oldest = std::ranges::find_if(updates_, carries_activity);
        if (oldest != updates_.end()) {
            updates_.erase(oldest);
        }
    }
    updates_.push_back(std::move(update));
}

std::deque<WindowUpdate> UpdateQueue::take_all() {
    const std::lock_guard lock(mutex_);
    images_ = 0;
    return std::exchange(updates_, {});
}

}  // namespace neurovision::desktop
