#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <propkey.h>
#include <roapi.h>
#include <winstring.h>

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <functional>
#include <iterator>
#include <string>

namespace BurnMail::WinCommon
{
	/**
	 * Native Windows System Tray + Era-Authentic Notification Manager:
	 * - System Tray (`Shell_NotifyIconW` v4): Minimize/Close-to-Tray background keep-alive
	 *   so RFC 2177 IMAP IDLE stays connected while the main window is hidden.
	 * - Windows 7 (6.1): Authentic Win7 Shell Balloon (`NIF_INFO` + `NIIF_LARGE_ICON`).
	 * - Windows 8 / 8.1 (6.2/6.3) & Windows 10 / 11 (10.0+): Native Action Center /
	 *   Notification Center WinRT Toast via dynamically-loaded `combase.dll`
	 *   (`RoGetActivationFactory` + `Windows.UI.Notifications.ToastNotificationManager`),
	 *   with automatic Start Menu `.lnk` AUMID registration and zero static WinRT linkage
	 *   so Win7 SP1 binaries remain 100% compatible!
	 */
	class WindowsTrayNotifier
	{
	public:
		static constexpr UINT kTrayCallbackMsg   = WM_APP + 0x51;
		static constexpr UINT kCmdTrayOpen       = 49101;
		static constexpr UINT kCmdTraySync       = 49102;
		static constexpr UINT kCmdTrayQuit       = 49103;
		static constexpr UINT kTrayIconId        = 1;

		struct Callbacks
		{
			std::function<void()> on_restore;
			std::function<void()> on_sync;
			std::function<void()> on_quit;
		};

		WindowsTrayNotifier() = default;
		~WindowsTrayNotifier() { Shutdown(); }

		WindowsTrayNotifier(const WindowsTrayNotifier &) = delete;
		WindowsTrayNotifier &operator=(const WindowsTrayNotifier &) = delete;

		bool Initialize(
			HWND                 owner_hwnd,
			HINSTANCE            hinst,
			UINT                 icon_res_id,
			const std::wstring & aumid,
			const std::wstring & app_display_name,
			Callbacks            callbacks)
		{
			Shutdown();
			owner_hwnd_       = owner_hwnd;
			hinst_            = hinst ? hinst : GetModuleHandleW(nullptr);
			icon_res_id_      = icon_res_id;
			aumid_            = aumid;
			app_display_name_ = app_display_name;
			callbacks_        = std::move(callbacks);

			DetectOsVersion();

			// Set process AppUserModelID (Win7 taskbar grouping + Win8.1/10/11 Toasts)
			if (!aumid_.empty())
			{
				SetCurrentProcessExplicitAppUserModelID(aumid_.c_str());
				if (is_win8_or_newer_)
				{
					EnsureStartMenuShortcutForToast();
				}
			}

			// Create hidden message-only helper window so even WinUI 3 / XAML windows
			// without custom WndProc receive tray mouse & context menu messages cleanly.
			WNDCLASSEXW wc{};
			wc.cbSize        = sizeof(wc);
			wc.lpfnWndProc   = &WindowsTrayNotifier::HelperWndProc;
			wc.hInstance     = hinst_;
			wc.lpszClassName = L"BurnMailTrayHelperClass";
			RegisterClassExW(&wc);

			helper_hwnd_ = CreateWindowExW(
				0,
				wc.lpszClassName,
				L"BurnMailTrayHelper",
				0, 0, 0, 0, 0,
				HWND_MESSAGE,
				nullptr,
				hinst_,
				this);
			if (!helper_hwnd_) return false;

			tray_icon_ = static_cast<HICON>(LoadImageW(
				hinst_,
				MAKEINTRESOURCEW(icon_res_id_),
				IMAGE_ICON,
				GetSystemMetrics(SM_CXSMICON),
				GetSystemMetrics(SM_CYSMICON),
				LR_DEFAULTCOLOR));
			if (!tray_icon_)
			{
				tray_icon_ = LoadIconW(nullptr, IDI_APPLICATION);
				owns_tray_icon_ = false;
			}
			else
			{
				owns_tray_icon_ = true;
			}

			balloon_icon_ = static_cast<HICON>(LoadImageW(
				hinst_,
				MAKEINTRESOURCEW(icon_res_id_),
				IMAGE_ICON,
				GetSystemMetrics(SM_CXICON),
				GetSystemMetrics(SM_CYICON),
				LR_DEFAULTCOLOR));

			NOTIFYICONDATAW nid{};
			nid.cbSize           = sizeof(nid);
			nid.hWnd             = helper_hwnd_;
			nid.uID              = kTrayIconId;
			nid.uFlags           = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
			nid.uCallbackMessage = kTrayCallbackMsg;
			nid.hIcon            = tray_icon_;
			wcsncpy_s(nid.szTip, app_display_name_.c_str(), _TRUNCATE);

			if (Shell_NotifyIconW(NIM_ADD, &nid))
			{
				nid.uVersion = NOTIFYICON_VERSION_4;
				Shell_NotifyIconW(NIM_SETVERSION, &nid);
				tray_added_ = true;
			}
			return tray_added_;
		}

		void Shutdown()
		{
			if (tray_added_ && helper_hwnd_)
			{
				NOTIFYICONDATAW nid{};
				nid.cbSize = sizeof(nid);
				nid.hWnd   = helper_hwnd_;
				nid.uID    = kTrayIconId;
				Shell_NotifyIconW(NIM_DELETE, &nid);
				tray_added_ = false;
			}
			if (helper_hwnd_)
			{
				DestroyWindow(helper_hwnd_);
				helper_hwnd_ = nullptr;
			}
			if (owns_tray_icon_ && tray_icon_)
			{
				DestroyIcon(tray_icon_);
			}
			tray_icon_      = nullptr;
			owns_tray_icon_ = false;
			if (balloon_icon_)
			{
				DestroyIcon(balloon_icon_);
				balloon_icon_ = nullptr;
			}
		}

		void SetTooltip(const std::wstring &tip)
		{
			if (!tray_added_ || !helper_hwnd_) return;
			NOTIFYICONDATAW nid{};
			nid.cbSize = sizeof(nid);
			nid.hWnd   = helper_hwnd_;
			nid.uID    = kTrayIconId;
			nid.uFlags = NIF_TIP | NIF_SHOWTIP;
			wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
			Shell_NotifyIconW(NIM_MODIFY, &nid);
		}

		/**
		 * Hides the main window to the system tray (keeping IMAP IDLE alive).
		 * Shows a one-time notice the first time the user minimizes to tray.
		 */
		void HideToTray()
		{
			if (owner_hwnd_)
			{
				ShowWindow(owner_hwnd_, SW_HIDE);
			}
			if (!shown_hide_hint_)
			{
				shown_hide_hint_ = true;
				ShowNotification(
					L"BurnMail is running in the background",
					L"IMAP IDLE stays connected for instant mail. Click the tray icon to reopen.");
			}
		}

		void RestoreFromTray()
		{
			if (owner_hwnd_)
			{
				if (IsIconic(owner_hwnd_)) ShowWindow(owner_hwnd_, SW_RESTORE);
				else ShowWindow(owner_hwnd_, SW_SHOW);
				SetForegroundWindow(owner_hwnd_);
			}
		}

		/**
		 * Dispatches a native notification using the host OS's genuine mechanism:
		 * - Win 10 / 11 (10.0+): WinRT ToastGeneric (Action Center / Notification Center)
		 * - Win 8 / 8.1 (6.2/6.3): WinRT ToastText02
		 * - Win 7 (6.1) or fallback: Shell_NotifyIconW Balloon (`NIF_INFO` + large app icon)
		 */
		void ShowNotification(const std::wstring &title, const std::wstring &body)
		{
			if (is_win8_or_newer_ && TryShowWinRtToast(title, body))
			{
				return;
			}
			ShowShellBalloon(title, body);
		}

		[[nodiscard]] bool IsWin10OrNewer() const noexcept { return is_win10_or_newer_; }
		[[nodiscard]] bool IsWin8OrNewer() const noexcept { return is_win8_or_newer_; }

	private:
		void DetectOsVersion()
		{
			using RtlGetVersionFn = LONG(WINAPI *)(PRTL_OSVERSIONINFOW);
			RTL_OSVERSIONINFOW rovi{};
			rovi.dwOSVersionInfoSize = sizeof(rovi);
			if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll"))
			{
				auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"));
				if (fn && fn(&rovi) == 0)
				{
					os_major_ = rovi.dwMajorVersion;
					os_minor_ = rovi.dwMinorVersion;
					os_build_ = rovi.dwBuildNumber;
				}
			}
			is_win10_or_newer_ = (os_major_ >= 10);
			is_win8_or_newer_  = (os_major_ > 6) || (os_major_ == 6 && os_minor_ >= 2);
		}

		void ShowShellBalloon(const std::wstring &title, const std::wstring &body)
		{
			if (!tray_added_ || !helper_hwnd_) return;
			NOTIFYICONDATAW nid{};
			nid.cbSize       = sizeof(nid);
			nid.hWnd         = helper_hwnd_;
			nid.uID          = kTrayIconId;
			nid.uFlags       = NIF_INFO;
			nid.dwInfoFlags  = (balloon_icon_ ? (NIIF_USER | NIIF_LARGE_ICON) : NIIF_INFO);
			nid.hBalloonIcon = balloon_icon_;
			wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
			wcsncpy_s(nid.szInfo, body.c_str(), _TRUNCATE);
			Shell_NotifyIconW(NIM_MODIFY, &nid);
		}

		static std::wstring EscapeXml(const std::wstring &in)
		{
			std::wstring out;
			out.reserve(in.size() + 16);
			for (wchar_t c : in)
			{
				switch (c)
				{
					case L'&':  out += L"&amp;"; break;
					case L'<':  out += L"&lt;"; break;
					case L'>':  out += L"&gt;"; break;
					case L'"':  out += L"&quot;"; break;
					case L'\'': out += L"&apos;"; break;
					default:    out.push_back(c); break;
				}
			}
			return out;
		}

		// Create/update Start Menu .lnk with PKEY_AppUserModel_ID so unpackaged Win32 apps
		// can post genuine Windows 8.1 / 10 / 11 Action Center Toast Notifications.
		void EnsureStartMenuShortcutForToast()
		{
			wchar_t exe_path[MAX_PATH * 2]{};
			if (!GetModuleFileNameW(nullptr, exe_path, static_cast<DWORD>(std::size(exe_path)))) return;

			PWSTR programs_dir = nullptr;
			if (FAILED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs_dir)) || !programs_dir)
				return;

			std::wstring lnk_path = std::wstring(programs_dir) + L"\\" + app_display_name_ + L".lnk";
			CoTaskMemFree(programs_dir);

			HRESULT hr_com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			bool uninit = SUCCEEDED(hr_com);

			IShellLinkW *shell_link = nullptr;
			if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell_link))) && shell_link)
			{
				shell_link->SetPath(exe_path);
				shell_link->SetIconLocation(exe_path, 0);

				IPropertyStore *prop_store = nullptr;
				if (SUCCEEDED(shell_link->QueryInterface(IID_PPV_ARGS(&prop_store))) && prop_store)
				{
					PROPVARIANT pv;
					PropVariantInit(&pv);
					size_t bytes = (aumid_.size() + 1) * sizeof(wchar_t);
					auto *buf = static_cast<wchar_t *>(CoTaskMemAlloc(bytes));
					if (buf)
					{
						std::memcpy(buf, aumid_.c_str(), bytes);
						pv.vt      = VT_LPWSTR;
						pv.pwszVal = buf;
						prop_store->SetValue(PKEY_AppUserModel_ID, pv);
						prop_store->Commit();
						PropVariantClear(&pv);
					}
					prop_store->Release();
				}

				IPersistFile *persist = nullptr;
				if (SUCCEEDED(shell_link->QueryInterface(IID_PPV_ARGS(&persist))) && persist)
				{
					persist->Save(lnk_path.c_str(), TRUE);
					persist->Release();
				}
				shell_link->Release();
			}

			if (uninit) CoUninitialize();
		}

		// Minimal raw WinRT COM ABI vtable structs (dynamically invokes combase.dll -> 100% Win7-safe!)
		struct IXmlDocumentIO_Min : IInspectable
		{
			virtual HRESULT STDMETHODCALLTYPE LoadXml(HSTRING xml) = 0;
		};
		struct IToastNotificationFactory_Min : IInspectable
		{
			virtual HRESULT STDMETHODCALLTYPE CreateToastNotification(IInspectable *content, IInspectable **value) = 0;
		};
		struct IToastNotifier_Min : IInspectable
		{
			virtual HRESULT STDMETHODCALLTYPE Show(IInspectable *notification) = 0;
		};
		struct IToastNotificationManagerStatics_Min : IInspectable
		{
			virtual HRESULT STDMETHODCALLTYPE CreateToastNotifier(IToastNotifier_Min **result) = 0;
			virtual HRESULT STDMETHODCALLTYPE CreateToastNotifierWithId(HSTRING applicationId, IToastNotifier_Min **result) = 0;
		};

		bool TryShowWinRtToast(const std::wstring &title, const std::wstring &body)
		{
			HMODULE combase = LoadLibraryW(L"combase.dll");
			if (!combase) return false;

			using RoInitFn = HRESULT(WINAPI *)(RO_INIT_TYPE);
			using RoActInstFn = HRESULT(WINAPI *)(HSTRING, IInspectable **);
			using RoGetActFacFn = HRESULT(WINAPI *)(HSTRING, REFIID, void **);
			using WinCreateStrRefFn = HRESULT(WINAPI *)(PCWSTR, UINT32, HSTRING_HEADER *, HSTRING *);

			auto pRoInit         = reinterpret_cast<RoInitFn>(GetProcAddress(combase, "RoInitialize"));
			auto pRoActivate     = reinterpret_cast<RoActInstFn>(GetProcAddress(combase, "RoActivateInstance"));
			auto pRoGetFactory   = reinterpret_cast<RoGetActFacFn>(GetProcAddress(combase, "RoGetActivationFactory"));
			auto pWinStrRef      = reinterpret_cast<WinCreateStrRefFn>(GetProcAddress(combase, "WindowsCreateStringReference"));
			if (!pRoInit || !pRoActivate || !pRoGetFactory || !pWinStrRef)
			{
				FreeLibrary(combase);
				return false;
			}

			HRESULT hr_ro = pRoInit(RO_INIT_MULTITHREADED);
			if (hr_ro == RPC_E_CHANGED_MODE) hr_ro = S_OK; // Already STA (WinUI / XAML / Win32 UI thread)

			auto make_href = [&](const wchar_t *str, HSTRING_HEADER &hdr, HSTRING &h) -> bool
			{
				return SUCCEEDED(pWinStrRef(str, static_cast<UINT32>(std::wcslen(str)), &hdr, &h));
			};

			// IIDs from Windows SDK headers:
			// IXmlDocumentIO: {6cd0e74e-ee65-4489-9ebf-ca43e87ba637}
			static constexpr IID IID_IXmlDocumentIO =
				{0x6cd0e74e, 0xee65, 0x4489, {0x9e, 0xbf, 0xca, 0x43, 0xe8, 0x7b, 0xa6, 0x37}};
			// IToastNotificationFactory: {04124b20-82c6-4229-b109-fd9ed4662b53}
			static constexpr IID IID_IToastNotificationFactory =
				{0x04124b20, 0x82c6, 0x4229, {0xb1, 0x09, 0xfd, 0x9e, 0xd4, 0x66, 0x2b, 0x53}};
			// IToastNotificationManagerStatics: {50ac103f-d235-4598-bbef-98fe4d1a3ad4}
			static constexpr IID IID_IToastNotificationManagerStatics =
				{0x50ac103f, 0xd235, 0x4598, {0xbb, 0xef, 0x98, 0xfe, 0x4d, 0x1a, 0x3a, 0xd4}};

			std::wstring xml_str;
			if (is_win10_or_newer_)
			{
				xml_str = L"<toast><visual><binding template=\"ToastGeneric\">"
				          L"<text>" + EscapeXml(title) + L"</text>"
				          L"<text>" + EscapeXml(body) + L"</text>"
				          L"</binding></visual></toast>";
			}
			else
			{
				// Authentic Windows 8 / 8.1 ToastText02 template
				xml_str = L"<toast><visual><binding template=\"ToastText02\">"
				          L"<text id=\"1\">" + EscapeXml(title) + L"</text>"
				          L"<text id=\"2\">" + EscapeXml(body) + L"</text>"
				          L"</binding></visual></toast>";
			}

			bool ok = false;
			HSTRING_HEADER hdr_xml_cls{}, hdr_xml_txt{}, hdr_toast_cls{}, hdr_mgr_cls{}, hdr_aumid{};
			HSTRING h_xml_cls = nullptr, h_xml_txt = nullptr, h_toast_cls = nullptr, h_mgr_cls = nullptr, h_aumid = nullptr;

			if (make_href(L"Windows.Data.Xml.Dom.XmlDocument", hdr_xml_cls, h_xml_cls) &&
			    make_href(xml_str.c_str(), hdr_xml_txt, h_xml_txt) &&
			    make_href(L"Windows.UI.Notifications.ToastNotification", hdr_toast_cls, h_toast_cls) &&
			    make_href(L"Windows.UI.Notifications.ToastNotificationManager", hdr_mgr_cls, h_mgr_cls) &&
			    make_href(aumid_.c_str(), hdr_aumid, h_aumid))
			{
				IInspectable *xml_doc = nullptr;
				if (SUCCEEDED(pRoActivate(h_xml_cls, &xml_doc)) && xml_doc)
				{
					IXmlDocumentIO_Min *xml_io = nullptr;
					if (SUCCEEDED(xml_doc->QueryInterface(IID_IXmlDocumentIO, reinterpret_cast<void **>(&xml_io))) && xml_io)
					{
						if (SUCCEEDED(xml_io->LoadXml(h_xml_txt)))
						{
							IToastNotificationFactory_Min *toast_fac = nullptr;
							if (SUCCEEDED(pRoGetFactory(h_toast_cls, IID_IToastNotificationFactory, reinterpret_cast<void **>(&toast_fac))) && toast_fac)
							{
								IInspectable *toast_obj = nullptr;
								if (SUCCEEDED(toast_fac->CreateToastNotification(xml_doc, &toast_obj)) && toast_obj)
								{
									IToastNotificationManagerStatics_Min *mgr = nullptr;
									if (SUCCEEDED(pRoGetFactory(h_mgr_cls, IID_IToastNotificationManagerStatics, reinterpret_cast<void **>(&mgr))) && mgr)
									{
										IToastNotifier_Min *notifier = nullptr;
										if (SUCCEEDED(mgr->CreateToastNotifierWithId(h_aumid, &notifier)) && notifier)
										{
											ok = SUCCEEDED(notifier->Show(toast_obj));
											notifier->Release();
										}
										mgr->Release();
									}
									toast_obj->Release();
								}
								toast_fac->Release();
							}
						}
						xml_io->Release();
					}
					xml_doc->Release();
				}
			}

			FreeLibrary(combase);
			return ok;
		}

		void ShowContextMenu()
		{
			if (!helper_hwnd_) return;
			HMENU menu = CreatePopupMenu();
			if (!menu) return;
			AppendMenuW(menu, MF_STRING, kCmdTrayOpen, L"Open BurnMail");
			SetMenuDefaultItem(menu, kCmdTrayOpen, FALSE);
			AppendMenuW(menu, MF_STRING, kCmdTraySync, L"Check for New Mail");
			AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
			AppendMenuW(menu, MF_STRING, kCmdTrayQuit, L"Quit BurnMail");

			POINT pt{};
			GetCursorPos(&pt);
			SetForegroundWindow(helper_hwnd_);
			UINT cmd = static_cast<UINT>(TrackPopupMenu(
				menu,
				TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON,
				pt.x, pt.y, 0, helper_hwnd_, nullptr));
			DestroyMenu(menu);
			PostMessageW(helper_hwnd_, WM_NULL, 0, 0);

			if (cmd == kCmdTrayOpen)
			{
				if (callbacks_.on_restore) callbacks_.on_restore();
				else RestoreFromTray();
			}
			else if (cmd == kCmdTraySync)
			{
				if (callbacks_.on_sync) callbacks_.on_sync();
			}
			else if (cmd == kCmdTrayQuit)
			{
				if (callbacks_.on_quit) callbacks_.on_quit();
			}
		}

		static LRESULT CALLBACK HelperWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
		{
			if (msg == WM_NCCREATE)
			{
				auto *cs = reinterpret_cast<CREATESTRUCTW *>(lp);
				SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
				return TRUE;
			}
			auto *self = reinterpret_cast<WindowsTrayNotifier *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
			if (self && msg == kTrayCallbackMsg)
			{
				UINT ev = LOWORD(lp);
				if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK || ev == NIN_SELECT || ev == NIN_KEYSELECT || ev == NIN_BALLOONUSERCLICK)
				{
					if (self->callbacks_.on_restore) self->callbacks_.on_restore();
					else self->RestoreFromTray();
					return 0;
				}
				if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU)
				{
					self->ShowContextMenu();
					return 0;
				}
			}
			return DefWindowProcW(hwnd, msg, wp, lp);
		}

		HWND         owner_hwnd_        = nullptr;
		HWND         helper_hwnd_       = nullptr;
		HINSTANCE    hinst_             = nullptr;
		UINT         icon_res_id_       = 101;
		HICON        tray_icon_         = nullptr;
		bool         owns_tray_icon_    = false;
		HICON        balloon_icon_      = nullptr;
		bool         tray_added_        = false;
		bool         shown_hide_hint_   = false;
		DWORD        os_major_          = 6;
		DWORD        os_minor_          = 1;
		DWORD        os_build_          = 7601;
		bool         is_win8_or_newer_  = false;
		bool         is_win10_or_newer_ = false;
		std::wstring aumid_;
		std::wstring app_display_name_;
		Callbacks    callbacks_;
	};
} // namespace BurnMail::WinCommon
