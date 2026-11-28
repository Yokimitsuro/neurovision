#pragma once

#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

#include <optional>

namespace neurovision::desktop {

// The views of the content card. Connections opens from the sidebar instead of a tab.
enum class View { timeline, memory, alerts, connections };

// The three tab buttons centred above the content card.
class ViewTabs {
public:
    explicit ViewTabs(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel() const;
    void select(View view) const;
    static std::optional<View> view_for(int control_id);

private:
    const Translator& t_;
    Controls* controls_ = nullptr;
    HWND timeline_{}, memory_{}, alerts_{};
};

}  // namespace neurovision::desktop
