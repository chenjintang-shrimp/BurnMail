#include "pch.h"
#include "Fluent1App.h"

namespace {
void WriteErrorLog(const std::string& text) {
    HANDLE h = CreateFileW(L"fluent1_last_error.txt", GENERIC_WRITE, FILE_SHARE_READ,
                           nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        CloseHandle(h);
    }
}
} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, PWSTR, int show_cmd) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);

    try {
        BurnMail::Fluent1::Fluent1App app;
        if (!app.Initialize(hinst, show_cmd)) {
            WriteErrorLog("Initialize returned false\n");
            return 1;
        }
        return app.Run();
    } catch (winrt::hresult_error const& ex) {
        std::wstring msg = L"HRESULT=0x";
        wchar_t hex[16]{};
        std::swprintf(hex, 16, L"%08X", static_cast<unsigned int>(ex.code().value));
        msg += hex;
        msg += L" : ";
        msg += ex.message().c_str();
        OutputDebugStringW((msg + L"\n").c_str());
        int len = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, nullptr, 0, nullptr, nullptr);
        std::string u8(len > 1 ? len - 1 : 0, '\0');
        if (len > 1) WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, u8.data(), len, nullptr, nullptr);
        WriteErrorLog(u8 + "\n");
        return 2;
    } catch (std::exception const& ex) {
        WriteErrorLog(std::string(ex.what()) + "\n");
        return 3;
    }
}
