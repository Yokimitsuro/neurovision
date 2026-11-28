#include "desktop/views/alerts_view.hpp"
#include "desktop/text/choices.hpp"
#include "desktop/text/text_format.hpp"
#include "desktop/views/control_ids.hpp"

#include <algorithm>

namespace neurovision::desktop {
namespace {

constexpr wchar_t default_claude_model[] = L"claude-haiku-5-5";
constexpr UINT endpoint_limit = 768, model_limit = 160, key_limit = 640;

constexpr int title_top = 200, title_height = 28, title_test_gap = 15;
constexpr int test_width = 190, test_top = 192, test_height = 36;
constexpr int label_top = 235, label_height = 20;
constexpr int list_top = 258, provider_width = 225, provider_list_height = 148;
constexpr int mode_offset = 243, mode_width = 245, mode_list_height = 108;  // Heights include the open drop-down.
constexpr int field_label_top = 296, field_label_height = 19, field_top = 319, field_height = 26;
constexpr int field_gap = 16, compact_model_width = 164, model_width = 225;
constexpr int endpoint_reserved = 344;  // Room left for the model and key fields beside the endpoint.
constexpr int hint_top_with_fields = 362, hint_top_without_fields = 303, hint_height = 48;
constexpr int result_offset = 50, result_height = 41;
constexpr int alerts_offset = 94, alerts_bottom_margin = 37;

constexpr std::array mode_names{Text::observer_narrative, Text::observer_relevant};
constexpr LRESULT narrative_mode = 0, relevant_mode = 1;

bool needs_endpoint(AssistantProvider provider) { return provider == AssistantProvider::compatible; }
bool needs_credentials(AssistantProvider provider) {
    return provider == AssistantProvider::compatible || provider == AssistantProvider::claude;
}

}  // namespace

void AlertsView::create(Controls& controls) {
    controls_ = &controls;
    title_ = controls.label(Tone::body, FontRole::heading);
    provider_label_ = controls.label();
    provider_list_ = controls.drop_list(provider_id);
    mode_label_ = controls.label();
    mode_list_ = controls.drop_list();
    endpoint_label_ = controls.label();
    endpoint_ = controls.text_box(endpoint_limit);
    model_label_ = controls.label();
    model_ = controls.text_box(model_limit);
    key_label_ = controls.label();
    key_ = controls.text_box(key_limit, ES_PASSWORD);
    hint_ = controls.label();
    test_button_ = controls.button(Look::secondary, test_connection_id);
    test_result_ = controls.label();
    alerts_ = controls.text_view();
}

void AlertsView::layout(const Placer& place, const Frame& frame) const {
    const int left = grid::content_left;
    const int width = frame.content_width();
    place(title_, left, title_top, width - test_width - title_test_gap, title_height);
    place(test_button_, left + width - test_width, test_top, test_width, test_height);
    place(provider_label_, left, label_top, provider_width, label_height);
    place(provider_list_, left, list_top, provider_width, provider_list_height);
    place(mode_label_, left + mode_offset, label_top, mode_width, label_height);
    place(mode_list_, left + mode_offset, list_top, mode_width, mode_list_height);

    // The compatible API needs an endpoint before the model and key; Claude only needs the model and key.
    const bool endpoint = needs_endpoint(provider_);
    const int endpoint_width = width - endpoint_reserved;
    const int model_left = endpoint ? endpoint_width + field_gap : 0;
    const int model_size = endpoint ? compact_model_width : model_width;
    const int key_left = model_left + model_size + field_gap;
    place(endpoint_label_, left, field_label_top, endpoint_width, field_label_height);
    place(endpoint_, left, field_top, endpoint_width, field_height);
    place(model_label_, left + model_left, field_label_top, model_size, field_label_height);
    place(model_, left + model_left, field_top, model_size, field_height);
    place(key_label_, left + key_left, field_label_top, width - key_left, field_label_height);
    place(key_, left + key_left, field_top, width - key_left, field_height);

    const int hint_top = needs_credentials(provider_) ? hint_top_with_fields : hint_top_without_fields;
    const int alerts_top = hint_top + alerts_offset;
    place(hint_, left, hint_top, width, hint_height);
    place(test_result_, left, hint_top + result_offset, width, result_height);
    place(alerts_, left, alerts_top, width, frame.height - alerts_top - alerts_bottom_margin);
}

void AlertsView::relabel() const {
    SetWindowTextW(title_, t_(Text::assistant_title));
    SetWindowTextW(test_button_, t_(Text::test_connection));
    SetWindowTextW(provider_label_, t_(Text::observer_provider));
    SetWindowTextW(mode_label_, t_(Text::observer_mode));
    SetWindowTextW(endpoint_label_, t_(Text::observer_endpoint));
    SetWindowTextW(model_label_, t_(Text::observer_model));
    const auto mode = std::max<LRESULT>(0, SendMessageW(mode_list_, CB_GETCURSEL, 0, 0));
    SendMessageW(mode_list_, CB_RESETCONTENT, 0, 0);
    for (const auto name : mode_names) {
        SendMessageW(mode_list_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t_(name)));
    }
    SendMessageW(mode_list_, CB_SETCURSEL, static_cast<WPARAM>(mode), 0);
    SendMessageW(provider_list_, CB_RESETCONTENT, 0, 0);
    for (const auto provider : provider_order) {
        SendMessageW(provider_list_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(t_(provider_label(provider))));
    }
    SendMessageW(provider_list_, CB_SETCURSEL, position(provider_order, provider_), 0);
}

void AlertsView::update(bool visible, bool editable) const {
    const bool endpoint = needs_endpoint(provider_);
    const bool credentials = needs_credentials(provider_);
    SetWindowTextW(hint_, t_(provider_hint(provider_)));
    SetWindowTextW(key_label_, t_(endpoint ? Text::observer_optional_key : Text::observer_key));
    show_controls({title_, hint_, alerts_, provider_label_, provider_list_, mode_label_, mode_list_, test_button_,
                   test_result_}, visible);
    show_controls({endpoint_label_, endpoint_}, visible && endpoint);
    show_controls({model_label_, model_, key_label_, key_}, visible && credentials);
    for (const auto control : {provider_list_, mode_list_, endpoint_, model_, key_}) {
        EnableWindow(control, editable);
    }
}

bool AlertsView::is_provider_list(int control_id) const { return control_id == provider_id; }

bool AlertsView::is_credential(HWND control) const {
    return control == endpoint_ || control == model_ || control == key_;
}

bool AlertsView::pick_provider() {
    const auto selected = SendMessageW(provider_list_, CB_GETCURSEL, 0, 0);
    if (selected < 0 || static_cast<std::size_t>(selected) >= provider_order.size()) {
        return false;
    }
    const auto next = provider_order[static_cast<std::size_t>(selected)];
    if (next == provider_) {
        return false;  // Arrow keys and the mouse wheel report the same choice again.
    }
    inputs_[position(provider_order, provider_)] = {control_text(endpoint_), control_text(model_), control_text(key_)};
    provider_ = next;
    const auto& restored = inputs_[position(provider_order, next)];
    const bool default_model = restored.model.empty() && next == AssistantProvider::claude;
    SetWindowTextW(endpoint_, restored.endpoint.c_str());
    SetWindowTextW(key_, restored.key.c_str());
    SetWindowTextW(model_, default_model ? default_claude_model : restored.model.c_str());
    return true;
}

AssistantSettings AlertsView::settings() const {
    AssistantSettings settings;
    settings.provider = provider_;
    settings.narrative = SendMessageW(mode_list_, CB_GETCURSEL, 0, 0) == narrative_mode;
    if (needs_credentials(provider_)) {
        settings.endpoint = control_text(endpoint_);
        settings.model = control_text(model_);
        settings.key = control_text(key_);
    }
    return settings;
}

void AlertsView::prefer_important_changes() const {
    SendMessageW(mode_list_, CB_SETCURSEL, relevant_mode, 0);
}

void AlertsView::render_alerts(AssistantSignal state, const std::wstring& error,
                               const std::deque<AssistantMessage>& alerts) const {
    std::wstring text;
    if (state == AssistantSignal::error || state == AssistantSignal::retrying) {
        text = t_(state == AssistantSignal::retrying ? Text::assistant_retrying : Text::assistant_error);
        if (!error.empty()) {
            text += L"\r\n" + explain(error);
        }
        text += L"\r\n\r\n";
    } else if (state == AssistantSignal::loading) {
        text = std::wstring(t_(Text::assistant_loading)) + L"\r\n\r\n";
    }
    if (alerts.empty()) {
        text += t_(Text::assistant_empty);
    }
    for (auto alert = alerts.rbegin(); alert != alerts.rend(); ++alert) {
        text += session_time(alert->time) + L"  ·  " + alert->text + L"\r\n\r\n";
    }
    SetWindowTextW(alerts_, text.c_str());
}

void AlertsView::render_test(const AssistantMessage& result, bool observer_running) const {
    const auto signal = result.signal;
    EnableWindow(test_button_, !observer_running && signal != AssistantSignal::loading);
    std::wstring text;
    if (signal == AssistantSignal::loading) text = t_(Text::test_running);
    if (signal == AssistantSignal::ready) text = t_(Text::test_passed);
    if (signal == AssistantSignal::error) {
        text = result.text.empty() ? std::wstring(t_(Text::test_failed)) : explain(result.text);
    }
    controls_->set_tone(test_result_, signal == AssistantSignal::ready ? Tone::positive : Tone::body);
    SetWindowTextW(test_result_, text.c_str());
}

// Turns an error code from the observer into a sentence in the interface language.
std::wstring AlertsView::explain(std::wstring_view error) const {
    constexpr std::array errors{
        std::pair{L"invalid_endpoint", Text::observer_invalid_endpoint},
        std::pair{L"missing_model", Text::observer_missing_model},
        std::pair{L"missing_key", Text::observer_missing_key},
        std::pair{L"invalid_key", Text::observer_invalid_key},
        std::pair{L"missing_codex", Text::observer_missing_codex},
        std::pair{L"codex_failed", Text::observer_codex_failed},
        std::pair{L"codex_ended", Text::observer_connection},
        std::pair{L"connection", Text::observer_connection},
        std::pair{L"invalid_reply", Text::observer_invalid_reply},
        std::pair{L"vision_probe_failed", Text::observer_vision_failed},
        std::pair{L"http|401", Text::observer_auth_failed},
        std::pair{L"http|403", Text::observer_auth_failed},
        std::pair{L"missing_python", Text::observer_missing_python},
        std::pair{L"missing_script", Text::observer_missing_script},
        std::pair{L"missing_engine", Text::observer_missing_engine},
        std::pair{L"engine_exited", Text::observer_engine_exited},
        std::pair{L"engine_timeout", Text::observer_engine_timeout},
    };
    const auto found = std::ranges::find_if(errors, [&](const auto& entry) { return error == entry.first; });
    if (found != errors.end()) return t_(found->second);
    if (error.starts_with(L"http|")) return L"HTTP " + std::wstring(error.substr(5));
    return std::wstring(error);
}

}  // namespace neurovision::desktop
