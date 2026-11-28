#include "desktop/ui/read_only_text.hpp"

#include <iostream>
#include <stdexcept>

namespace {

// Sends Esc through the dialog manager, as the app's message loop does, and reports whether the
// read-only pane asked its parent window to close.
bool escape_closes_parent(bool keep_keys) {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.lpfnWndProc = DefWindowProcW;
    type.hInstance = instance;
    type.lpszClassName = L"NeuroVisionKeyTest";
    RegisterClassW(&type);
    const auto parent = CreateWindowExW(WS_EX_CONTROLPARENT, type.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                                        0, 0, 200, 200, nullptr, nullptr, instance, nullptr);
    const auto pane = CreateWindowExW(0, L"EDIT", L"Evidence", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_MULTILINE |
                                      ES_READONLY, 0, 0, 100, 100, parent, nullptr, instance, nullptr);
    if (!parent || !pane || (keep_keys && !neurovision::desktop::keep_dialog_keys(pane))) {
        throw std::runtime_error("Unable to create the test windows");
    }
    MSG key{pane, WM_KEYDOWN, VK_ESCAPE, 0x00010001};
    if (!IsDialogMessageW(parent, &key)) {
        TranslateMessage(&key);
        DispatchMessageW(&key);
    }
    MSG posted{};
    const bool closed = PeekMessageW(&posted, parent, WM_CLOSE, WM_CLOSE, PM_REMOVE);
    DestroyWindow(parent);
    return closed;
}

}  // namespace

int main() {
    try {
        const bool unprotected = escape_closes_parent(false);
        const bool protected_pane = escape_closes_parent(true);
        std::cout << "Esc in an unprotected read-only pane " << (unprotected ? "closes" : "keeps") << " the window.\n";
        if (!protected_pane) return 0;
        std::cerr << "Esc in a read-only text pane must not close the main window.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}
