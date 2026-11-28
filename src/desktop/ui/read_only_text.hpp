#pragma once

#include <windows.h>
#include <commctrl.h>

namespace neurovision::desktop {

// A multiline edit asks the dialog manager for every key, then posts WM_CLOSE to its parent on Esc and
// traps Tab. Read-only text panes need neither key, so the main window keeps its keyboard navigation.
inline LRESULT CALLBACK read_only_text_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                                 UINT_PTR, DWORD_PTR) {
    if (message == WM_GETDLGCODE) {
        return DefSubclassProc(window, message, wparam, lparam) & ~(DLGC_WANTALLKEYS | DLGC_WANTMESSAGE | DLGC_WANTTAB);
    }
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, read_only_text_procedure, 0);
    }
    return DefSubclassProc(window, message, wparam, lparam);
}

inline bool keep_dialog_keys(HWND read_only_edit) {
    return SetWindowSubclass(read_only_edit, read_only_text_procedure, 0, 0) != FALSE;
}

}  // namespace neurovision::desktop
