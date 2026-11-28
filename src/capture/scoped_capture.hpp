#pragma once

#include "capture/windows_gpu.hpp"

#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace neurovision {

struct WindowTarget {
    HWND window;
    DWORD process;
    std::wstring title;
};

struct RegionTarget {
    HMONITOR monitor;
    RECT display;
    RECT selection;
    std::wstring device;
};

using ScopedTarget = std::variant<WindowTarget, RegionTarget>;

inline constexpr HRESULT window_closed = HRESULT_FROM_WIN32(ERROR_INVALID_WINDOW_HANDLE);
inline constexpr HRESULT display_changed = HRESULT_FROM_WIN32(ERROR_INVALID_MONITOR_HANDLE);
inline constexpr HRESULT scope_unavailable = HRESULT_FROM_WIN32(ERROR_NOT_SUPPORTED);

// Validates the original target and reports whether its window is temporarily hidden.
bool scope_visible(const ScopedTarget& target);

// Visible top-level windows of other processes that have a title, sorted by title.
std::vector<WindowTarget> capturable_windows();

class ScopedCapture {
public:
    static void initialize_thread();
    static void uninitialize_thread() noexcept;
    ScopedCapture(const Gpu& gpu, const ScopedTarget& target);
    ~ScopedCapture();
    ScopedCapture(const ScopedCapture&) = delete;
    ScopedCapture& operator=(const ScopedCapture&) = delete;

    ComPtr<ID3D11Texture2D> next();

private:
    struct Impl;
    std::unique_ptr<Impl> capture_;
};

}  // namespace neurovision
