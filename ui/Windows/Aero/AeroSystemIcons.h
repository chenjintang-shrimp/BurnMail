#pragma once

#include "AeroIcons.h"

#include <windows.h>
#include <shellapi.h>
#include <wincodec.h>
#include <d2d1.h>

#include <string>
#include <unordered_map>

namespace BurnMail::Aero {

// Loads real Microsoft Windows system icons via SHGetStockIconInfo / ExtractIconExW
// (on Windows 7/Vista these are the genuine original glossy Windows 7 Aero icons;
// on Windows 10/11 you can also drop an optional `win7_shell32.dll` / `win7_imageres.dll`
// next to BurnMail.Aero.exe to use genuine Windows 7 icons without bundling copyrighted files!)
class AeroSystemIcons {
public:
    AeroSystemIcons() = default;
    ~AeroSystemIcons() { ReleaseAll(); }

    AeroSystemIcons(const AeroSystemIcons&) = delete;
    AeroSystemIcons& operator=(const AeroSystemIcons&) = delete;

    void Initialize(ID2D1RenderTarget* rt) {
        ReleaseAll();
        if (!rt) return;

        IWICImagingFactory* wic = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(&wic))) || !wic) {
            return;
        }

        // Check if user placed optional local Win7 icon DLLs next to the exe
        wchar_t exe_dir[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exe_dir, MAX_PATH);
        std::wstring dir(exe_dir);
        auto slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) dir.resize(slash + 1);

        std::wstring shell_dll = dir + L"win7_shell32.dll";
        if (GetFileAttributesW(shell_dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
            shell_dll = L"shell32.dll";
        }
        std::wstring imageres_dll = dir + L"win7_imageres.dll";
        if (GetFileAttributesW(imageres_dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
            imageres_dll = L"imageres.dll";
        }

        auto load_hicon = [&](AeroIconKind kind, HICON hicon) {
            if (!hicon) return;
            IWICBitmap* wic_bmp = nullptr;
            if (SUCCEEDED(wic->CreateBitmapFromHICON(hicon, &wic_bmp)) && wic_bmp) {
                IWICFormatConverter* conv = nullptr;
                if (SUCCEEDED(wic->CreateFormatConverter(&conv)) && conv) {
                    if (SUCCEEDED(conv->Initialize(wic_bmp, GUID_WICPixelFormat32bppPBGRA,
                                                   WICBitmapDitherTypeNone, nullptr, 0.0f,
                                                   WICBitmapPaletteTypeCustom))) {
                        ID2D1Bitmap* bmp = nullptr;
                        if (SUCCEEDED(rt->CreateBitmapFromWicBitmap(conv, nullptr, &bmp)) && bmp) {
                            bitmaps_[static_cast<int>(kind)] = bmp;
                        }
                    }
                    conv->Release();
                }
                wic_bmp->Release();
            }
            DestroyIcon(hicon);
        };

        auto load_stock = [&](AeroIconKind kind, SHSTOCKICONID siid) {
            SHSTOCKICONINFO sii{};
            sii.cbSize = sizeof(sii);
            if (SUCCEEDED(SHGetStockIconInfo(siid, SHGSI_ICON | SHGSI_LARGEICON, &sii)) && sii.hIcon) {
                load_hicon(kind, sii.hIcon);
            }
        };

        auto load_dll = [&](AeroIconKind kind, const std::wstring& dll, int index) {
            HICON large_icon = nullptr;
            if (ExtractIconExW(dll.c_str(), index, &large_icon, nullptr, 1) > 0 && large_icon) {
                load_hicon(kind, large_icon);
                return true;
            }
            return false;
        };

        // Genuine Microsoft Windows shell system icons (SHGetStockIconInfo + verified shell32.dll icons)
        load_stock(AeroIconKind::Folder,    SIID_FOLDER);
        load_stock(AeroIconKind::Inbox,     SIID_FOLDEROPEN);
        load_stock(AeroIconKind::Trash,     SIID_RECYCLER);
        load_stock(AeroIconKind::Accounts,  SIID_USERS);
        load_stock(AeroIconKind::Search,    SIID_FIND);
        load_stock(AeroIconKind::GlassTint, SIID_DESKTOPPC);

        // Verified cross-version shell32.dll icons (Refresh #238, Favorites Star #43, Compose/Edit #269, Reply #146)
        if (!load_dll(AeroIconKind::Sync,       shell_dll, 238)) load_stock(AeroIconKind::Sync, SIID_AUTOLIST);
        if (!load_dll(AeroIconKind::StarFilled, shell_dll, 43))  load_stock(AeroIconKind::StarFilled, SIID_APPLICATION);
        if (!load_dll(AeroIconKind::StarOutline,shell_dll, 43))  {}
        if (!load_dll(AeroIconKind::Compose,    shell_dll, 269)) load_stock(AeroIconKind::Compose, SIID_RENAME);
        if (!load_dll(AeroIconKind::Reply,      shell_dll, 146)) load_stock(AeroIconKind::Reply, SIID_LINK);

        // Mail/Sent icons: use Win7 shell32 indices on Win7 or with win7_shell32.dll;
        // on Win10/11 use stable SIID_DOCASSOC / SIID_SHARE so no floppy-disk/CD mismatch occurs!
        bool is_win7_pack = (shell_dll != L"shell32.dll");
        if (!is_win7_pack) {
            HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
            if (ntdll) {
                using RtlGetVersionFn = LONG(WINAPI*)(PRTL_OSVERSIONINFOW);
                if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) {
                    RTL_OSVERSIONINFOW vi{ sizeof(vi) };
                    if (fn(&vi) == 0 && vi.dwMajorVersion == 6 && (vi.dwMinorVersion == 0 || vi.dwMinorVersion == 1)) {
                        is_win7_pack = true;
                    }
                }
            }
        }
        if (is_win7_pack) {
            load_dll(AeroIconKind::MailClosed, shell_dll, 156);
            load_dll(AeroIconKind::MailOpen,   shell_dll, 157);
            load_dll(AeroIconKind::Sent,       shell_dll, 258);
        } else {
            load_stock(AeroIconKind::MailClosed, SIID_DOCASSOC);
            load_stock(AeroIconKind::MailOpen,   SIID_DOCNOASSOC);
            load_stock(AeroIconKind::Sent,       SIID_LINK);
        }

        wic->Release();
    }

    void ReleaseAll() {
        for (auto& kv : bitmaps_) {
            if (kv.second) kv.second->Release();
        }
        bitmaps_.clear();
    }

    bool Draw(ID2D1RenderTarget* rt, AeroIconKind kind, float cx, float cy, float size, float alpha = 1.0f) const {
        auto it = bitmaps_.find(static_cast<int>(kind));
        if (it == bitmaps_.end() || !it->second || !rt) return false;
        float half = size * 0.5f;
        rt->DrawBitmap(
            it->second,
            D2D1::RectF(cx - half, cy - half, cx + half, cy + half),
            alpha,
            D2D1_BITMAP_INTERPOLATION_MODE_LINEAR
        );
        return true;
    }

private:
    std::unordered_map<int, ID2D1Bitmap*> bitmaps_;
};

} // namespace BurnMail::Aero
