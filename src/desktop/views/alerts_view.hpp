#pragma once

#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"
#include "integrations/assistant_process.hpp"

#include <array>
#include <deque>
#include <string>

namespace neurovision::desktop {

// The AI alerts tab: provider settings, the connection test and the list of alerts.
class AlertsView {
public:
    explicit AlertsView(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void relabel() const;
    // Shows the fields the provider needs; settings are locked while the observer runs.
    void update(bool visible, bool editable) const;

    bool is_provider_list(int control_id) const;
    bool is_credential(HWND control) const;
    // Applies the provider chosen in the list. Returns false when it did not change.
    bool pick_provider();
    AssistantProvider provider() const { return provider_; }
    AssistantSettings settings() const;
    void prefer_important_changes() const;  // The mode used when alerts start from the command line.

    void render_alerts(AssistantSignal state, const std::wstring& error, const std::deque<AssistantMessage>& alerts) const;
    void render_test(const AssistantMessage& result, bool observer_running) const;

private:
    struct ProviderInputs {
        std::wstring endpoint, model, key;
    };

    std::wstring explain(std::wstring_view error) const;

    const Translator& t_;
    Controls* controls_ = nullptr;
    HWND title_{}, provider_label_{}, provider_list_{}, mode_label_{}, mode_list_{};
    HWND endpoint_label_{}, endpoint_{}, model_label_{}, model_{}, key_label_{}, key_{};
    HWND hint_{}, test_button_{}, test_result_{}, alerts_{};
    AssistantProvider provider_ = AssistantProvider::local;
    // Each provider keeps its own fields in memory, so a key is never sent to another provider.
    std::array<ProviderInputs, 4> inputs_;
};

}  // namespace neurovision::desktop
