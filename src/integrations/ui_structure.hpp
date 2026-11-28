#pragma once

#include "vision/perception.hpp"

#include <windows.h>

#include <ostream>
#include <string>
#include <vector>

namespace neurovision {

// One accessible element, as Windows UI Automation reports it.
struct UiElement {
    std::wstring role;   // Control type, such as button, edit or list item.
    std::wstring name;
    std::wstring value;  // Text of edits and similar controls; never filled for password fields.
    RECT bounds{};       // Physical desktop pixels.
    int depth = 0;       // Levels below the window.
    bool enabled = true;
    bool focused = false;
};

struct UiWindow {
    std::wstring title;
    std::wstring process;  // Executable name.
    RECT bounds{};
    std::vector<UiElement> elements;
    bool truncated = false;  // The element limit or the time budget ended the walk.
};

struct UiQuery {
    RECT area{};            // Desktop rectangle in physical pixels; elements outside it are skipped.
    HWND window = nullptr;  // When set, only this window is described.
    std::size_t max_elements = 150;
    Milliseconds budget = 2500;
};

// Describes the elements that UI Automation exposes in an area of the desktop: the given window, or the
// topmost visible windows that cover the area. Call it from a thread that initialized COM.
std::vector<UiWindow> describe_ui(const UiQuery& query);

void write_ui_json(std::ostream& output, const std::vector<UiWindow>& windows);

}  // namespace neurovision
