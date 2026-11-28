#pragma once

#include "desktop/ui/style.hpp"

#include <windows.h>

#include <memory>
#include <type_traits>

namespace neurovision::desktop {

// Converts 96-DPI layout units into the window's pixels.
class Scale {
public:
    explicit Scale(UINT dpi = style::base_dpi) : dpi_(dpi) {}

    int operator()(int units) const { return MulDiv(units, static_cast<int>(dpi_), style::base_dpi); }
    int to_units(int pixels) const { return MulDiv(pixels, style::base_dpi, static_cast<int>(dpi_)); }
    UINT dpi() const { return dpi_; }

private:
    UINT dpi_;
};

enum class FontRole { regular, heading, display };

// Fonts, brushes and the header logo shared by every view.
class Theme {
public:
    explicit Theme(HINSTANCE instance);

    // Recreates the fonts and the logo for a new DPI.
    void set_dpi(UINT dpi);

    const Scale& scale() const { return scale_; }
    HFONT font(FontRole role) const;
    HICON logo() const { return logo_.get(); }
    HBRUSH background() const { return background_.get(); }
    HBRUSH header() const { return header_.get(); }
    HBRUSH panel() const { return panel_.get(); }
    HBRUSH card() const { return card_.get(); }

private:
    struct DeleteGdiObject {
        void operator()(void* object) const { DeleteObject(object); }
    };
    struct DestroyIconHandle {
        void operator()(HICON icon) const { DestroyIcon(icon); }
    };
    template <typename Handle>
    using Owned = std::unique_ptr<std::remove_pointer_t<Handle>, DeleteGdiObject>;

    struct Fonts {
        Owned<HFONT> regular, heading, display;
    };

    HINSTANCE instance_;
    Scale scale_;
    Fonts fonts_;
    Fonts retired_fonts_;  // Controls keep the old fonts until the views apply the new ones.
    std::unique_ptr<std::remove_pointer_t<HICON>, DestroyIconHandle> logo_;
    Owned<HBRUSH> background_, header_, panel_, card_;
};

}  // namespace neurovision::desktop
