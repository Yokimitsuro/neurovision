#include "capture/scoped_capture.hpp"

#include <dwmapi.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>

#include <algorithm>
#include <atomic>
#include <optional>

namespace neurovision {
namespace {

using namespace winrt::Windows::Graphics;
using namespace winrt::Windows::Graphics::Capture;
using namespace winrt::Windows::Graphics::DirectX;
using winrt::Windows::Foundation::Metadata::ApiInformation;
using winrt::Windows::Security::Authorization::AppCapabilityAccess::AppCapabilityAccessStatus;
using SurfaceAccess = ::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess;

bool contains(const RECT& outer, const RECT& inner) {
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right &&
           inner.bottom <= outer.bottom && inner.left < inner.right && inner.top < inner.bottom;
}

GraphicsCaptureItem make_item(const ScopedTarget& target) {
    if (!GraphicsCaptureSession::IsSupported()) {
        throw GraphicsError("Windows Graphics Capture is unavailable", scope_unavailable);
    }
    auto factory = winrt::get_activation_factory<GraphicsCaptureItem, IGraphicsCaptureItemInterop>();
    GraphicsCaptureItem item{nullptr};
    const auto iid = winrt::guid_of<IGraphicsCaptureItem>();
    if (const auto* window = std::get_if<WindowTarget>(&target)) {
        check(factory->CreateForWindow(window->window, iid, winrt::put_abi(item)), "Create window capture");
    } else {
        check(factory->CreateForMonitor(std::get<RegionTarget>(target).monitor, iid, winrt::put_abi(item)),
              "Create monitor backing the selected zone");
    }
    return item;
}

Direct3D11::IDirect3DDevice wrap_device(const Gpu& gpu) {
    ComPtr<IDXGIDevice> dxgi;
    check(gpu.device.As(&dxgi), "Get scoped capture DXGI device");
    winrt::com_ptr<::IInspectable> wrapped;
    check(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), wrapped.put()), "Wrap scoped capture device");
    return wrapped.as<Direct3D11::IDirect3DDevice>();
}

}  // namespace

std::vector<WindowTarget> capturable_windows() {
    std::vector<WindowTarget> windows;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        DWORD process = 0;
        DWORD cloaked = 0;
        GetWindowThreadProcessId(window, &process);
        DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
        const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        if (!process || process == GetCurrentProcessId() || cloaked || !IsWindowVisible(window) ||
            (style & WS_EX_TOOLWINDOW)) {
            return TRUE;
        }
        // For another process, GetWindowText copies the stored caption instead of sending WM_GETTEXT, so a
        // hung window cannot block this list. GetWindowTextLength gives no such guarantee.
        std::wstring title(512, L'\0');
        title.resize(GetWindowTextW(window, title.data(), static_cast<int>(title.size())));
        if (!title.empty()) {
            reinterpret_cast<std::vector<WindowTarget>*>(data)->push_back({window, process, std::move(title)});
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windows));
    std::ranges::sort(windows, [](const auto& a, const auto& b) {
        return CompareStringOrdinal(a.title.c_str(), -1, b.title.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });
    return windows;
}

bool scope_visible(const ScopedTarget& target) {
    if (const auto* window = std::get_if<WindowTarget>(&target)) {
        DWORD process = 0;
        if (!GetWindowThreadProcessId(window->window, &process) || process != window->process) {
            throw GraphicsError("The selected window closed", window_closed);
        }
        return IsWindowVisible(window->window) && !IsIconic(window->window);
    }
    const auto& region = std::get<RegionTarget>(target);
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(region.monitor, &info) || info.szDevice != region.device ||
        !EqualRect(&info.rcMonitor, &region.display) || !contains(info.rcMonitor, region.selection)) {
        throw GraphicsError("The monitor or selected zone changed", display_changed);
    }
    return true;
}

struct ScopedCapture::Impl {
    Impl(const Gpu& gpu, const ScopedTarget& target)
        : device(wrap_device(gpu)), item(make_item(target)), size(item.Size()), slice(gpu) {
        if (const auto* zone = std::get_if<RegionTarget>(&target)) {
            region = *zone;
            check_display(size);
        }
        if (size.Width <= 0 || size.Height <= 0) {
            throw GraphicsError("The selected source has no visible content", E_INVALIDARG);
        }
        closed_token = item.Closed(winrt::auto_revoke, [state = closed](const auto&, const auto&) { state->store(true); });
        pool = Direct3D11CaptureFramePool::CreateFreeThreaded(device, format, buffers, size);
        session = pool.CreateCaptureSession(item);
        if (ApiInformation::IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsCursorCaptureEnabled")) {
            session.IsCursorCaptureEnabled(false);
        }
        hide_border();
        session.StartCapture();
    }

    ~Impl() {
        try {
            if (session) session.Close();
            if (pool) pool.Close();
        } catch (const winrt::hresult_error&) {
            // A source can close before teardown reaches the capture session.
        }
    }

    // Windows 11 draws a yellow frame around captured content unless the app is allowed to omit it.
    // Earlier versions lack the property and keep the frame.
    void hide_border() {
        if (!ApiInformation::IsPropertyPresent(L"Windows.Graphics.Capture.GraphicsCaptureSession", L"IsBorderRequired")) {
            return;
        }
        try {
            const auto access = GraphicsCaptureAccess::RequestAccessAsync(GraphicsCaptureAccessKind::Borderless).get();
            if (access == AppCapabilityAccessStatus::Allowed) {
                session.IsBorderRequired(false);
            }
        } catch (const winrt::hresult_error&) {
            // The frame is cosmetic; capture continues with it.
        }
    }

    void check_display(const SizeInt32& content) const {
        const auto& bounds = region->display;
        if (content.Width != bounds.right - bounds.left || content.Height != bounds.bottom - bounds.top) {
            throw GraphicsError("Capture dimensions no longer match the selected monitor", display_changed);
        }
    }

    ComPtr<ID3D11Texture2D> next() {
        if (closed->load()) {
            throw GraphicsError("The selected source closed", region ? display_changed : window_closed);
        }
        const auto frame = pool.TryGetNextFrame();
        if (!frame) return {};
        const auto content = frame.ContentSize();
        if (region) check_display(content);
        if (content.Width <= 0 || content.Height <= 0) return {};
        if (content.Width != size.Width || content.Height != size.Height) {
            frame.Close();
            size = content;
            pool.Recreate(device, format, buffers, size);
            return {};
        }
        ComPtr<ID3D11Texture2D> source;
        const auto access = frame.Surface().as<SurfaceAccess>();
        check(access->GetInterface(IID_PPV_ARGS(source.GetAddressOf())), "Get scoped Direct3D texture");
        RECT area{0, 0, content.Width, content.Height};
        if (region) {
            area = region->selection;
            OffsetRect(&area, -region->display.left, -region->display.top);
        }
        return slice.copy(source.Get(), area);
    }

    static constexpr auto format = DirectXPixelFormat::B8G8R8A8UIntNormalized;
    static constexpr int buffers = 2;
    std::optional<RegionTarget> region;
    Direct3D11::IDirect3DDevice device{nullptr};
    GraphicsCaptureItem item{nullptr};
    SizeInt32 size{};
    TextureSlice slice;
    std::shared_ptr<std::atomic_bool> closed = std::make_shared<std::atomic_bool>(false);
    GraphicsCaptureItem::Closed_revoker closed_token;
    Direct3D11CaptureFramePool pool{nullptr};
    GraphicsCaptureSession session{nullptr};
};

void ScopedCapture::initialize_thread() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (const winrt::hresult_error& error) {
        throw GraphicsError("Initialize Windows Graphics Capture", error.code());
    }
}

void ScopedCapture::uninitialize_thread() noexcept {
    winrt::uninit_apartment();
}

ScopedCapture::ScopedCapture(const Gpu& gpu, const ScopedTarget& target) {
    try {
        capture_ = std::make_unique<Impl>(gpu, target);
    } catch (const winrt::hresult_error& error) {
        const auto code = error.code().value;
        throw GraphicsError("Open Windows Graphics Capture",
                            code == REGDB_E_CLASSNOTREG || code == E_NOINTERFACE ? scope_unavailable : code);
    }
}

ScopedCapture::~ScopedCapture() = default;

ComPtr<ID3D11Texture2D> ScopedCapture::next() {
    try {
        return capture_->next();
    } catch (const winrt::hresult_error& error) {
        throw GraphicsError("Read Windows Graphics Capture", error.code());
    }
}

}  // namespace neurovision
