#pragma once

#include "desktop/services/capture_session.hpp"
#include "desktop/text/locale.hpp"
#include "desktop/ui/controls.hpp"
#include "desktop/views/frame.hpp"

#include <array>
#include <optional>
#include <vector>

namespace neurovision::desktop {

// The sidebar: source choice, start button, AI and MCP switches, and what the capture is doing.
class SourcePanel {
public:
    explicit SourcePanel(const Translator& t) : t_(t) {}

    void create(Controls& controls);
    void layout(const Placer& place, const Frame& frame) const;
    void paint(HDC dc, const Theme& theme) const;  // The card behind the statistics.
    void relabel() const;

    void load_monitors();
    void reload_monitors();  // Keeps the chosen source selected.
    const std::vector<Monitor>& monitors() const { return monitors_; }
    SourceKind selected_kind() const;
    std::optional<Monitor> selected_monitor() const;
    void select(SourceKind kind) const;
    void select_monitor(std::size_t index) const;

    bool reads_text() const;
    bool alerts_on() const;
    void set_alerts(bool on) const;
    void lock_source(bool locked) const;  // The source cannot change while it is observed.
    void enable_start(bool enabled) const;

    void render(const CaptureSession& capture, Text activity) const;
    void show_connections(bool sharing, bool open) const;

    bool is_connections_button(HWND control) const { return control == connections_; }

private:
    std::wstring resolution_text(const CaptureSession& capture) const;
    std::wstring failure_text(const CaptureSession& capture) const;
    void render_stats(const CaptureSession& capture) const;
    void fill_source_list(LRESULT selection) const;

    const Translator& t_;
    Controls* controls_ = nullptr;
    HWND title_{}, source_list_{}, read_text_{}, start_{}, alerts_switch_{}, connections_{};
    HWND resolution_{}, activity_{}, reader_status_{};
    std::array<HWND, 3> stat_labels_{}, stat_values_{};
    std::vector<Monitor> monitors_;
    bool monitor_error_ = false;
};

}  // namespace neurovision::desktop
