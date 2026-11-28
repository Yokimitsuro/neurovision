#include "integrations/ui_structure.hpp"
#include "integrations/json_text.hpp"

// WIN32_LEAN_AND_MEAN leaves out OLE, which the UI Automation headers need first.
#include <ole2.h>
#include <UIAutomationClient.h>
#include <dwmapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <span>
#include <utility>

namespace neurovision {
namespace {

using Microsoft::WRL::ComPtr;
using Clock = std::chrono::steady_clock;

constexpr std::size_t windows_per_area = 3;
constexpr std::size_t children_per_element = 200;  // Bounds the cost of very long lists.
constexpr int deepest_level = 40;
constexpr std::size_t longest_text = 200;

struct Role {
    CONTROLTYPEID id;
    const wchar_t* name;
    bool interactive;  // Listed even without a name, because a client may want to act on it.
};

constexpr Role roles[]{
    {UIA_ButtonControlTypeId, L"button", true},           {UIA_CheckBoxControlTypeId, L"check box", true},
    {UIA_ComboBoxControlTypeId, L"combo box", true},      {UIA_EditControlTypeId, L"edit", true},
    {UIA_HyperlinkControlTypeId, L"link", true},          {UIA_ListItemControlTypeId, L"list item", true},
    {UIA_MenuItemControlTypeId, L"menu item", true},      {UIA_RadioButtonControlTypeId, L"radio button", true},
    {UIA_SliderControlTypeId, L"slider", true},           {UIA_SpinnerControlTypeId, L"spinner", true},
    {UIA_SplitButtonControlTypeId, L"split button", true}, {UIA_TabItemControlTypeId, L"tab", true},
    {UIA_TreeItemControlTypeId, L"tree item", true},      {UIA_ProgressBarControlTypeId, L"progress bar", true},
    {UIA_CalendarControlTypeId, L"calendar", false},      {UIA_DataGridControlTypeId, L"data grid", false},
    {UIA_DataItemControlTypeId, L"data item", false},     {UIA_DocumentControlTypeId, L"document", false},
    {UIA_GroupControlTypeId, L"group", false},            {UIA_HeaderControlTypeId, L"header", false},
    {UIA_HeaderItemControlTypeId, L"header item", false}, {UIA_ImageControlTypeId, L"image", false},
    {UIA_ListControlTypeId, L"list", false},              {UIA_MenuControlTypeId, L"menu", false},
    {UIA_MenuBarControlTypeId, L"menu bar", false},       {UIA_PaneControlTypeId, L"pane", false},
    {UIA_ScrollBarControlTypeId, L"scroll bar", false},   {UIA_SeparatorControlTypeId, L"separator", false},
    {UIA_StatusBarControlTypeId, L"status bar", false},   {UIA_TabControlTypeId, L"tab list", false},
    {UIA_TableControlTypeId, L"table", false},            {UIA_TextControlTypeId, L"text", false},
    {UIA_ThumbControlTypeId, L"thumb", false},            {UIA_TitleBarControlTypeId, L"title bar", false},
    {UIA_ToolBarControlTypeId, L"tool bar", false},       {UIA_ToolTipControlTypeId, L"tooltip", false},
    {UIA_TreeControlTypeId, L"tree", false},              {UIA_WindowControlTypeId, L"window", false},
    {UIA_CustomControlTypeId, L"custom", false},          {UIA_AppBarControlTypeId, L"app bar", false},
};

const Role* find_role(CONTROLTYPEID id) {
    const auto role = std::ranges::find(roles, id, &Role::id);
    return role == std::end(roles) ? nullptr : role;
}

bool empty(const RECT& rect) { return rect.right <= rect.left || rect.bottom <= rect.top; }

bool overlaps(const RECT& first, const RECT& second) {
    RECT both{};
    return IntersectRect(&both, &first, &second) != FALSE;
}

bool covers(const RECT& outer, const RECT& inner) {
    return outer.left <= inner.left && outer.top <= inner.top && outer.right >= inner.right && outer.bottom >= inner.bottom;
}

// Copies a UI Automation string, frees it and keeps it short.
std::wstring take(BSTR text) {
    std::wstring value = text ? std::wstring(text, SysStringLen(text)) : std::wstring{};
    SysFreeString(text);
    if (value.size() > longest_text) {
        value.resize(longest_text);
    }
    return value;
}

RECT window_bounds(HWND window) {
    RECT bounds{};
    if (FAILED(DwmGetWindowAttribute(window, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds)))) {
        GetWindowRect(window, &bounds);
    }
    return bounds;
}

std::wstring process_name(HWND window) {
    DWORD id = 0;
    GetWindowThreadProcessId(window, &id);
    const auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process) {
        return {};
    }
    std::wstring path(1024, L'\0');
    auto size = static_cast<DWORD>(path.size());
    const bool found = QueryFullProcessImageNameW(process, 0, path.data(), &size) != FALSE;
    CloseHandle(process);
    if (!found) {
        return {};
    }
    path.resize(size);
    return std::filesystem::path(path).filename().wstring();
}

// Windows a person could see over the area, front to back. The search stops at one that covers the whole
// area, because nothing behind it is visible there.
std::vector<HWND> windows_over(const RECT& area) {
    struct Search {
        RECT area;
        DWORD self;
        std::vector<HWND> found;
    } search{area, GetCurrentProcessId(), {}};
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        auto& search = *reinterpret_cast<Search*>(data);
        DWORD process = 0, cloaked = 0;
        GetWindowThreadProcessId(window, &process);
        const auto style = GetWindowLongPtrW(window, GWL_EXSTYLE);
        // Click-through overlays and untitled tool windows draw nothing a person reads.
        const bool overlay = (style & WS_EX_TRANSPARENT) || ((style & WS_EX_TOOLWINDOW) && !GetWindowTextLengthW(window));
        if (process == search.self || overlay || !IsWindowVisible(window) || IsIconic(window) ||
            (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)) {
            return TRUE;
        }
        const auto bounds = window_bounds(window);
        if (empty(bounds) || !overlaps(bounds, search.area)) {
            return TRUE;
        }
        search.found.push_back(window);
        return !covers(bounds, search.area) && search.found.size() < windows_per_area;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

class Walker {
public:
    Walker(IUIAutomation& automation, const UiQuery& query) : automation_(automation), query_(query) {
        deadline_ = Clock::now() + std::chrono::milliseconds(query.budget);
        automation.CreateCacheRequest(&cache_);
        automation.get_ControlViewWalker(&walker_);
        if (cache_) {
            for (const auto property : {UIA_NamePropertyId, UIA_ControlTypePropertyId, UIA_BoundingRectanglePropertyId,
                                        UIA_IsEnabledPropertyId, UIA_HasKeyboardFocusPropertyId, UIA_IsOffscreenPropertyId,
                                        UIA_IsPasswordPropertyId, UIA_ValueValuePropertyId}) {
                cache_->AddProperty(property);
            }
        }
    }

    bool exhausted() const { return listed_ >= query_.max_elements || Clock::now() >= deadline_; }

    void describe(HWND window, UiWindow& result) {
        ComPtr<IUIAutomationElement> root;
        if (!cache_ || !walker_ || FAILED(automation_.ElementFromHandleBuildCache(window, cache_.Get(), &root)) || !root) {
            return;
        }
        BSTR title = nullptr;
        root->get_CachedName(&title);
        result.title = take(title);
        std::vector<std::pair<ComPtr<IUIAutomationElement>, int>> pending{{root, 0}};
        while (!pending.empty()) {
            if (exhausted()) {
                result.truncated = true;
                return;
            }
            auto [element, depth] = std::move(pending.back());
            pending.pop_back();
            BOOL offscreen = FALSE;
            RECT bounds{};
            element->get_CachedIsOffscreen(&offscreen);
            element->get_CachedBoundingRectangle(&bounds);
            if (offscreen || (!empty(bounds) && !overlaps(bounds, query_.area))) {
                continue;  // Neither it nor its children can be seen in the area.
            }
            if (depth > 0) {
                list(*element.Get(), bounds, depth, result);
            }
            if (depth < deepest_level) {
                const auto children = children_of(*element.Get());
                for (auto child = children.rbegin(); child != children.rend(); ++child) {
                    pending.emplace_back(*child, depth + 1);
                }
            }
        }
    }

private:
    void list(IUIAutomationElement& element, const RECT& bounds, int depth, UiWindow& result) {
        CONTROLTYPEID type = 0;
        BOOL enabled = TRUE, focused = FALSE, password = FALSE;
        BSTR name = nullptr;
        element.get_CachedControlType(&type);
        element.get_CachedIsEnabled(&enabled);
        element.get_CachedHasKeyboardFocus(&focused);
        element.get_CachedIsPassword(&password);
        element.get_CachedName(&name);
        UiElement item;
        item.name = take(name);
        if (!password) {
            VARIANT value{};
            if (SUCCEEDED(element.GetCachedPropertyValue(UIA_ValueValuePropertyId, &value)) && value.vt == VT_BSTR) {
                item.value = take(SysAllocStringLen(value.bstrVal, SysStringLen(value.bstrVal)));
            }
            VariantClear(&value);
        }
        const auto* role = find_role(type);
        // Unnamed containers only add noise; their children are still visited.
        if (item.name.empty() && item.value.empty() && !(role && role->interactive)) {
            return;
        }
        item.role = role ? role->name : L"element";
        item.bounds = bounds;
        item.depth = depth;
        item.enabled = enabled != FALSE;
        item.focused = focused != FALSE;
        result.elements.push_back(std::move(item));
        ++listed_;
    }

    std::vector<ComPtr<IUIAutomationElement>> children_of(IUIAutomationElement& element) {
        std::vector<ComPtr<IUIAutomationElement>> children;
        ComPtr<IUIAutomationElement> child;
        walker_->GetFirstChildElementBuildCache(&element, cache_.Get(), &child);
        while (child && children.size() < children_per_element && Clock::now() < deadline_) {
            ComPtr<IUIAutomationElement> next;
            walker_->GetNextSiblingElementBuildCache(child.Get(), cache_.Get(), &next);
            children.push_back(std::move(child));
            child = std::move(next);
        }
        return children;
    }

    IUIAutomation& automation_;
    const UiQuery& query_;
    ComPtr<IUIAutomationCacheRequest> cache_;
    ComPtr<IUIAutomationTreeWalker> walker_;
    Clock::time_point deadline_;
    std::size_t listed_ = 0;
};

void write_rect(std::ostream& output, const RECT& rect) {
    output << '[' << rect.left << ',' << rect.top << ',' << rect.right << ',' << rect.bottom << ']';
}

}  // namespace

std::vector<UiWindow> describe_ui(const UiQuery& query) {
    ComPtr<IUIAutomation> automation;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation)))) {
        return {};
    }
    Walker walker(*automation.Get(), query);
    std::vector<UiWindow> result;
    const auto targets = query.window ? std::vector<HWND>{query.window} : windows_over(query.area);
    for (const auto window : targets) {
        if (walker.exhausted()) {
            break;
        }
        UiWindow described;
        described.process = process_name(window);
        described.bounds = window_bounds(window);
        walker.describe(window, described);
        result.push_back(std::move(described));
    }
    return result;
}

void write_ui_json(std::ostream& output, const std::vector<UiWindow>& windows) {
    output << "{\"windows\":[";
    for (std::size_t w = 0; w < windows.size(); ++w) {
        const auto& window = windows[w];
        output << (w ? ",{" : "{") << "\"title\":";
        write_json_text(output, window.title);
        output << ",\"process\":";
        write_json_text(output, window.process);
        output << ",\"bounds\":";
        write_rect(output, window.bounds);
        output << ",\"truncated\":" << (window.truncated ? "true" : "false") << ",\"elements\":[";
        for (std::size_t e = 0; e < window.elements.size(); ++e) {
            const auto& element = window.elements[e];
            output << (e ? ",{" : "{") << "\"role\":";
            write_json_text(output, element.role);
            output << ",\"name\":";
            write_json_text(output, element.name);
            if (!element.value.empty()) {
                output << ",\"value\":";
                write_json_text(output, element.value);
            }
            output << ",\"bounds\":";
            write_rect(output, element.bounds);
            output << ",\"depth\":" << element.depth << ",\"enabled\":" << (element.enabled ? "true" : "false")
                   << ",\"focused\":" << (element.focused ? "true" : "false") << '}';
        }
        output << "]}";
    }
    output << "]}";
}

}  // namespace neurovision
