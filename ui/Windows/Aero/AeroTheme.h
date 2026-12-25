#pragma once

#include <windows.h>
#include <dwmapi.h>
#include <d2d1.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace BurnMail::Aero {

enum class GlassBackend {
    NativeWin7Frame,   // Real Windows 7 / Vista (DWM On Aero OR DWM Off Basic): 100% native OS titlebar & frame
    PureDwmBlurBehind, // Windows 10 / 11: crystal-clear noise-free DWM Gaussian blur (ACCENT_ENABLE_BLURBEHIND)
    SoftwareFallback   // Pure Direct2D layered Aero glass fallback
};

// How the Win10/11 self-drawn glass composites with what's behind the window.
// DWM's legacy blur radius is fixed by the OS (much stronger than Windows 7's),
// so we also offer a sharp "Clear" mode and Win7's "Enable transparency = off" Opaque mode.
enum class GlassBlurMode : int {
    SystemBlur = 0, // ACCENT_ENABLE_BLURBEHIND (OS-fixed strong Gaussian radius)
    Clear      = 1, // ACCENT_ENABLE_TRANSPARENTGRADIENT, fully transparent gradient (no blur)
    Opaque     = 2  // Windows 7 "Enable transparency" unchecked look
};
inline constexpr int kGlassBlurModeCount = 3;

inline bool SetAccentPolicy(HWND hwnd, int accent_state, int accent_flags, uint32_t gradient_abgr) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32 || !hwnd) return false;
    struct ACCENT_POLICY { int AccentState; int AccentFlags; uint32_t GradientColor; int AnimationId; };
    struct WINDOWCOMPOSITIONATTRIBDATA { int Attrib; void* pvData; SIZE_T cbData; };
    using SetWcaFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);
    auto fn = reinterpret_cast<SetWcaFn>(GetProcAddress(user32, "SetWindowCompositionAttribute"));
    if (!fn) return false;
    ACCENT_POLICY policy{ accent_state, accent_flags, gradient_abgr, 0 };
    WINDOWCOMPOSITIONATTRIBDATA data{ 19 /* WCA_ACCENT_POLICY */, &policy, sizeof(policy) };
    return fn(hwnd, &data) != FALSE;
}

inline bool ApplyGlassBlurMode(HWND hwnd, GlassBlurMode mode) {
    switch (mode) {
        case GlassBlurMode::SystemBlur: return SetAccentPolicy(hwnd, 3, 0, 0);          // ACCENT_ENABLE_BLURBEHIND
        case GlassBlurMode::Clear:      return SetAccentPolicy(hwnd, 2, 2, 0x00000000); // ACCENT_ENABLE_TRANSPARENTGRADIENT
        case GlassBlurMode::Opaque:     return SetAccentPolicy(hwnd, 0, 0, 0);          // ACCENT_DISABLED
    }
    return false;
}

inline bool EnablePureGaussianBlurBehind(HWND hwnd) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32 || !hwnd) return false;

    struct ACCENT_POLICY {
        int AccentState;
        int AccentFlags;
        int GradientColor;
        int AnimationId;
    };
    struct WINDOWCOMPOSITIONATTRIBDATA {
        int   Attrib;
        void* pvData;
        SIZE_T cbData;
    };

    using SetWcaFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);
    auto fn = reinterpret_cast<SetWcaFn>(GetProcAddress(user32, "SetWindowCompositionAttribute"));
    if (!fn) return false;

    // AccentState = 3 (ACCENT_ENABLE_BLURBEHIND): pure crystal-clear DWM Gaussian blur
    // WITHOUT Win11 Acrylic's milky white noise overlay!
    ACCENT_POLICY policy{};
    policy.AccentState = 3;
    policy.AccentFlags = 0;
    policy.GradientColor = 0;
    WINDOWCOMPOSITIONATTRIBDATA data{ 19 /* WCA_ACCENT_POLICY */, &policy, sizeof(policy) };
    return fn(hwnd, &data) != FALSE;
}

inline GlassBackend DetectGlassBackend() {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    DWORD major = 0, minor = 0;
    if (ntdll) {
        using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
        auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
        if (fn) {
            RTL_OSVERSIONINFOW vi{};
            vi.dwOSVersionInfoSize = sizeof(vi);
            if (fn(&vi) == 0) {
                major = vi.dwMajorVersion;
                minor = vi.dwMinorVersion;
            }
        }
    }

    if (major == 6 && (minor == 0 || minor == 1)) {
        return GlassBackend::NativeWin7Frame;
    }

    BOOL dwm_on = FALSE;
    DwmIsCompositionEnabled(&dwm_on);
    if (major >= 10 && dwm_on) {
        return GlassBackend::PureDwmBlurBehind;
    }
    return GlassBackend::SoftwareFallback;
}

inline D2D1_COLOR_F Hex(uint32_t rgb, float alpha = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        alpha
    );
}

inline D2D1_COLOR_F LerpColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return D2D1::ColorF(
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t
    );
}

inline float EaseAeroOut(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    float inv = 1.0f - t;
    return 1.0f - inv * inv * inv;
}

struct AeroTween {
    float value    = 0.0f;
    float target   = 0.0f;
    float start    = 0.0f;
    float elapsed  = 1.0f;
    float duration = 0.22f;

    void Snap(float v) { value = target = start = v; elapsed = duration; }
    void AnimateTo(float new_target, float dur_sec = 0.22f) {
        if (std::fabs(new_target - target) < 0.0005f && !IsRunning()) return;
        start = value;
        target = new_target;
        duration = std::max(0.01f, dur_sec);
        elapsed = 0.0f;
    }
    void Restart(float from, float to, float dur_sec = 0.28f) {
        start = value = from;
        target = to;
        duration = std::max(0.01f, dur_sec);
        elapsed = 0.0f;
    }
    bool Update(float dt) {
        if (elapsed >= duration) { value = target; return false; }
        elapsed = std::min(duration, elapsed + dt);
        value = start + (target - start) * EaseAeroOut(elapsed / duration);
        return elapsed < duration;
    }
    bool IsRunning() const { return elapsed < duration; }
};

struct SmoothScroll {
    float pos = 0.0f;
    float target = 0.0f;
    float max_pos = 0.0f;

    void AddDelta(float d) { target = std::clamp(target + d, 0.0f, max_pos); }
    void Clamp(float m) {
        max_pos = std::max(0.0f, m);
        target = std::clamp(target, 0.0f, max_pos);
        pos = std::clamp(pos, 0.0f, max_pos);
    }
    void JumpTo(float v) { pos = target = std::clamp(v, 0.0f, max_pos); }
    bool Update(float dt) {
        float diff = target - pos;
        if (std::fabs(diff) < 0.35f) { pos = target; return false; }
        pos += diff * (1.0f - std::exp(-15.0f * dt));
        return true;
    }
};

struct AeroGlassPreset {
    const wchar_t* name;
    uint32_t       glass_tint;   // Windows 7 ColorizationColor
    uint32_t       glass_deep;   // Afterglow richness
    uint32_t       glass_border; // Outer/inner dark glass rim
    uint32_t       cmd_top_hi;
    uint32_t       cmd_top_lo;
    uint32_t       cmd_bot_hi;
    uint32_t       cmd_bot_lo;
    uint32_t       accent;
    uint32_t       accent_dark;
    uint32_t       nav_bg;
    bool           dark_glass;
};

inline constexpr AeroGlassPreset kGlassPresets[] = {
    // 0: Classic Windows 7 Sky Aero Glass (perceptual match of real Win7 Sky: pale, airy, near-white blue)
    { L"Windows 7 Sky",  0xC4DDF8, 0xA6C8EE, 0x55779E, 0xF5F9FE, 0xE7F0FA, 0xD6E5F7, 0xE5EFFB, 0x1E6BB8, 0x0F4D8C, 0xF1F5FB, false },
    // 1: Windows Vista Aurora Glass
    { L"Vista Aurora",   0x4EC4B8, 0x247E76, 0x1E5E59, 0xF3FBFA, 0xE1F4F2, 0xCCEBE8, 0xDFF3F1, 0x168077, 0x0D5B54, 0xEFF7F6, false },
    // 2: Frost Crystal Glass
    { L"Frost Crystal",  0xBFD2E6, 0x7E96B0, 0x4E647B, 0xF9FBFD, 0xECF1F7, 0xDFE7F0, 0xEAEFF6, 0x2F669E, 0x1D4875, 0xF4F6F9, false },
    // 3: Vista Ultimate / Win7 Twilight Glass
    { L"Twilight Glass", 0x263C59, 0x0E1A2B, 0x101E30, 0xEDF3FA, 0xDCE7F4, 0xC9DBEE, 0xDAE7F6, 0x2674C4, 0x164E8A, 0xEEF3F9, true }
};

inline constexpr int kGlassPresetCount = static_cast<int>(sizeof(kGlassPresets) / sizeof(kGlassPresets[0]));

// Draws an authentic Windows 7 Aero glossy rectangle WITH optional bottom-center radial backlight glow!
// That bottom-center radial light bulb is THE optical secret that makes real Win7 buttons glow like liquid glass.
inline void DrawAeroGlossRect(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid,
    const D2D1_RECT_F& r,
    float radius,
    D2D1_COLOR_F top_hi,
    D2D1_COLOR_F top_lo,
    D2D1_COLOR_F bot_hi,
    D2D1_COLOR_F bot_lo,
    D2D1_COLOR_F outer_border,
    D2D1_COLOR_F inner_bevel,
    D2D1_COLOR_F bottom_glow = D2D1::ColorF(0, 0, 0, 0)
) {
    if (!rt || !solid || r.right <= r.left || r.bottom <= r.top) return;

    D2D1_GRADIENT_STOP stops[4] = {
        { 0.00f, top_hi },
        { 0.47f, top_lo },
        { 0.49f, bot_hi },
        { 1.00f, bot_lo }
    };
    ID2D1GradientStopCollection* sc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 4, &sc)) && sc) {
        ID2D1LinearGradientBrush* lgb = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.left, r.top), D2D1::Point2F(r.left, r.bottom)),
                sc, &lgb)) && lgb) {
            if (radius > 0.2f) rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), lgb);
            else rt->FillRectangle(r, lgb);
            lgb->Release();
        }
        sc->Release();
    }

    // Authentic Windows 7 bottom-center radial backlight glow!
    if (bottom_glow.a > 0.01f) {
        float cx = (r.left + r.right) * 0.5f;
        float rx = std::max(10.0f, (r.right - r.left) * 0.65f);
        float ry = std::max(8.0f, (r.bottom - r.top) * 0.72f);
        D2D1_GRADIENT_STOP gstops[3] = {
            { 0.00f, bottom_glow },
            { 0.55f, D2D1::ColorF(bottom_glow.r, bottom_glow.g, bottom_glow.b, bottom_glow.a * 0.42f) },
            { 1.00f, D2D1::ColorF(bottom_glow.r, bottom_glow.g, bottom_glow.b, 0.0f) }
        };
        ID2D1GradientStopCollection* gsc = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(gstops, 3, &gsc)) && gsc) {
            ID2D1RadialGradientBrush* rgb = nullptr;
            if (SUCCEEDED(rt->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, r.bottom), D2D1::Point2F(0, 0), rx, ry),
                    gsc, &rgb)) && rgb) {
                if (radius > 0.2f) rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), rgb);
                else rt->FillRectangle(r, rgb);
                rgb->Release();
            }
            gsc->Release();
        }
    }

    if (inner_bevel.a > 0.01f && (r.right - r.left) > 4.0f && (r.bottom - r.top) > 4.0f) {
        D2D1_RECT_F in = D2D1::RectF(r.left + 1.5f, r.top + 1.5f, r.right - 1.5f, r.bottom - 1.5f);
        solid->SetColor(inner_bevel);
        if (radius > 0.5f) rt->DrawRoundedRectangle(D2D1::RoundedRect(in, std::max(0.5f, radius - 1.0f), std::max(0.5f, radius - 1.0f)), solid, 1.0f);
        else rt->DrawRectangle(in, solid, 1.0f);
    }

    if (outer_border.a > 0.01f) {
        D2D1_RECT_F out = D2D1::RectF(r.left + 0.5f, r.top + 0.5f, r.right - 0.5f, r.bottom - 0.5f);
        solid->SetColor(outer_border);
        if (radius > 0.2f) rt->DrawRoundedRectangle(D2D1::RoundedRect(out, radius, radius), solid, 1.0f);
        else rt->DrawRectangle(out, solid, 1.0f);
    }
}

// Draws optical-grade translucent Windows 7 / Vista Aero Glass over pure DWM Gaussian Blur!
inline void DrawAeroWindowGlass(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid,
    float W,
    float H,
    float top_h,
    float frame_w,
    const AeroGlassPreset& p,
    GlassBackend backend,
    GlassBlurMode mode = GlassBlurMode::Clear
) {
    if (!rt || !solid || backend == GlassBackend::NativeWin7Frame) return;

    bool translucent = (backend == GlassBackend::PureDwmBlurBehind) && mode != GlassBlurMode::Opaque;

    // Windows 7 ColorizationColor default alpha is 0x6B (~42%). Clear mode gets a touch more tint
    // because the backdrop is sharp. Opaque mode = Win7 "Enable transparency" unchecked.
    float tint_alpha = 1.0f;
    if (translucent) {
        tint_alpha = (mode == GlassBlurMode::Clear) ? (p.dark_glass ? 0.32f : 0.42f)
                                                    : (p.dark_glass ? 0.24f : 0.32f);
    }
    D2D1_COLOR_F neutral = p.dark_glass ? Hex(0x2A323D) : Hex(0xE3E9F0);
    D2D1_COLOR_F c_top = Hex(p.glass_tint, tint_alpha);
    D2D1_COLOR_F c_bot = Hex(p.glass_tint, std::min(1.0f, tint_alpha * 1.08f));
    if (!translucent) {
        c_top = LerpColor(neutral, Hex(p.glass_tint), 0.62f);
        c_bot = LerpColor(neutral, Hex(p.glass_tint), 0.74f);
    }
    // Only a gentle shift toward the deeper afterglow color: keeps the glass saturated, never muddy.
    c_bot = LerpColor(c_bot, Hex(p.glass_deep, c_bot.a), 0.18f);

    auto fill_glass_region = [&](const D2D1_RECT_F& r) {
        if (r.right <= r.left || r.bottom <= r.top) return;
        D2D1_GRADIENT_STOP stops[2] = { { 0.00f, c_top }, { 1.00f, c_bot } };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
            ID2D1LinearGradientBrush* lgb = nullptr;
            // Gradient spans the caption band only; side/bottom frames clamp to the caption's bottom color
            if (SUCCEEDED(rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, std::max(1.0f, top_h))),
                    sc, &lgb)) && lgb) {
                rt->FillRectangle(r, lgb);
                lgb->Release();
            }
            sc->Release();
        }
    };

    fill_glass_region(D2D1::RectF(0.0f, 0.0f, W, top_h));
    if (frame_w > 0.5f) {
        fill_glass_region(D2D1::RectF(0.0f, top_h, frame_w, H));
        fill_glass_region(D2D1::RectF(W - frame_w, top_h, W, H));
        fill_glass_region(D2D1::RectF(frame_w, H - frame_w, W - frame_w, H));
    }

    // Authentic aero.msstyles soft diagonal frosted glass refraction & top specular sheen
    if (factory) {
        rt->PushAxisAlignedClip(D2D1::RectF(0.0f, 0.0f, W, top_h), D2D1_ANTIALIAS_MODE_ALIASED);
        // Subtle diagonal streaks only (strong white layers are what made it look milky)
        D2D1_GRADIENT_STOP refl_stops[6] = {
            { 0.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) },
            { 0.18f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.10f) },
            { 0.28f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) },
            { 0.52f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f) },
            { 0.72f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) },
            { 1.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.05f) }
        };
        ID2D1GradientStopCollection* sc = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(refl_stops, 6, &sc)) && sc) {
            ID2D1LinearGradientBrush* lgb = nullptr;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(W * 0.85f, top_h * 3.0f)),
                    sc, &lgb)) && lgb) {
                rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, W, top_h), lgb);
                lgb->Release();
            }
            sc->Release();
        }
        // Iconic 50% glass upper sheen fading gently downward
        D2D1_GRADIENT_STOP sheen_stops[3] = {
            { 0.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f) },
            { 0.45f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.04f) },
            { 1.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) }
        };
        if (SUCCEEDED(rt->CreateGradientStopCollection(sheen_stops, 3, &sc)) && sc) {
            ID2D1LinearGradientBrush* lgb = nullptr;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, top_h * 0.72f)),
                    sc, &lgb)) && lgb) {
                rt->FillRectangle(D2D1::RectF(0.0f, 0.0f, W, top_h * 0.72f), lgb);
                lgb->Release();
            }
            sc->Release();
        }
        rt->PopAxisAlignedClip();
    }

    if (frame_w > 0.5f) {
        // Outer double glass rim: dark glass edge + bright specular white bevel
        solid->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.76f));
        rt->DrawRectangle(D2D1::RectF(1.5f, 1.5f, W - 1.5f, H - 1.5f), solid, 1.0f);
        solid->SetColor(Hex(p.glass_border, 0.86f));
        rt->DrawRectangle(D2D1::RectF(0.5f, 0.5f, W - 0.5f, H - 0.5f), solid, 1.0f);

        // Recessed inner client cavity rim (bright white outer + crisp dark inner glass ledge)
        D2D1_RECT_F cav = D2D1::RectF(frame_w - 0.5f, top_h - 0.5f, W - frame_w + 0.5f, H - frame_w + 0.5f);
        solid->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.72f));
        rt->DrawRectangle(D2D1::RectF(cav.left - 1.0f, cav.top - 1.0f, cav.right + 1.0f, cav.bottom + 1.0f), solid, 1.0f);
        solid->SetColor(Hex(p.glass_border, 0.78f));
        rt->DrawRectangle(cav, solid, 1.0f);
    }
}

// Multi-pass soft Gaussian radial white glow behind Aero glass title text (like DrawThemeTextEx DTT_GLOWSIZE=12)
inline void DrawAeroTextGlow(ID2D1RenderTarget* rt, float cx, float cy, float rx, float ry, float strength = 0.85f) {
    if (!rt) return;
    D2D1_GRADIENT_STOP stops[4] = {
        { 0.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, strength) },
        { 0.42f, D2D1::ColorF(1.0f, 1.0f, 1.0f, strength * 0.62f) },
        { 0.74f, D2D1::ColorF(1.0f, 1.0f, 1.0f, strength * 0.22f) },
        { 1.00f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.00f) }
    };
    ID2D1GradientStopCollection* sc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 4, &sc)) && sc) {
        ID2D1RadialGradientBrush* rgb = nullptr;
        if (SUCCEEDED(rt->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry),
                sc, &rgb)) && rgb) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), rgb);
            rgb->Release();
        }
        sc->Release();
    }
}

// Authentic Windows 7 Aero Glass Caption Cluster with:
// 1. Soft outer cyan / ruby-red halo bleeding onto the surrounding glass title bar on hover!
// 2. Bottom-center illuminated radial backlight inside each button!
// 3. Flush-top 0px / bottom 3.5px unified glass housing!
inline void DrawAeroCaptionCluster(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid,
    const D2D1_RECT_F rects[3],
    const float glow[3],
    bool maximized,
    const AeroGlassPreset& p
) {
    if (!factory || !rt || !solid) return;
    float left  = rects[0].left;
    float right = rects[2].right;
    float top   = rects[0].top;
    float bot   = rects[0].bottom;
    float rad   = 3.5f;

    // 1. OUTER LUMINOUS HALO BLOOM spilling onto the Aero Glass bar around hovered caption buttons!
    for (int i = 0; i < 3; ++i) {
        if (glow[i] <= 0.01f) continue;
        float cx = (rects[i].left + rects[i].right) * 0.5f;
        float cy = (rects[i].top + rects[i].bottom) * 0.5f + 2.0f;
        float rx = (rects[i].right - rects[i].left) * 0.95f;
        float ry = 22.0f;
        D2D1_COLOR_F halo = (i == 2)
            ? Hex(0xFF3A24, 0.58f * glow[i])  // Ruby-red outer bloom!
            : Hex(0x56D0FF, 0.55f * glow[i]); // Icy-cyan outer bloom!
        D2D1_GRADIENT_STOP hstops[3] = {
            { 0.00f, halo },
            { 0.50f, D2D1::ColorF(halo.r, halo.g, halo.b, halo.a * 0.35f) },
            { 1.00f, D2D1::ColorF(halo.r, halo.g, halo.b, 0.0f) }
        };
        ID2D1GradientStopCollection* hsc = nullptr;
        if (SUCCEEDED(rt->CreateGradientStopCollection(hstops, 3, &hsc)) && hsc) {
            ID2D1RadialGradientBrush* hrgb = nullptr;
            if (SUCCEEDED(rt->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, cy), D2D1::Point2F(0, 0), rx, ry),
                    hsc, &hrgb)) && hrgb) {
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), rx, ry), hrgb);
                hrgb->Release();
            }
            hsc->Release();
        }
    }

    ID2D1PathGeometry* cluster_geo = nullptr;
    if (FAILED(factory->CreatePathGeometry(&cluster_geo)) || !cluster_geo) return;
    {
        ID2D1GeometrySink* sink = nullptr;
        if (SUCCEEDED(cluster_geo->Open(&sink)) && sink) {
            sink->BeginFigure(D2D1::Point2F(left, top), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(D2D1::Point2F(right, top));
            sink->AddLine(D2D1::Point2F(right, bot - rad));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(right - rad, bot), D2D1::SizeF(rad, rad), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->AddLine(D2D1::Point2F(left + rad, bot));
            sink->AddArc(D2D1::ArcSegment(D2D1::Point2F(left, bot - rad), D2D1::SizeF(rad, rad), 0.0f,
                D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            sink->Release();
        }
    }

    ID2D1Layer* layer = nullptr;
    if (SUCCEEDED(rt->CreateLayer(nullptr, &layer)) && layer) {
        rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), cluster_geo), layer);

        // Windows 7 caption faces (matched to a real Win7 screenshot): no hard 50% plastic split.
        // Bright translucent upper glass -> soft darker "horizon" band at ~58% -> light bounce at the bottom,
        // plus a radial backlight rising from the bottom edge. Min/Max stay translucent so the glass tint shows.
        auto draw_face = [&](const D2D1_RECT_F& r, const D2D1_COLOR_F (&c)[5], D2D1_COLOR_F bulb, float hl) {
            D2D1_GRADIENT_STOP st[5] = {
                { 0.00f, c[0] }, { 0.46f, c[1] }, { 0.56f, c[2] }, { 0.72f, c[3] }, { 1.00f, c[4] }
            };
            ID2D1GradientStopCollection* sc = nullptr;
            if (SUCCEEDED(rt->CreateGradientStopCollection(st, 5, &sc)) && sc) {
                ID2D1LinearGradientBrush* lgb = nullptr;
                if (SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.left, r.top), D2D1::Point2F(r.left, r.bottom)),
                        sc, &lgb)) && lgb) {
                    rt->FillRectangle(r, lgb);
                    lgb->Release();
                }
                sc->Release();
            }
            if (bulb.a > 0.01f) {
                float cx = (r.left + r.right) * 0.5f;
                D2D1_GRADIENT_STOP gs[3] = {
                    { 0.00f, bulb },
                    { 0.55f, D2D1::ColorF(bulb.r, bulb.g, bulb.b, bulb.a * 0.40f) },
                    { 1.00f, D2D1::ColorF(bulb.r, bulb.g, bulb.b, 0.0f) }
                };
                ID2D1GradientStopCollection* gsc = nullptr;
                if (SUCCEEDED(rt->CreateGradientStopCollection(gs, 3, &gsc)) && gsc) {
                    ID2D1RadialGradientBrush* rgb = nullptr;
                    if (SUCCEEDED(rt->CreateRadialGradientBrush(
                            D2D1::RadialGradientBrushProperties(D2D1::Point2F(cx, r.bottom + 1.0f), D2D1::Point2F(0, 0),
                                (r.right - r.left) * 0.55f, (r.bottom - r.top) * 0.62f),
                            gsc, &rgb)) && rgb) {
                        rt->FillRectangle(r, rgb);
                        rgb->Release();
                    }
                    gsc->Release();
                }
            }
            // Faint 1px inner glass highlight (top + sides), not a framed box
            solid->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, hl));
            rt->DrawLine(D2D1::Point2F(r.left + 1.0f, r.top + 1.5f), D2D1::Point2F(r.right - 1.0f, r.top + 1.5f), solid, 1.0f);
            solid->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, hl * 0.6f));
            rt->DrawLine(D2D1::Point2F(r.left + 1.5f, r.top + 1.0f), D2D1::Point2F(r.left + 1.5f, r.bottom - 1.0f), solid, 1.0f);
            rt->DrawLine(D2D1::Point2F(r.right - 1.5f, r.top + 1.0f), D2D1::Point2F(r.right - 1.5f, r.bottom - 1.0f), solid, 1.0f);
        };

        for (int i = 0; i < 2; ++i) {
            float g = glow[i];
            const D2D1_COLOR_F c[5] = {
                LerpColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.66f), Hex(0xD4EFFC, 0.96f), g),
                LerpColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.44f), Hex(0x8CCFF3, 0.96f), g),
                LerpColor(Hex(p.glass_deep, 0.34f),             Hex(0x2C8CD2, 0.97f), g),
                LerpColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f), Hex(0x3EA6E6, 0.97f), g),
                LerpColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.50f), Hex(0x7CE4FF, 0.98f), g)
            };
            draw_face(rects[i], c, LerpColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.30f), Hex(0xAEF6FF, 0.90f), g), 0.34f + 0.26f * g);
        }
        {
            float g = glow[2];
            const D2D1_COLOR_F c[5] = {
                LerpColor(Hex(0xF0B4A6, 0.97f), Hex(0xF7B9AB), g),
                LerpColor(Hex(0xE0806C, 0.97f), Hex(0xEF8068), g),
                LerpColor(Hex(0xC8361C, 0.98f), Hex(0xD8280E), g),
                LerpColor(Hex(0xD4503A, 0.98f), Hex(0xE8482C), g),
                LerpColor(Hex(0xF09A86, 0.98f), Hex(0xFFA474), g)
            };
            draw_face(rects[2], c, LerpColor(Hex(0xFFC4AE, 0.45f), Hex(0xFFC88E, 0.95f), g), 0.32f + 0.28f * g);
        }

        solid->SetColor(D2D1::ColorF(0.10f, 0.12f, 0.16f, 0.62f));
        rt->DrawLine(D2D1::Point2F(rects[1].left, top), D2D1::Point2F(rects[1].left, bot), solid, 1.0f);
        rt->DrawLine(D2D1::Point2F(rects[2].left, top), D2D1::Point2F(rects[2].left, bot), solid, 1.0f);

        rt->PopLayer();
        layer->Release();
    }

    // Crisp outer glass housing border (dark smoky rim like Win7)
    solid->SetColor(LerpColor(Hex(p.glass_border, 0.86f), D2D1::ColorF(0.10f, 0.12f, 0.16f, 0.80f), 0.45f));
    rt->DrawGeometry(cluster_geo, solid, 1.0f);
    cluster_geo->Release();

    for (int i = 0; i < 3; ++i) {
        float cx = (rects[i].left + rects[i].right) * 0.5f;
        float cy = (rects[i].top + rects[i].bottom) * 0.5f;
        // Windows 7: all caption glyphs are white with a crisp dark outline
        D2D1_COLOR_F fg = Hex(0xFFFFFF);
        D2D1_COLOR_F sh = (i == 2) ? Hex(0x5A0D06, 0.70f) : Hex(0x15283E, 0.72f);

        auto draw_glyph = [&](float ox, float oy, D2D1_COLOR_F col) {
            solid->SetColor(col);
            if (i == 0) {
                rt->DrawLine(D2D1::Point2F(cx - 4.0f + ox, cy + 2.5f + oy), D2D1::Point2F(cx + 4.0f + ox, cy + 2.5f + oy), solid, 1.8f);
            } else if (i == 1) {
                if (maximized) {
                    rt->DrawRectangle(D2D1::RectF(cx - 4.0f + ox, cy - 2.0f + oy, cx + 2.5f + ox, cy + 4.0f + oy), solid, 1.3f);
                    rt->DrawLine(D2D1::Point2F(cx - 2.0f + ox, cy - 4.0f + oy), D2D1::Point2F(cx + 4.0f + ox, cy - 4.0f + oy), solid, 1.3f);
                    rt->DrawLine(D2D1::Point2F(cx + 4.0f + ox, cy - 4.0f + oy), D2D1::Point2F(cx + 4.0f + ox, cy + 2.0f + oy), solid, 1.3f);
                } else {
                    rt->DrawRectangle(D2D1::RectF(cx - 4.2f + ox, cy - 3.6f + oy, cx + 4.2f + ox, cy + 3.6f + oy), solid, 1.35f);
                    rt->FillRectangle(D2D1::RectF(cx - 4.2f + ox, cy - 3.6f + oy, cx + 4.2f + ox, cy - 1.6f + oy), solid);
                }
            } else {
                rt->DrawLine(D2D1::Point2F(cx - 4.2f + ox, cy - 3.8f + oy), D2D1::Point2F(cx + 4.2f + ox, cy + 3.8f + oy), solid, 1.85f);
                rt->DrawLine(D2D1::Point2F(cx + 4.2f + ox, cy - 3.8f + oy), D2D1::Point2F(cx - 4.2f + ox, cy + 3.8f + oy), solid, 1.85f);
            }
        };
        draw_glyph(-1.0f, 0.0f, sh);
        draw_glyph( 1.0f, 0.0f, sh);
        draw_glyph( 0.0f, -1.0f, sh);
        draw_glyph( 0.0f, 1.0f, sh);
        draw_glyph( 0.0f, 0.0f, fg);
    }
}

// Authentic Windows 7 Glossy Scrollbar with 3 embossed center grip lines!
inline void DrawAeroScrollbar(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid,
    float x,
    float y,
    float w,
    float h,
    float scroll_pos,
    float max_scroll,
    float content_h,
    bool hovered
) {
    if (!rt || !solid || max_scroll <= 1.0f || h < 36.0f) return;

    // Subtle silver vertical track
    D2D1_GRADIENT_STOP tstops[2] = { { 0.0f, Hex(0xEAEAEA) }, { 1.0f, Hex(0xF6F6F6) } };
    ID2D1GradientStopCollection* tsc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(tstops, 2, &tsc)) && tsc) {
        ID2D1LinearGradientBrush* lgb = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x + w, y)),
                tsc, &lgb)) && lgb) {
            rt->FillRectangle(D2D1::RectF(x, y, x + w, y + h), lgb);
            lgb->Release();
        }
        tsc->Release();
    }
    solid->SetColor(Hex(0xDCDCDC));
    rt->DrawLine(D2D1::Point2F(x + 0.5f, y), D2D1::Point2F(x + 0.5f, y + h), solid, 1.0f);

    float ratio = std::clamp(h / std::max(h + max_scroll, content_h), 0.12f, 0.9f);
    float thumb_h = std::max(28.0f, (h - 6.0f) * ratio);
    float thumb_y = y + 3.0f + (h - 6.0f - thumb_h) * (scroll_pos / max_scroll);
    D2D1_RECT_F tr = D2D1::RectF(x + 2.0f, thumb_y, x + w - 2.0f, thumb_y + thumb_h);

    // Classic horizontal 2-stage Windows 7 glossy silver/sky-blue scrollbar thumb!
    D2D1_GRADIENT_STOP sstops[4] = {
        { 0.00f, hovered ? Hex(0xE8F6FE) : Hex(0xF5F7FA) },
        { 0.48f, hovered ? Hex(0xCBEBFC) : Hex(0xE3E8EF) },
        { 0.50f, hovered ? Hex(0xA6DCFA) : Hex(0xCFD7E2) },
        { 1.00f, hovered ? Hex(0xC2E8FC) : Hex(0xDEE4EC) }
    };
    ID2D1GradientStopCollection* ssc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(sstops, 4, &ssc)) && ssc) {
        ID2D1LinearGradientBrush* lgb = nullptr;
        if (SUCCEEDED(rt->CreateLinearGradientBrush(
                D2D1::LinearGradientBrushProperties(D2D1::Point2F(tr.left, tr.top), D2D1::Point2F(tr.right, tr.top)),
                ssc, &lgb)) && lgb) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(tr, 2.0f, 2.0f), lgb);
            lgb->Release();
        }
        ssc->Release();
    }
    solid->SetColor(hovered ? Hex(0x3C7FB1) : Hex(0x9FB0C4));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(tr, 2.0f, 2.0f), solid, 1.0f);

    // 3 classic Windows 7 embossed grip lines at thumb center
    float mid = (tr.top + tr.bottom) * 0.5f;
    for (int g = -1; g <= 1; ++g) {
        float gy = mid + static_cast<float>(g) * 3.0f;
        solid->SetColor(hovered ? Hex(0x4E87B5) : Hex(0x8899AD));
        rt->DrawLine(D2D1::Point2F(tr.left + 2.5f, gy), D2D1::Point2F(tr.right - 2.5f, gy), solid, 1.0f);
        solid->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.7f));
        rt->DrawLine(D2D1::Point2F(tr.left + 2.5f, gy + 1.0f), D2D1::Point2F(tr.right - 2.5f, gy + 1.0f), solid, 1.0f);
    }
}

inline void DrawAeroOrb(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid,
    float cx,
    float cy,
    float radius,
    uint32_t core_rgb,
    uint32_t edge_rgb,
    float alpha = 1.0f
) {
    if (!rt || !solid || radius <= 0.5f) return;
    D2D1_GRADIENT_STOP stops[2] = {
        { 0.0f, Hex(core_rgb, alpha) },
        { 1.0f, Hex(edge_rgb, alpha) }
    };
    ID2D1GradientStopCollection* sc = nullptr;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &sc)) && sc) {
        ID2D1RadialGradientBrush* rgb = nullptr;
        if (SUCCEEDED(rt->CreateRadialGradientBrush(
                D2D1::RadialGradientBrushProperties(
                    D2D1::Point2F(cx, cy + radius * 0.25f),
                    D2D1::Point2F(0.0f, 0.0f),
                    radius * 1.15f, radius * 1.15f),
                sc, &rgb)) && rgb) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), rgb);
            rgb->Release();
        }
        sc->Release();
    }
    solid->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.58f * alpha));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy - radius * 0.34f), radius * 0.64f, radius * 0.36f), solid);
    solid->SetColor(Hex(edge_rgb, 0.75f * alpha));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius - 0.5f, radius - 0.5f), solid, 0.9f);
}

} // namespace BurnMail::Aero
