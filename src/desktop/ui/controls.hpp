#pragma once

#include "desktop/ui/theme.hpp"

#include <windows.h>

#include <initializer_list>
#include <optional>
#include <unordered_map>

namespace neurovision::desktop {

// Text and background colours of a label, checkbox or read-only pane.
enum class Tone { body, header, muted, positive, card_label, card_value };

// The owner-drawn controls: filled buttons, outlined tab-like buttons, the language menu and the status pill.
enum class Look { primary, secondary, language, status };

struct ButtonState {
    bool selected = false;  // A secondary button showing the open view or an active option.
    bool active = false;    // A primary button in its "running" colour, or the status pill while observing.
};

// Creates the child controls of the main window and remembers how each one is drawn.
class Controls {
public:
    void attach(HWND parent, HINSTANCE instance) {
        parent_ = parent;
        instance_ = instance;
    }

    HWND label(Tone tone = Tone::body, FontRole font = FontRole::regular, DWORD style = 0, const wchar_t* text = L"");
    HWND checkbox(int id);
    HWND drop_list(int id = 0, DWORD style = 0);
    HWND button(Look look, int id);
    HWND status_pill();
    HWND text_box(UINT limit, DWORD style = 0);
    HWND text_view();  // A read-only, scrollable, multiline pane.
    HWND list_view(int id, DWORD style);

    void set_tone(HWND control, Tone tone);
    Tone tone(HWND control) const;
    std::optional<Look> look(HWND control) const;
    ButtonState state(HWND control) const;
    void set_selected(HWND control, bool selected);
    void set_active(HWND control, bool active);

    // Sends every control its font, for example after a DPI change.
    void apply_fonts(const Theme& theme) const;

private:
    struct Entry {
        FontRole font = FontRole::regular;
        Tone tone = Tone::body;
        std::optional<Look> look;
        ButtonState state;
        bool padded = false;
    };

    HWND create(const wchar_t* type, const wchar_t* text, DWORD style, int id, Entry entry);
    Entry* find(HWND control);
    const Entry* find(HWND control) const;

    HWND parent_ = nullptr;
    HINSTANCE instance_ = nullptr;
    std::unordered_map<HWND, Entry> entries_;
};

// Moves child controls using 96-DPI layout units.
class Placer {
public:
    explicit Placer(const Scale& scale) : scale_(scale) {}
    void operator()(HWND control, int x, int y, int width, int height) const;
    const Scale& scale() const { return scale_; }

private:
    const Scale& scale_;
};

void show_controls(std::initializer_list<HWND> controls, bool visible);

}  // namespace neurovision::desktop
