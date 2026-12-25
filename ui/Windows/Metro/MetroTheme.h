#pragma once

#include <d2d1.h>
#include <cstdint>

namespace BurnMail::Metro {

inline D2D1_COLOR_F HexColor(uint32_t rgb, float alpha = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        alpha
    );
}

inline D2D1_COLOR_F LerpColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    if (t <= 0.0f) return a;
    if (t >= 1.0f) return b;
    return D2D1::ColorF(
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t
    );
}

struct MetroAccentPreset {
    const wchar_t* name;
    uint32_t       primary;      // Main Metro tile & unread bar color
    uint32_t       nav_bg;       // Left navigation rail solid Metro color (Light mode)
    uint32_t       nav_hover;    // Left rail hover block
    uint32_t       nav_selected; // Left rail active item block
    uint32_t       accent_light; // Highlight / focus border
};

inline constexpr MetroAccentPreset kAccentPresets[] = {
    { L"Mail Blue",   0x0072C6, 0x005A9E, 0x106EBE, 0x0072C6, 0x2B88D8 },
    { L"Metro Teal",  0x008299, 0x006475, 0x00758A, 0x008299, 0x00A0B1 },
    { L"Purple",      0x5133AB, 0x3E2585, 0x4A2E9C, 0x5133AB, 0x7658D1 },
    { L"Magenta",     0xAC193D, 0x85122E, 0x991636, 0xAC193D, 0xD24726 },
    { L"Emerald",     0x008A00, 0x006600, 0x007800, 0x008A00, 0x00A600 },
    { L"Metro Slate", 0x2E2E2E, 0x1D1D1D, 0x2A2A2A, 0x3A3A3A, 0x0072C6 }
};

inline constexpr int kAccentPresetCount = static_cast<int>(sizeof(kAccentPresets) / sizeof(kAccentPresets[0]));

struct MetroPalette {
    D2D1_COLOR_F window_border;
    D2D1_COLOR_F nav_bg;
    D2D1_COLOR_F nav_hover;
    D2D1_COLOR_F nav_selected;
    D2D1_COLOR_F nav_text;
    D2D1_COLOR_F nav_text_muted;

    D2D1_COLOR_F list_bg;
    D2D1_COLOR_F list_hover;
    D2D1_COLOR_F list_selected;
    D2D1_COLOR_F list_divider;

    D2D1_COLOR_F reading_bg;
    D2D1_COLOR_F paper_bg;
    D2D1_COLOR_F text_primary;
    D2D1_COLOR_F text_secondary;
    D2D1_COLOR_F text_muted;

    D2D1_COLOR_F accent;
    D2D1_COLOR_F accent_hover;
    D2D1_COLOR_F appbar_bg;
    D2D1_COLOR_F appbar_fg;
    D2D1_COLOR_F flyout_bg;
    D2D1_COLOR_F flyout_border;
    D2D1_COLOR_F input_bg;
    D2D1_COLOR_F input_border;

    COLORREF     edit_bg_rgb;
    COLORREF     edit_fg_rgb;
};

inline MetroPalette BuildPalette(int accent_idx, bool dark_mode) {
    if (accent_idx < 0 || accent_idx >= kAccentPresetCount) accent_idx = 0;
    const auto& a = kAccentPresets[accent_idx];

    MetroPalette p{};
    p.accent        = HexColor(a.primary);
    p.accent_hover  = HexColor(a.accent_light);
    p.window_border = HexColor(a.primary);

    if (!dark_mode) {
        // Authentic Windows 8.1 Mail Light Mode: bold colored left rail + crisp flat white panes
        p.nav_bg         = HexColor(a.nav_bg);
        p.nav_hover      = HexColor(a.nav_hover);
        p.nav_selected   = HexColor(a.nav_selected);
        p.nav_text       = HexColor(0xFFFFFF);
        p.nav_text_muted = HexColor(0xFFFFFF, 0.72f);

        p.list_bg        = HexColor(0xF5F5F5);
        p.list_hover     = HexColor(0xE8E8E8);
        p.list_selected  = HexColor(a.primary, 0.14f);
        p.list_divider   = HexColor(0xDEDEDE);

        p.reading_bg     = HexColor(0xFFFFFF);
        p.paper_bg       = HexColor(0xFFFFFF);
        p.text_primary   = HexColor(0x1B1B1B);
        p.text_secondary = HexColor(0x555555);
        p.text_muted     = HexColor(0x767676);

        p.appbar_bg      = HexColor(0x1D1D1D);
        p.appbar_fg      = HexColor(0xFFFFFF);
        p.flyout_bg      = HexColor(0xFFFFFF);
        p.flyout_border  = HexColor(a.primary);
        p.input_bg       = HexColor(0xFFFFFF);
        p.input_border   = HexColor(0xBABABA);

        p.edit_bg_rgb    = RGB(255, 255, 255);
        p.edit_fg_rgb    = RGB(27, 27, 27);
    } else {
        // Authentic Windows 8 Metro Dark Chrome (Modern UI Dark)
        p.nav_bg         = HexColor(0x161616);
        p.nav_hover      = HexColor(0x262626);
        p.nav_selected   = HexColor(a.primary);
        p.nav_text       = HexColor(0xFFFFFF);
        p.nav_text_muted = HexColor(0xFFFFFF, 0.65f);

        p.list_bg        = HexColor(0x1D1D1D);
        p.list_hover     = HexColor(0x2A2A2A);
        p.list_selected  = HexColor(a.primary, 0.30f);
        p.list_divider   = HexColor(0x2E2E2E);

        p.reading_bg     = HexColor(0x111111);
        p.paper_bg       = HexColor(0xFFFFFF);
        p.text_primary   = HexColor(0xF2F2F2);
        p.text_secondary = HexColor(0xB8B8B8);
        p.text_muted     = HexColor(0x888888);

        p.appbar_bg      = HexColor(a.nav_bg);
        p.appbar_fg      = HexColor(0xFFFFFF);
        p.flyout_bg      = HexColor(0x1B1B1B);
        p.flyout_border  = HexColor(a.primary);
        p.input_bg       = HexColor(0x242424);
        p.input_border   = HexColor(0x555555);

        p.edit_bg_rgb    = RGB(36, 36, 36);
        p.edit_fg_rgb    = RGB(242, 242, 242);
    }
    return p;
}

} // namespace BurnMail::Metro
