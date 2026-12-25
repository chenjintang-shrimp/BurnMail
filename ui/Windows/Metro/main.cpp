#include "MetroApp.h"

#include <objbase.h>

namespace {
void EnableBestDpiAwareness() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        using SetCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        auto fn = reinterpret_cast<SetCtxFn>(GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
        if (fn && fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
            return;
        }
    }
    SetProcessDPIAware();
}
} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int show_cmd) {
    EnableBestDpiAwareness();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bm_global_init();

    int code = 0;
    {
        BurnMail::Metro::MetroApp app;
        if (app.Initialize(hinst, show_cmd)) {
            code = app.Run();
        }
    }

    bm_global_cleanup();
    CoUninitialize();
    return code;
}
