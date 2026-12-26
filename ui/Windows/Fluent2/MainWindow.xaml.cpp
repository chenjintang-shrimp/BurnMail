#include "pch.h"
#include "MainWindow.xaml.h"
#include "../Common/UiSwitcher.h"
#include "../Common/WinAppPaths.h"
#include "../Common/WinClipboardHelper.h"
#include "../Common/WinMathPngRenderer.h"
#include "../../Common/ConfigExportWin32Dialog.h"
#if __has_include("MainWindow.g.cpp")
#    include "MainWindow.g.cpp"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <limits>
#include <thread>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Media;
using namespace Microsoft::UI::Xaml::Media::Animation;
using namespace Microsoft::UI::Xaml::Shapes;

namespace winrt::BurnMailFluent2::implementation
{
namespace {

std::wstring Utf8ToW(const char* s) {
    if (!s || s[0] == '\0') return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

std::string WToUtf8(hstring const& hs) {
    if (hs.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, hs.c_str(), static_cast<int>(hs.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, hs.c_str(), static_cast<int>(hs.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::string EscapeHtml(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 32);
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '\n': out += "<br/>"; break;
            case '\r': break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::wstring FormatDateShortW(int64_t ms) {
    if (ms <= 0) return L"";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%02d/%02d %02d:%02d", lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    return buf;
}

std::wstring FormatDateFullW(int64_t ms) {
    if (ms <= 0) return L"";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm lt{};
    localtime_s(&lt, &t);
    wchar_t buf[32]{};
    std::swprintf(buf, 32, L"%04d-%02d-%02d %02d:%02d",
        lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min);
    return buf;
}

std::wstring FolderGlyph(bm_folder_role_t role) {
    switch (role) {
        case BM_FOLDER_INBOX: return L"\uE715";
        case BM_FOLDER_SENT: return L"\uE724";
        case BM_FOLDER_DRAFTS: return L"\uE70F";
        case BM_FOLDER_TRASH: return L"\uE74D";
        case BM_FOLDER_JUNK: return L"\uE730";
        case BM_FOLDER_ARCHIVE: return L"\uE7B8";
        case BM_FOLDER_ALL: return L"\uE8A1";
        default: return L"\uE8B7";
    }
}

uint16_t ParsePort(const std::string& s, uint16_t fallback) {
    try {
        int v = std::stoi(s);
        if (v > 0 && v <= 65535) return static_cast<uint16_t>(v);
    } catch (...) {}
    return fallback;
}

} // namespace

MainWindow::MainWindow()
{
    InitializeComponent();
    ExtendsContentIntoTitleBar(true);
    SetTitleBar(AppTitleBar());
    AppTitleBar().Loaded([this](auto const&, auto const&) { UpdateTitleBarPassthroughRegions(); });
    AppTitleBar().SizeChanged([this](auto const&, auto const&) { UpdateTitleBarPassthroughRegions(); });
    SearchBox().SizeChanged([this](auto const&, auto const&) { UpdateTitleBarPassthroughRegions(); });

    if (auto appWin = AppWindow()) {
        appWin.Resize({1280, 820});
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(appWin.Id().Value));
        if (hwnd) {
            HINSTANCE hi = GetModuleHandleW(nullptr);
            if (auto hBig = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR))) {
                SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hBig));
            }
            if (auto hSm = static_cast<HICON>(LoadImageW(hi, MAKEINTRESOURCEW(101), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR))) {
                SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hSm));
            }
            auto dq_tray = DispatcherQueue();
            auto alive_tray = alive_;
            tray_.Initialize(
                hwnd, hi, 101,
                L"LinCube.BurnMail.Fluent2", L"BurnMail (Fluent 2)",
                {
                    [this, dq_tray, alive_tray]() {
                        if (!alive_tray->load(std::memory_order_acquire)) return;
                        dq_tray.TryEnqueue([this, alive_tray]() {
                            if (alive_tray->load(std::memory_order_acquire)) tray_.RestoreFromTray();
                        });
                    },
                    [this, dq_tray, alive_tray]() {
                        if (!alive_tray->load(std::memory_order_acquire)) return;
                        dq_tray.TryEnqueue([this, alive_tray]() {
                            if (alive_tray->load(std::memory_order_acquire)) TriggerBackgroundAutoRefresh();
                        });
                    },
                    [this, dq_tray, alive_tray]() {
                        if (!alive_tray->load(std::memory_order_acquire)) return;
                        dq_tray.TryEnqueue([this, alive_tray]() {
                            if (!alive_tray->load(std::memory_order_acquire)) return;
                            really_quit_ = true;
                            tray_.Shutdown();
                            this->Close();
                        });
                    }
                }
            );
            appWin.Closing([this](auto const&, Microsoft::UI::Windowing::AppWindowClosingEventArgs const& args) {
                if (!really_quit_) {
                    args.Cancel(true);
                    tray_.HideToTray();
                }
            });
        }
    }

    auto resizeCursor = Microsoft::UI::Input::InputSystemCursor::Create(
        Microsoft::UI::Input::InputSystemCursorShape::SizeWestEast);
    if (auto prot = NavPaneSplitter().try_as<Microsoft::UI::Xaml::IUIElementProtected>()) {
        prot.ProtectedCursor(resizeCursor);
    }
    if (auto prot = ListPaneSplitter().try_as<Microsoft::UI::Xaml::IUIElementProtected>()) {
        prot.ProtectedCursor(resizeCursor);
    }
    LoadPaneWidths();

    ComposeBodyBox().TextChanged([this](auto const&, auto const&) { ScheduleComposeLspSync(); });
    ComposeSaveDraftBtn().Click([this](auto const&, auto const&) { SaveCurrentDraft(); });
    ComposeAttachBtn().Click([this](auto const&, auto const&) { PickComposeAttachments(); });
    ComposeBodyBox().KeyDown([this](auto const&, Input::KeyRoutedEventArgs const& e) {
        auto ctrl_state = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(Windows::System::VirtualKey::Control);
        bool ctrl = (static_cast<uint32_t>(ctrl_state) & static_cast<uint32_t>(Windows::UI::Core::CoreVirtualKeyStates::Down)) != 0;
        if (ctrl && e.Key() == Windows::System::VirtualKey::Space) {
            e.Handled(true);
            TriggerComposeCompletion();
        }
    });

    // Free text selection + context menu + Ctrl+C / Ctrl+A on HTML reading surface
    HtmlCanvasImage().PointerPressed([this](auto const&, Input::PointerRoutedEventArgs const& e) {
        auto pt_obj = e.GetCurrentPoint(HtmlCanvasImage());
        if (!pt_obj.Properties().IsLeftButtonPressed()) return;
        auto pt = pt_obj.Position();
        html_selecting_ = true;
        html_dragged_ = false;
        html_sel_down_x_ = static_cast<float>(pt.X);
        html_sel_down_y_ = static_cast<float>(pt.Y);
        ClearHtmlSelection();
        HtmlCanvasImage().CapturePointer(e.Pointer());
        e.Handled(true);
    });
    HtmlCanvasImage().PointerMoved([this](auto const&, Input::PointerRoutedEventArgs const& e) {
        if (!html_selecting_) return;
        auto pt = e.GetCurrentPoint(HtmlCanvasImage()).Position();
        float fx = static_cast<float>(pt.X);
        float fy = static_cast<float>(pt.Y);
        if (!html_dragged_ && (std::fabs(fx - html_sel_down_x_) > 3.0f || std::fabs(fy - html_sel_down_y_) > 3.0f)) {
            html_dragged_ = true;
        }
        if (html_dragged_) {
            ApplyHtmlSelection(html_renderer_.SelectRange(html_sel_down_x_, html_sel_down_y_, fx, fy));
        }
    });
    HtmlCanvasImage().PointerCaptureLost([this](auto const&, auto const&) {
        html_selecting_ = false;
        html_dragged_ = false;
    });
    HtmlCanvasImage().DoubleTapped([this](auto const&, Input::DoubleTappedRoutedEventArgs const& e) {
        auto pt = e.GetPosition(HtmlCanvasImage());
        ApplyHtmlSelection(html_renderer_.SelectWord(static_cast<float>(pt.X), static_cast<float>(pt.Y)));
        e.Handled(true);
    });
    HtmlCanvasImage().RightTapped([this](auto const&, Input::RightTappedRoutedEventArgs const& e) {
        MenuFlyout flyout;
        MenuFlyoutItem copy_item;
        copy_item.Text(L"Copy");
        copy_item.IsEnabled(!html_selected_text_.empty());
        copy_item.Click([this](auto const&, auto const&) {
            if (!html_selected_text_.empty() && BurnMail::WinCommon::CopyUtf8ToClipboard(nullptr, html_selected_text_)) {
                SetStatus(L"Copied selected text");
            }
        });
        MenuFlyoutItem all_item;
        all_item.Text(L"Select All");
        all_item.Click([this](auto const&, auto const&) {
            ApplyHtmlSelection(html_renderer_.SelectAll());
        });
        flyout.Items().Append(copy_item);
        flyout.Items().Append(all_item);
        flyout.ShowAt(HtmlCanvasImage(), e.GetPosition(HtmlCanvasImage()));
        e.Handled(true);
    });
    RootGrid().KeyDown([this](auto const&, Input::KeyRoutedEventArgs const& e) {
        auto ctrl_state = Microsoft::UI::Input::InputKeyboardSource::GetKeyStateForCurrentThread(Windows::System::VirtualKey::Control);
        bool ctrl = (static_cast<uint32_t>(ctrl_state) & static_cast<uint32_t>(Windows::UI::Core::CoreVirtualKeyStates::Down)) != 0;
        if (!ctrl || compose_mode_ || !has_active_msg_) return;
        auto focused = Input::FocusManager::GetFocusedElement(RootGrid().XamlRoot());
        if (focused && (focused.try_as<TextBox>() || focused.try_as<PasswordBox>())) return;
        if (e.Key() == Windows::System::VirtualKey::C && !html_selected_text_.empty()) {
            if (BurnMail::WinCommon::CopyUtf8ToClipboard(nullptr, html_selected_text_)) {
                SetStatus(L"Copied selected text");
            }
            e.Handled(true);
        } else if (e.Key() == Windows::System::VirtualKey::A) {
            ApplyHtmlSelection(html_renderer_.SelectAll());
            e.Handled(true);
        }
    });

    UpdateActionToolbarState();

    // Load all saved accounts from Windows Credential Manager
    accounts_ = BurnMail::Fluent2::LoadAccountsFromVault();
    bool direct = !accounts_.empty() && accounts_.front().direct_proxy;
    EnsureClientOpen(direct);

    bool has_legacy_primary = false;
    for (const auto& acc : accounts_) {
        if (acc.account_id == "primary") has_legacy_primary = true;
        RegisterAccountInCore(acc);
    }
    if (client_ && !has_legacy_primary) {
        bm_account_remove(client_, "primary", nullptr);
    }

    UpdateAccountsFooterAndCompose();
    RebuildNavigationTree();

    auto_refresh_timer_ = DispatcherTimer();
    auto_refresh_timer_.Tick([this](auto const&, auto const&) { TriggerBackgroundAutoRefresh(); });
    ConfigureAutoRefreshTimer(BurnMail::UiCommon::LoadAutoRefreshMinutes(), false);

    {
        auto dq = DispatcherQueue();
        auto alive = alive_;
        html_renderer_.SetOnImageReady([this, dq, alive]() {
            if (!alive->load(std::memory_order_acquire)) return;
            dq.TryEnqueue([this, alive]() {
                if (!alive->load(std::memory_order_acquire) || !has_active_msg_ || compose_mode_) return;
                RenderCurrentHtml();
            });
        });
    }

    if (!accounts_.empty()) {
        SetStatus(L"Loading mailboxes...");
        for (const auto& acc : accounts_) {
            RefreshAccountFoldersAsync(acc.account_id, false);
            RefreshAccountFoldersAsync(acc.account_id, true);
        }
        RefreshMessageListUi();
        if (messages_.empty()) {
            OnSyncClick(nullptr, nullptr);
        }
    }
}

MainWindow::~MainWindow()
{
    alive_->store(false, std::memory_order_release);
    tray_.Shutdown();
    if (auto_refresh_timer_) {
        auto_refresh_timer_.Stop();
    }
    lsp_.Stop();
    idle_watch_.StopAll();
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
}

void BURNMAIL_CALL MainWindow::OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data)
{
    BurnMail::UiCommon::PersistRefreshedTokensToVault<BurnMail::Fluent2::SavedAccount>(account_id, new_tokens);
    auto* self = static_cast<MainWindow*>(user_data);
    if (!self || !account_id || !new_tokens) return;
    std::string aid = account_id;
    std::string at = (new_tokens->access_token) ? new_tokens->access_token : "";
    std::string rt = (new_tokens->refresh_token) ? new_tokens->refresh_token : "";
    int64_t exp = new_tokens->expires_at_ms;
    self->DispatcherQueue().TryEnqueue([self, aid, at, rt, exp]() {
        for (auto& a : self->accounts_) {
            if (a.account_id == aid) {
                if (!at.empty()) a.access_token = at;
                if (!rt.empty()) a.refresh_token = rt;
                if (exp > 0) a.token_expires_at_ms = exp;
                break;
            }
        }
    });
}

void MainWindow::ConfigureAutoRefreshTimer(int minutes, bool persist)
{
    auto_refresh_minutes_ = BurnMail::UiCommon::NormalizeAutoRefreshMinutes(minutes);
    if (persist) {
        BurnMail::UiCommon::SaveAutoRefreshMinutes(auto_refresh_minutes_);
    }
    if (!auto_refresh_timer_) return;
    auto_refresh_timer_.Stop();
    if (auto_refresh_minutes_ > 0) {
        auto_refresh_timer_.Interval(std::chrono::minutes(auto_refresh_minutes_));
        auto_refresh_timer_.Start();
    }
}

void MainWindow::TriggerBackgroundAutoRefresh()
{
    if (syncing_ || !client_ || accounts_.empty()) return;
    OnSyncClick(nullptr, nullptr);
}

void MainWindow::StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email)
{
    if (oauth_in_progress_) {
        ShowToast(L"Microsoft Sign-In", L"Sign-in is already waiting in your browser.", InfoBarSeverity::Informational);
        return;
    }
    oauth_in_progress_ = true;
    SetStatus(L"Waiting for Microsoft sign-in...");
    ShowToast(L"Sign in with Microsoft", L"Complete sign-in in your browser to connect Outlook.", InfoBarSeverity::Informational);

    auto dq = DispatcherQueue();
    std::thread([this, dq, direct_proxy, hint_email]() {
        auto res = BurnMail::UiCommon::RunOutlookOAuthSignIn<BurnMail::Fluent2::SavedAccount>(direct_proxy, hint_email);
        dq.TryEnqueue([this, res = std::move(res)]() mutable {
            oauth_in_progress_ = false;
            if (!res.ok) {
                SetStatus(L"Sign-in failed");
                ShowToast(L"Microsoft Sign-In Failed", Utf8ToW(res.error.c_str()), InfoBarSeverity::Error);
                return;
            }
            if (!EnsureClientOpen(res.account.direct_proxy)) return;
            for (const auto& ex : accounts_) RegisterAccountInCore(ex);
            if (!RegisterAccountInCore(res.account)) return;

            BurnMail::Fluent2::SaveAccountToVault(res.account);
            bool updated = false;
            for (auto& ex : accounts_) {
                if (ex.account_id == res.account.account_id) {
                    ex = res.account;
                    updated = true;
                    break;
                }
            }
            if (!updated) accounts_.push_back(res.account);

            UpdateAccountsFooterAndCompose();
            RebuildNavigationTree();
            RefreshAccountFoldersAsync(res.account.account_id, true);
            ShowToast(L"Outlook Connected", Utf8ToW(res.account.email.c_str()), InfoBarSeverity::Success);
            OnSyncClick(nullptr, nullptr);
        });
    }).detach();
}

void MainWindow::SyncIdleWatchers()
{
    auto alive = alive_;
    auto dq    = DispatcherQueue();
    idle_watch_.SetCallback([this, alive, dq](const std::string& account_id, const std::string& folder_id, bm_watch_event_kind_t kind) {
        if (!alive->load(std::memory_order_acquire)) return;
        if (kind == BM_WATCH_NEW_MAIL || kind == BM_WATCH_FLAGS_CHANGED) {
            dq.TryEnqueue([this, alive, account_id, folder_id, kind]() {
                if (!alive->load(std::memory_order_acquire)) return;
                if (kind == BM_WATCH_NEW_MAIL) {
                    std::wstring who = Utf8ToW(EmailForAccountId(account_id).c_str());
                    tray_.ShowNotification(L"New Mail in BurnMail",
                        who + L" (" + Utf8ToW(folder_id.c_str()) + L")");
                }
                TriggerBackgroundAutoRefresh();
            });
        }
    });
    std::vector<std::string> ids;
    ids.reserve(accounts_.size());
    for (const auto& a : accounts_) ids.push_back(a.account_id);
    idle_watch_.SyncAccounts(client_, ids);
}

bool MainWindow::EnsureClientOpen(bool direct_proxy)
{
    if (client_ && current_direct_proxy_ == direct_proxy) {
        return true;
    }
    idle_watch_.StopAll();
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    std::string db_path = BurnMail::WinCommon::ResolveAppDataDbPath("burnmail_fluent2.db");
    opts.db_path = db_path.c_str();
    opts.proxy.mode = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &MainWindow::OnTokenRefreshedStatic;
    opts.user_data = this;
    bm_error_t* err = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(L"Core Error", Utf8ToW(err ? err->message : "Failed to open cache"), InfoBarSeverity::Error);
        bm_error_free(err);
        return false;
    }
    current_direct_proxy_ = direct_proxy;
    html_renderer_.SetDirectProxy(direct_proxy);
    compose_preview_renderer_.SetDirectProxy(direct_proxy);
    return true;
}

bool MainWindow::RegisterAccountInCore(const BurnMail::Fluent2::SavedAccount& acc)
{
    if (!client_) return false;
    bm_error_t* err = nullptr;
    if (BurnMail::UiCommon::UpsertAccountToClient(client_, acc, &err) != BM_OK) {
        ShowToast(L"Account Error", Utf8ToW(err ? err->message : "Account setup failed"), InfoBarSeverity::Error);
        bm_error_free(err);
        return false;
    }
    return true;
}

std::string MainWindow::EmailForAccountId(const std::string& account_id) const
{
    for (const auto& a : accounts_) {
        if (a.account_id == account_id) return a.email;
    }
    return account_id;
}

void MainWindow::SetStatus(const std::wstring& msg)
{
    StatusText().Text(msg);
}

void MainWindow::ShowToast(const std::wstring& title, const std::wstring& msg, InfoBarSeverity severity)
{
    ToastInfoBar().Title(title);
    ToastInfoBar().Message(msg);
    ToastInfoBar().Severity(severity);
    ToastInfoBar().IsOpen(true);
}

void MainWindow::OnNavPaneOpening(NavigationView const&, IInspectable const&)
{
    double auto_size = std::numeric_limits<double>::quiet_NaN();
    ComposeButtonHost().HorizontalAlignment(HorizontalAlignment::Stretch);
    ComposeButtonHost().Width(auto_size);
    ComposeButtonHost().Padding(ThicknessHelper::FromLengths(8, 4, 8, 8));
    ComposeButton().HorizontalAlignment(HorizontalAlignment::Stretch);
    ComposeButton().Width(auto_size);
    ComposeButton().Height(36);
    ComposeButtonStack().Spacing(8);
    ComposeButtonLabel().Visibility(Visibility::Visible);

    AccountFooterHost().HorizontalAlignment(HorizontalAlignment::Stretch);
    AccountFooterHost().Width(auto_size);
    AccountFooterHost().Padding(ThicknessHelper::FromLengths(6, 4, 6, 8));
    AccountFooterButton().HorizontalAlignment(HorizontalAlignment::Stretch);
    AccountFooterButton().HorizontalContentAlignment(HorizontalAlignment::Stretch);
    AccountFooterButton().Width(auto_size);
    AccountFooterButton().Height(auto_size);
    AccountFooterButton().Padding(ThicknessHelper::FromLengths(6, 6, 6, 6));
    AccountFooterGrid().ColumnSpacing(10);
    AccountAvatar().Width(28);
    AccountAvatar().Height(28);
    AccountInfoStack().Visibility(Visibility::Visible);
    AccountGearIcon().Visibility(Visibility::Visible);

    NavPaneSplitter().Visibility(Visibility::Visible);
    TitleBarLeftCol().Width(GridLengthHelper::FromPixels(std::max(nav_pane_width_, 220.0)));
    DispatcherQueue().TryEnqueue([this]() { UpdateTitleBarPassthroughRegions(); });
}

void MainWindow::OnNavPaneClosing(NavigationView const&, NavigationViewPaneClosingEventArgs const&)
{
    double auto_size = std::numeric_limits<double>::quiet_NaN();
    // Clear NavigationView template's default right margin on PaneCustomContentBorder so
    // the compact button aligns pixel-for-pixel (x=4..44, 40x36) with Hamburger & NavItems.
    DependencyObject cur = ComposeButtonHost();
    for (int depth = 0; depth < 6 && cur; ++depth) {
        cur = VisualTreeHelper::GetParent(cur);
        if (auto fe = cur.try_as<FrameworkElement>()) {
            if (fe.Name() == L"PaneCustomContentBorder") {
                fe.Margin(ThicknessHelper::FromUniformLength(0));
                break;
            }
        }
    }

    ComposeButtonHost().HorizontalAlignment(HorizontalAlignment::Left);
    ComposeButtonHost().Width(48.0);
    ComposeButtonHost().Padding(ThicknessHelper::FromLengths(4, 4, 4, 8));
    ComposeButton().HorizontalAlignment(HorizontalAlignment::Stretch);
    ComposeButton().Width(auto_size);
    ComposeButton().Height(36);
    ComposeButtonStack().Spacing(0);
    ComposeButtonLabel().Visibility(Visibility::Collapsed);

    AccountFooterHost().HorizontalAlignment(HorizontalAlignment::Left);
    AccountFooterHost().Width(48.0);
    AccountFooterHost().Padding(ThicknessHelper::FromLengths(4, 4, 4, 8));
    AccountFooterButton().HorizontalAlignment(HorizontalAlignment::Stretch);
    AccountFooterButton().HorizontalContentAlignment(HorizontalAlignment::Center);
    AccountFooterButton().Width(auto_size);
    AccountFooterButton().Height(36);
    AccountFooterButton().Padding(ThicknessHelper::FromUniformLength(0));
    AccountFooterGrid().ColumnSpacing(0);
    AccountAvatar().Width(24);
    AccountAvatar().Height(24);
    AccountInfoStack().Visibility(Visibility::Collapsed);
    AccountGearIcon().Visibility(Visibility::Collapsed);

    NavPaneSplitter().Visibility(Visibility::Collapsed);
    TitleBarLeftCol().Width(GridLengthHelper::FromPixels(220.0));
    DispatcherQueue().TryEnqueue([this]() { UpdateTitleBarPassthroughRegions(); });
}

void MainWindow::UpdateTitleBarPassthroughRegions()
{
    auto appWin = AppWindow();
    auto xamlRoot = RootGrid().XamlRoot();
    if (!appWin || !xamlRoot) return;
    double scale = xamlRoot.RasterizationScale();
    if (scale <= 0.0) scale = 1.0;

    try {
        auto sb = SearchBox();
        if (sb.ActualWidth() > 1.0 && sb.ActualHeight() > 1.0) {
            auto bounds = sb.TransformToVisual(nullptr).TransformBounds(
                Windows::Foundation::Rect{ 0.0f, 0.0f, static_cast<float>(sb.ActualWidth()), static_cast<float>(sb.ActualHeight()) });
            Windows::Graphics::RectInt32 rect{};
            rect.X      = static_cast<int32_t>(std::floor(bounds.X * scale));
            rect.Y      = static_cast<int32_t>(std::floor(bounds.Y * scale));
            rect.Width  = static_cast<int32_t>(std::ceil(bounds.Width * scale));
            rect.Height = static_cast<int32_t>(std::ceil(bounds.Height * scale));

            auto nonClient = Microsoft::UI::Input::InputNonClientPointerSource::GetForWindowId(appWin.Id());
            Windows::Graphics::RectInt32 rects[1] = { rect };
            nonClient.SetRegionRects(Microsoft::UI::Input::NonClientRegionKind::Passthrough, rects);
        }
    } catch (...) {}
}

void MainWindow::UpdateAccountsFooterAndCompose()
{
    ComposeFromCombo().Items().Clear();
    for (const auto& a : accounts_) {
        ComposeFromCombo().Items().Append(box_value(Utf8ToW(a.email.c_str())));
    }
    if (!accounts_.empty()) {
        ComposeFromCombo().SelectedIndex(0);
    }

    if (accounts_.empty()) {
        AccountSubtitleText().Text(L"Add account");
        AccountMetaText().Text(L"Click to sign in");
        AccountAvatar().DisplayName(L"Account");
    } else if (accounts_.size() == 1) {
        std::wstring wemail = Utf8ToW(accounts_[0].email.c_str());
        AccountSubtitleText().Text(wemail);
        AccountMetaText().Text(L"1 account  |  Manage");
        AccountAvatar().DisplayName(wemail);
    } else {
        std::wstring wemail = Utf8ToW(accounts_[0].email.c_str());
        AccountSubtitleText().Text(std::to_wstring(accounts_.size()) + L" accounts");
        AccountMetaText().Text(L"Manage or add account");
        AccountAvatar().DisplayName(wemail);
    }
}

void MainWindow::RebuildNavigationTree()
{
    suppress_nav_selection_ = true;
    NavView().MenuItems().Clear();
    nav_targets_.clear();

    if (accounts_.empty()) {
        FolderTitleText().Text(L"Inbox");
        FolderCountText().Text(L"0 messages");
        suppress_nav_selection_ = false;
        SyncIdleWatchers();
        return;
    }
    SyncIdleWatchers();

    NavigationViewItem selected_item{ nullptr };

    // 1. Unified Inbox ("All Inboxes") at the top (Apple Mail / Windows 10 Mail style)
    {
        int32_t tag_idx = static_cast<int32_t>(nav_targets_.size());
        nav_targets_.push_back({true, "", "INBOX", "All Inboxes"});

        NavigationViewItem allInboxItem;
        allInboxItem.Content(box_value(L"All Inboxes"));
        allInboxItem.Tag(box_value(tag_idx));
        FontIcon icon;
        icon.Glyph(L"\uE8A1");
        allInboxItem.Icon(icon);
        NavView().MenuItems().Append(allInboxItem);

        if (active_nav_.is_unified_inbox) {
            selected_item = allInboxItem;
        }
    }

    // 1b. Local Offline Drafts (SQLite-persisted, independent of remote IMAP)
    {
        local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
        int32_t d_tag = static_cast<int32_t>(nav_targets_.size());
        nav_targets_.push_back({false, "", "__LOCAL_DRAFTS__", "Local Drafts"});

        NavigationViewItem draftItem;
        std::wstring dlbl = local_drafts_.empty()
            ? L"Local Drafts"
            : (L"Local Drafts (" + std::to_wstring(local_drafts_.size()) + L")");
        draftItem.Content(box_value(dlbl));
        draftItem.Tag(box_value(d_tag));
        FontIcon dIcon;
        dIcon.Glyph(L"\uE70F");
        draftItem.Icon(dIcon);
        NavView().MenuItems().Append(draftItem);

        if (!active_nav_.is_unified_inbox && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
            selected_item = draftItem;
        }
    }

    NavView().MenuItems().Append(NavigationViewItemSeparator());

    // 2. Per-account expandable tree items
    for (const auto& acc : accounts_) {
        int32_t acc_tag = static_cast<int32_t>(nav_targets_.size());
        nav_targets_.push_back({false, acc.account_id, "INBOX", acc.email + " - Inbox"});

        NavigationViewItem accItem;
        std::wstring wemail = Utf8ToW(acc.email.c_str());
        accItem.Content(box_value(wemail));
        ToolTipService::SetToolTip(accItem, box_value(wemail));
        accItem.Tag(box_value(acc_tag));
        accItem.IsExpanded(true);
        FontIcon accIcon;
        accIcon.Glyph(L"\uE77B");
        accItem.Icon(accIcon);

        auto it = folders_by_account_.find(acc.account_id);
        if (it != folders_by_account_.end()) {
            for (const auto& f : it->second) {
                int32_t f_tag = static_cast<int32_t>(nav_targets_.size());
                nav_targets_.push_back({false, acc.account_id, f.folder_id, f.display_name});

                NavigationViewItem fItem;
                fItem.Content(box_value(Utf8ToW(f.display_name.c_str())));
                fItem.Tag(box_value(f_tag));
                FontIcon fIcon;
                fIcon.Glyph(FolderGlyph(f.role));
                fItem.Icon(fIcon);
                accItem.MenuItems().Append(fItem);

                if (!active_nav_.is_unified_inbox
                    && active_nav_.account_id == acc.account_id
                    && active_nav_.folder_id == f.folder_id) {
                    selected_item = fItem;
                }
            }
        }

        NavView().MenuItems().Append(accItem);
    }

    if (selected_item) {
        NavView().SelectedItem(selected_item);
    }
    FolderTitleText().Text(Utf8ToW(active_nav_.title.c_str()));
    suppress_nav_selection_ = false;
}

void MainWindow::RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote)
{
    if (!client_ || account_id.empty()) return;

    auto dq = DispatcherQueue();
    std::thread([this, dq, account_id, refresh_remote]() {
        bm_folder_list_t* folders = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_list_folders(client_, account_id.c_str(), refresh_remote, nullptr, &folders, &err);

        std::vector<FolderEntry> entries;
        std::wstring err_msg;
        if (st == BM_OK && folders) {
            for (size_t i = 0; i < folders->count; ++i) {
                FolderEntry fe;
                fe.folder_id = folders->items[i].folder_id ? folders->items[i].folder_id : "";
                fe.display_name = folders->items[i].display_name ? folders->items[i].display_name : fe.folder_id;
                fe.role = folders->items[i].role;
                entries.push_back(std::move(fe));
            }
            bm_folder_list_free(folders);
        } else {
            err_msg = Utf8ToW(err ? err->message : "Folder fetch failed");
            bm_error_free(err);
        }

        dq.TryEnqueue([this, account_id, st, refresh_remote, entries = std::move(entries), err_msg = std::move(err_msg)]() mutable {
            if (st != BM_OK) {
                if (refresh_remote) {
                    ShowToast(L"Mailbox Sync Failed", err_msg, InfoBarSeverity::Warning);
                }
                return;
            }
            if (entries.empty() && !refresh_remote) return;

            folders_by_account_[account_id] = std::move(entries);
            RebuildNavigationTree();
            SetStatus(L"Connected");
        });
    }).detach();
}

void MainWindow::OnNavSelectionChanged(NavigationView const&, NavigationViewSelectionChangedEventArgs const& args)
{
    if (suppress_nav_selection_) return;
    auto item = args.SelectedItem().try_as<NavigationViewItem>();
    if (!item || !item.Tag()) return;
    int32_t idx = unbox_value_or<int32_t>(item.Tag(), -1);
    if (idx >= 0 && static_cast<size_t>(idx) < nav_targets_.size()) {
        active_nav_ = nav_targets_[static_cast<size_t>(idx)];
        FolderTitleText().Text(Utf8ToW(active_nav_.title.c_str()));
        RefreshMessageListUi();
    }
}

void MainWindow::UpdateActionToolbarState()
{
    ReplyButton().IsEnabled(has_active_msg_);
    ReadButton().IsEnabled(has_active_msg_);
    StarButton().IsEnabled(has_active_msg_);

    if (!has_active_msg_) {
        ReadButtonIcon().Glyph(L"\uE8C3");
        ReadButton().Label(L"Read");
        StarButtonIcon().Glyph(L"\uE734");
        StarButton().Label(L"Star");
        return;
    }

    bool seen = (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = (active_msg_.flags & BM_FLAG_FLAGGED) != 0;
    ReadButtonIcon().Glyph(seen ? L"\uE715" : L"\uE8C3");
    ReadButton().Label(seen ? L"Unread" : L"Read");
    StarButtonIcon().Glyph(starred ? L"\uE735" : L"\uE734");
    StarButton().Label(starred ? L"Starred" : L"Star");
}

void MainWindow::PlayEntranceAnimation(UIElement const& target, CompositeTransform const& transform)
{
    target.Opacity(0.0);
    transform.TranslateY(12.0);

    CubicEase ease;
    ease.EasingMode(EasingMode::EaseOut);

    DoubleAnimation fadeAnim;
    fadeAnim.From(0.0);
    fadeAnim.To(1.0);
    fadeAnim.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(170)));
    fadeAnim.EasingFunction(ease);
    Storyboard::SetTarget(fadeAnim, target);
    Storyboard::SetTargetProperty(fadeAnim, L"Opacity");

    DoubleAnimation slideAnim;
    slideAnim.From(12.0);
    slideAnim.To(0.0);
    slideAnim.Duration(DurationHelper::FromTimeSpan(std::chrono::milliseconds(190)));
    slideAnim.EasingFunction(ease);
    Storyboard::SetTarget(slideAnim, transform);
    Storyboard::SetTargetProperty(slideAnim, L"TranslateY");

    Storyboard sb;
    sb.Children().Append(fadeAnim);
    sb.Children().Append(slideAnim);
    sb.Begin();
}

void MainWindow::OnFilterSelectionChanged(SelectorBar const& sender, SelectorBarSelectionChangedEventArgs const&)
{
    auto sel = sender.SelectedItem();
    if (sel == FilterUnreadItem()) filter_ = MessageFilter::Unread;
    else if (sel == FilterStarredItem()) filter_ = MessageFilter::Starred;
    else filter_ = MessageFilter::All;
    RefreshMessageListUi();
}

void MainWindow::OnAccountSetupClick(IInspectable const&, RoutedEventArgs const&)
{
    // Account & Interface Manager dialog: switch/remember Windows UI era, view/remove accounts, or add one
    StackPanel panel;
    panel.Spacing(10);
    panel.MinWidth(400);

    // Interface Era Switcher (persisted in HKCU\Software\BurnMail\Launcher)
    TextBlock eraTitle;
    eraTitle.Text(L"Interface style (restart & remember)");
    eraTitle.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
    panel.Children().Append(eraTitle);

    Grid eraRow;
    ColumnDefinition ec0, ec1;
    ec0.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
    ec1.Width(GridLengthHelper::Auto());
    eraRow.ColumnDefinitions().Append(ec0);
    eraRow.ColumnDefinitions().Append(ec1);
    eraRow.ColumnSpacing(8);

    ComboBox eraCombo;
    eraCombo.HorizontalAlignment(HorizontalAlignment::Stretch);
    for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
        eraCombo.Items().Append(box_value(BurnMail::Windows::UiEraDisplayName(static_cast<BurnMail::Windows::UiEra>(i))));
    }
    eraCombo.SelectedIndex(static_cast<int>(BurnMail::Windows::LoadPreferredEra()));
    Grid::SetColumn(eraCombo, 0);

    Button switchBtn;
    switchBtn.Content(box_value(L"Switch & Restart"));
    Grid::SetColumn(switchBtn, 1);
    eraRow.Children().Append(eraCombo);
    eraRow.Children().Append(switchBtn);
    panel.Children().Append(eraRow);

    // Auto-Refresh Inbox Interval (default 15 min, shared across UIs)
    TextBlock refreshTitle;
    refreshTitle.Text(L"Auto-Refresh Inbox");
    refreshTitle.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
    panel.Children().Append(refreshTitle);

    ComboBox refreshCombo;
    refreshCombo.HorizontalAlignment(HorizontalAlignment::Stretch);
    for (int m : BurnMail::UiCommon::kAutoRefreshPresets) {
        refreshCombo.Items().Append(box_value(BurnMail::UiCommon::FormatAutoRefreshLabelW(m)));
    }
    refreshCombo.SelectedIndex(BurnMail::UiCommon::AutoRefreshPresetIndex(auto_refresh_minutes_));
    refreshCombo.SelectionChanged([this, refreshCombo](auto const&, auto const&) {
        int idx = std::clamp(refreshCombo.SelectedIndex(), 0, static_cast<int>(BurnMail::UiCommon::kAutoRefreshPresets.size()) - 1);
        int mins = BurnMail::UiCommon::kAutoRefreshPresets[static_cast<size_t>(idx)];
        ConfigureAutoRefreshTimer(mins, true);
        SetStatus(L"Auto-Refresh: " + BurnMail::UiCommon::FormatAutoRefreshLabelW(mins));
    });
    panel.Children().Append(refreshCombo);

    Border sep;
    sep.Height(1);
    sep.Margin(ThicknessHelper::FromLengths(0, 4, 0, 2));
    sep.Background(Application::Current().Resources().Lookup(box_value(L"DividerStrokeColorDefaultBrush")).as<Brush>());
    panel.Children().Append(sep);

    Button msSignInBtn;
    msSignInBtn.Content(box_value(L"Sign in with Microsoft (Outlook)"));
    msSignInBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
    panel.Children().Append(msSignInBtn);

    Button exportQrBtn;
    exportQrBtn.Content(box_value(L"Export Config QR (burnmail://)"));
    exportQrBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
    panel.Children().Append(exportQrBtn);

    TextBlock accTitle;
    accTitle.Text(L"Connected Accounts");
    accTitle.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
    panel.Children().Append(accTitle);

    if (accounts_.empty()) {
        TextBlock emptyAcc;
        emptyAcc.Text(L"No accounts connected yet. Click Add Account below.");
        emptyAcc.Opacity(0.7);
        panel.Children().Append(emptyAcc);
    }

    for (const auto& acc : accounts_) {
        Border rowBorder;
        rowBorder.Background(Application::Current().Resources().Lookup(box_value(L"CardBackgroundFillColorDefaultBrush")).as<Brush>());
        rowBorder.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
        rowBorder.Padding(ThicknessHelper::FromLengths(12, 8, 8, 8));

        Grid row;
        ColumnDefinition c0, c1;
        c0.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        c1.Width(GridLengthHelper::Auto());
        row.ColumnDefinitions().Append(c0);
        row.ColumnDefinitions().Append(c1);

        StackPanel info;
        TextBlock em;
        em.Text(Utf8ToW(acc.email.c_str()));
        em.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
        TextBlock srv;
        std::string srv_meta = acc.imap_host + ":" + std::to_string(acc.imap_port);
        if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) srv_meta += "  (OAuth 2.0)";
        srv.Text(Utf8ToW(srv_meta.c_str()));
        srv.FontSize(11);
        srv.Opacity(0.65);
        info.Children().Append(em);
        info.Children().Append(srv);
        Grid::SetColumn(info, 0);

        Button rmBtn;
        rmBtn.Content(box_value(L"Remove"));
        std::string remove_id = acc.account_id;
        rmBtn.Click([this, remove_id, rowBorder](auto const&, auto const&) {
            if (client_) {
                bm_error_t* err = nullptr;
                bm_account_remove(client_, remove_id.c_str(), &err);
                bm_error_free(err);
            }
            BurnMail::Fluent2::RemoveAccountFromVault(remove_id);
            accounts_.erase(
                std::remove_if(accounts_.begin(), accounts_.end(),
                    [&](const auto& a) { return a.account_id == remove_id; }),
                accounts_.end()
            );
            folders_by_account_.erase(remove_id);
            rowBorder.Visibility(Visibility::Collapsed);
            UpdateAccountsFooterAndCompose();
            RebuildNavigationTree();
            RefreshMessageListUi();
        });
        Grid::SetColumn(rmBtn, 1);

        row.Children().Append(info);
        row.Children().Append(rmBtn);
        rowBorder.Child(row);
        panel.Children().Append(rowBorder);
    }

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Settings & Accounts"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Add Account");
    dlg.CloseButtonText(L"Done");
    dlg.DefaultButton(ContentDialogButton::Primary);

    msSignInBtn.Click([this, dlg](auto const&, auto const&) {
        dlg.Hide();
        StartOutlookOAuthFlow(current_direct_proxy_, {});
    });

    exportQrBtn.Click([this, dlg](auto const&, auto const&) {
        dlg.Hide();
        auto payload = BurnMail::Uri::BuildConfigPayloadFromAccounts(
            accounts_, auto_refresh_minutes_, dark_paper_ ? "Dark" : "Light");
        BurnMail::WinUi::ShowConfigExportQrDialog(GetActiveWindow(), payload);
    });

    switchBtn.Click([this, eraCombo, dlg](auto const&, auto const&) {
        int idx = std::clamp(eraCombo.SelectedIndex(), 0, BurnMail::Windows::kUiEraCount - 1);
        auto era = static_cast<BurnMail::Windows::UiEra>(idx);
        bool should_exit = false;
        if (!BurnMail::Windows::SwitchUiAndRestart(era, BurnMail::Windows::UiEra::Fluent2, &should_exit)) {
            ShowToast(L"UI Not Available", L"That UI binary is not bundled in this package.", InfoBarSeverity::Warning);
        } else if (should_exit) {
            dlg.Hide();
            really_quit_ = true;
            alive_->store(false, std::memory_order_release);
            idle_watch_.StopAll();
            tray_.Shutdown();
            auto dq = DispatcherQueue();
            dq.TryEnqueue([this]() {
                this->Close();
                Application::Current().Exit();
            });
            std::thread([]() {
                std::this_thread::sleep_for(std::chrono::milliseconds(450));
                TerminateProcess(GetCurrentProcess(), 0);
            }).detach();
        } else {
            ShowToast(L"Preference Saved", BurnMail::Windows::UiEraDisplayName(era), InfoBarSeverity::Success);
            dlg.Hide();
        }
    });

    auto op = dlg.ShowAsync();
    op.Completed([this](auto const& asyncOp, auto) {
        if (asyncOp.GetResults() == ContentDialogResult::Primary) {
            OpenAddAccountDialog();
        }
    });
}

void MainWindow::OpenAddAccountDialog()
{
    StackPanel panel;
    panel.Spacing(10);
    panel.MinWidth(380);

    Button msQuickBtn;
    msQuickBtn.Content(box_value(L"Sign in with Microsoft (Outlook)"));
    msQuickBtn.HorizontalAlignment(HorizontalAlignment::Stretch);
    panel.Children().Append(msQuickBtn);

    TextBlock manualLbl;
    manualLbl.Text(L"Or configure IMAP / SMTP manually");
    manualLbl.FontSize(12);
    manualLbl.Opacity(0.7);
    panel.Children().Append(manualLbl);

    TextBox emailBox;
    emailBox.Header(box_value(L"Email"));
    emailBox.PlaceholderText(L"you@example.com");
    emailBox.IsSpellCheckEnabled(false);

    PasswordBox passBox;
    passBox.Header(box_value(L"Password / App Password"));

    Grid imapRow;
    imapRow.ColumnSpacing(8);
    ColumnDefinition ic0, ic1;
    ic0.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
    ic1.Width(GridLengthHelper::FromPixels(86));
    imapRow.ColumnDefinitions().Append(ic0);
    imapRow.ColumnDefinitions().Append(ic1);

    TextBox imapHostBox;
    imapHostBox.Header(box_value(L"IMAP Host"));
    imapHostBox.Text(L"imap.feishu.cn");
    imapHostBox.IsSpellCheckEnabled(false);
    Grid::SetColumn(imapHostBox, 0);

    TextBox imapPortBox;
    imapPortBox.Header(box_value(L"Port"));
    imapPortBox.Text(L"993");
    imapPortBox.IsSpellCheckEnabled(false);
    Grid::SetColumn(imapPortBox, 1);

    imapRow.Children().Append(imapHostBox);
    imapRow.Children().Append(imapPortBox);

    Grid smtpRow;
    smtpRow.ColumnSpacing(8);
    ColumnDefinition sc0, sc1;
    sc0.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
    sc1.Width(GridLengthHelper::FromPixels(86));
    smtpRow.ColumnDefinitions().Append(sc0);
    smtpRow.ColumnDefinitions().Append(sc1);

    TextBox smtpHostBox;
    smtpHostBox.Header(box_value(L"SMTP Host"));
    smtpHostBox.Text(L"smtp.feishu.cn");
    smtpHostBox.IsSpellCheckEnabled(false);
    Grid::SetColumn(smtpHostBox, 0);

    TextBox smtpPortBox;
    smtpPortBox.Header(box_value(L"Port"));
    smtpPortBox.Text(L"465");
    smtpPortBox.IsSpellCheckEnabled(false);
    Grid::SetColumn(smtpPortBox, 1);

    smtpRow.Children().Append(smtpHostBox);
    smtpRow.Children().Append(smtpPortBox);

    CheckBox directProxyBox;
    directProxyBox.Content(box_value(L"Bypass system proxy (Direct connection)"));
    directProxyBox.IsChecked(current_direct_proxy_);

    CheckBox rememberBox;
    rememberBox.Content(box_value(L"Remember securely in Windows Credential Manager"));
    rememberBox.IsChecked(true);

    panel.Children().Append(emailBox);
    panel.Children().Append(passBox);
    panel.Children().Append(imapRow);
    panel.Children().Append(smtpRow);
    panel.Children().Append(directProxyBox);
    panel.Children().Append(rememberBox);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Add Mail Account"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Add & Connect");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    msQuickBtn.Click([this, dlg, emailBox, directProxyBox](auto const&, auto const&) {
        bool direct = directProxyBox.IsChecked() && directProxyBox.IsChecked().Value();
        std::string hint = WToUtf8(emailBox.Text());
        dlg.Hide();
        StartOutlookOAuthFlow(direct, hint);
    });

    auto op = dlg.ShowAsync();
    op.Completed([this, emailBox, passBox, imapHostBox, imapPortBox, smtpHostBox, smtpPortBox, directProxyBox, rememberBox](auto const& asyncOp, auto) {
        if (asyncOp.GetResults() != ContentDialogResult::Primary) return;

        BurnMail::Fluent2::SavedAccount acc;
        acc.email = WToUtf8(emailBox.Text());
        acc.account_id = acc.email;
        acc.password = WToUtf8(passBox.Password());
        acc.imap_host = WToUtf8(imapHostBox.Text());
        acc.imap_port = ParsePort(WToUtf8(imapPortBox.Text()), 993);
        acc.smtp_host = WToUtf8(smtpHostBox.Text());
        acc.smtp_port = ParsePort(WToUtf8(smtpPortBox.Text()), 465);
        acc.direct_proxy = directProxyBox.IsChecked() && directProxyBox.IsChecked().Value();
        bool remember = rememberBox.IsChecked() && rememberBox.IsChecked().Value();

        if (acc.email.empty() || acc.imap_host.empty()) {
            ShowToast(L"Missing Info", L"Email and IMAP host are required.", InfoBarSeverity::Warning);
            return;
        }

        if (!EnsureClientOpen(acc.direct_proxy)) return;

        // Re-register existing accounts if client was recreated for proxy mode change
        for (const auto& existing : accounts_) {
            RegisterAccountInCore(existing);
        }
        if (!RegisterAccountInCore(acc)) return;

        if (remember) {
            BurnMail::Fluent2::SaveAccountToVault(acc);
        }

        bool updated = false;
        for (auto& existing : accounts_) {
            if (existing.account_id == acc.account_id) {
                existing = acc;
                updated = true;
                break;
            }
        }
        if (!updated) {
            accounts_.push_back(acc);
        }

        UpdateAccountsFooterAndCompose();
        RebuildNavigationTree();
        RefreshAccountFoldersAsync(acc.account_id, true);
        ShowToast(L"Account Added", Utf8ToW(acc.email.c_str()), InfoBarSeverity::Success);
    });
}

void MainWindow::OnSyncClick(IInspectable const&, RoutedEventArgs const&)
{
    if (syncing_) return;
    if (accounts_.empty()) {
        ShowToast(L"No Account", L"Add a mail account first.", InfoBarSeverity::Informational);
        return;
    }
    if (!client_) {
        bool direct = accounts_.front().direct_proxy;
        if (!EnsureClientOpen(direct)) {
            return;
        }
        for (const auto& acc : accounts_) RegisterAccountInCore(acc);
    }

    syncing_ = true;
    SyncProgressBar().Visibility(Visibility::Visible);
    SyncButton().IsEnabled(false);
    SetStatus(active_nav_.is_unified_inbox ? L"Syncing all inboxes..." : L"Syncing...");

    auto dq = DispatcherQueue();
    NavTarget nav = active_nav_;
    std::vector<std::string> account_ids;
    if (nav.is_unified_inbox) {
        for (const auto& a : accounts_) account_ids.push_back(a.account_id);
    } else {
        account_ids.push_back(nav.account_id);
    }

    std::thread([this, dq, nav, account_ids = std::move(account_ids)]() {
        std::wstring first_err;
        for (const auto& aid : account_ids) {
            std::string folder = nav.is_unified_inbox ? "INBOX" : nav.folder_id;
            bm_error_t* err = nullptr;
            bm_status_t st = bm_sync_folder(client_, aid.c_str(), folder.c_str(), 25, nullptr, nullptr, nullptr, &err);
            if (st != BM_OK && first_err.empty()) {
                first_err = Utf8ToW((aid + ": " + (err && err->message ? err->message : "sync error")).c_str());
            }
            bm_error_free(err);
        }

        dq.TryEnqueue([this, first_err]() {
            syncing_ = false;
            SyncProgressBar().Visibility(Visibility::Collapsed);
            SyncButton().IsEnabled(true);
            if (!first_err.empty()) {
                SetStatus(L"Sync warning");
                ShowToast(L"Sync Issue", first_err, InfoBarSeverity::Warning);
            } else {
                SetStatus(L"Up to date");
            }
            RefreshMessageListUi();
        });
    }).detach();
}

void MainWindow::RefreshMessageListUi()
{
    if (!active_nav_.is_unified_inbox && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
        suppress_msg_selection_ = true;
        messages_.clear();
        MessageListView().Items().Clear();
        local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
        for (const auto& d : local_drafts_) {
            StackPanel stack;
            stack.Spacing(2);
            stack.Padding(ThicknessHelper::FromLengths(4, 6, 4, 6));

            TextBlock titleTb;
            titleTb.Text(Utf8ToW(d.subject.empty() ? "(No Subject)" : d.subject.c_str()));
            titleTb.FontWeight(Microsoft::UI::Text::FontWeights::SemiBold());
            titleTb.TextTrimming(TextTrimming::CharacterEllipsis);

            std::string meta = (d.to.empty() ? "(No recipient)" : ("To: " + d.to)) + "  ·  " + d.format;
            if (d.attachment_count > 0) meta += "  ·  " + std::to_string(d.attachment_count) + " att";
            TextBlock metaTb;
            metaTb.Text(Utf8ToW(meta.c_str()));
            metaTb.FontSize(11);
            metaTb.Opacity(0.75);
            metaTb.TextTrimming(TextTrimming::CharacterEllipsis);

            TextBlock snipTb;
            snipTb.Text(Utf8ToW(d.body.c_str()));
            snipTb.FontSize(12);
            snipTb.Opacity(0.6);
            snipTb.MaxLines(2);
            snipTb.TextWrapping(TextWrapping::Wrap);
            snipTb.TextTrimming(TextTrimming::CharacterEllipsis);

            stack.Children().Append(titleTb);
            stack.Children().Append(metaTb);
            stack.Children().Append(snipTb);
            MessageListView().Items().Append(stack);
        }
        FolderCountText().Text(std::to_wstring(local_drafts_.size()) + (local_drafts_.size() == 1 ? L" draft" : L" drafts"));
        suppress_msg_selection_ = false;
        UpdateActionToolbarState();
        return;
    }

    if (!client_ || accounts_.empty()) {
        messages_.clear();
        MessageListView().Items().Clear();
        FolderCountText().Text(L"0 messages");
        return;
    }

    std::string query = WToUtf8(SearchBox().Text());
    bm_message_summary_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = BM_OK;

    if (active_nav_.is_unified_inbox) {
        st = bm_query_unified_messages(
            client_,
            BM_FOLDER_INBOX,
            query.empty() ? nullptr : query.c_str(),
            0,
            100,
            &list,
            &err
        );
    } else {
        st = bm_query_messages(
            client_,
            active_nav_.account_id.c_str(),
            active_nav_.folder_id.c_str(),
            query.empty() ? nullptr : query.c_str(),
            0,
            100,
            &list,
            &err
        );
    }

    if (st != BM_OK || !list) {
        bm_error_free(err);
        return;
    }

    suppress_msg_selection_ = true;
    messages_.clear();
    MessageListView().Items().Clear();

    int restore_idx = -1;
    size_t shown = 0;
    bool show_account_badge = active_nav_.is_unified_inbox && accounts_.size() > 1;

    for (size_t i = 0; i < list->count; ++i) {
        const auto& m = list->items[i];
        bool unread = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;

        if (filter_ == MessageFilter::Unread && !unread) continue;
        if (filter_ == MessageFilter::Starred && !starred) continue;

        std::string aid = (m.account_id && m.account_id[0] != '\0') ? m.account_id : active_nav_.account_id;
        std::string fid = (m.folder_id && m.folder_id[0] != '\0') ? m.folder_id : active_nav_.folder_id;
        std::string uid = m.message_uid ? m.message_uid : "";
        std::string email = m.from.email ? m.from.email : "";
        std::string sender = (m.from.display_name && m.from.display_name[0] != '\0') ? m.from.display_name : email;
        std::string subject = (m.subject && m.subject[0] != '\0') ? m.subject : "(no subject)";
        std::string msg_id = m.message_id ? m.message_id : "";
        uint32_t flags = m.flags;

        if (has_active_msg_ && active_msg_.account_id == aid && active_msg_.folder_id == fid && active_msg_.uid == uid) {
            restore_idx = static_cast<int>(messages_.size());
            active_msg_.flags = flags;
        }
        messages_.push_back({aid, fid, uid, email, sender, subject, msg_id, flags});
        ++shown;

        Grid card;
        card.Padding(ThicknessHelper::FromLengths(6, 10, 8, 10));
        card.ColumnSpacing(10);

        MenuFlyout flyout;
        MenuFlyoutItem readItem;
        readItem.Text(unread ? L"Mark as Read" : L"Mark as Unread");
        readItem.Click([this, aid, fid, uid, flags](auto const&, auto const&) {
            ToggleFlagForMsg(aid, fid, uid, flags, BM_FLAG_SEEN);
        });

        MenuFlyoutItem starItem;
        starItem.Text(starred ? L"Remove Star" : L"Star Message");
        starItem.Click([this, aid, fid, uid, flags](auto const&, auto const&) {
            ToggleFlagForMsg(aid, fid, uid, flags, BM_FLAG_FLAGGED);
        });

        MenuFlyoutItem replyItem;
        replyItem.Text(L"Reply");
        replyItem.Click([this, aid, fid, uid](auto const&, auto const&) {
            for (const auto& entry : messages_) {
                if (entry.account_id == aid && entry.folder_id == fid && entry.uid == uid) {
                    active_msg_ = entry;
                    has_active_msg_ = true;
                    LoadAndRenderMessage(entry);
                    ShowInlineReply();
                    break;
                }
            }
        });

        flyout.Items().Append(readItem);
        flyout.Items().Append(starItem);
        flyout.Items().Append(MenuFlyoutSeparator());
        flyout.Items().Append(replyItem);
        card.ContextFlyout(flyout);

        ColumnDefinition c0, c1, c2;
        c0.Width(GridLengthHelper::FromPixels(8));
        c1.Width(GridLengthHelper::Auto());
        c2.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        card.ColumnDefinitions().Append(c0);
        card.ColumnDefinitions().Append(c1);
        card.ColumnDefinitions().Append(c2);

        Shapes::Ellipse dot;
        dot.Width(7);
        dot.Height(7);
        dot.Fill(SolidColorBrush(Windows::UI::Color{255, 0, 120, 212}));
        dot.VerticalAlignment(VerticalAlignment::Center);
        dot.Opacity(unread ? 1.0 : 0.0);
        Grid::SetColumn(dot, 0);
        card.Children().Append(dot);

        std::wstring wsender = Utf8ToW(sender.c_str());
        PersonPicture avatar;
        avatar.Width(34);
        avatar.Height(34);
        avatar.DisplayName(wsender);
        avatar.VerticalAlignment(VerticalAlignment::Top);
        avatar.Margin(ThicknessHelper::FromLengths(0, 2, 0, 0));
        Grid::SetColumn(avatar, 1);
        card.Children().Append(avatar);

        StackPanel textStack;
        textStack.Spacing(2);

        Grid topRow;
        ColumnDefinition tc0, tc1;
        tc0.Width(GridLengthHelper::FromValueAndType(1, GridUnitType::Star));
        tc1.Width(GridLengthHelper::Auto());
        topRow.ColumnDefinitions().Append(tc0);
        topRow.ColumnDefinitions().Append(tc1);

        TextBlock fromTb;
        fromTb.Text(wsender);
        fromTb.FontSize(13);
        fromTb.FontWeight(unread ? Microsoft::UI::Text::FontWeights::SemiBold() : Microsoft::UI::Text::FontWeights::Normal());
        fromTb.TextTrimming(TextTrimming::CharacterEllipsis);
        Grid::SetColumn(fromTb, 0);

        TextBlock dateTb;
        dateTb.Text((starred ? L"\u2605 " : L"") + FormatDateShortW(m.date_ms));
        dateTb.FontSize(11);
        dateTb.Opacity(0.65);
        dateTb.Margin(ThicknessHelper::FromLengths(8, 0, 0, 0));
        Grid::SetColumn(dateTb, 1);

        topRow.Children().Append(fromTb);
        topRow.Children().Append(dateTb);

        TextBlock subjTb;
        subjTb.Text(Utf8ToW(subject.c_str()));
        subjTb.FontSize(13);
        subjTb.FontWeight(unread ? Microsoft::UI::Text::FontWeights::SemiBold() : Microsoft::UI::Text::FontWeights::Normal());
        subjTb.TextTrimming(TextTrimming::CharacterEllipsis);

        TextBlock snipTb;
        snipTb.Text(Utf8ToW(m.snippet ? m.snippet : ""));
        snipTb.FontSize(12);
        snipTb.Opacity(0.62);
        snipTb.MaxLines(2);
        snipTb.TextWrapping(TextWrapping::Wrap);
        snipTb.TextTrimming(TextTrimming::CharacterEllipsis);

        textStack.Children().Append(topRow);
        textStack.Children().Append(subjTb);
        textStack.Children().Append(snipTb);

        if (show_account_badge) {
            TextBlock badgeTb;
            badgeTb.Text(Utf8ToW(EmailForAccountId(aid).c_str()));
            badgeTb.FontSize(10);
            badgeTb.Opacity(0.55);
            badgeTb.TextTrimming(TextTrimming::CharacterEllipsis);
            textStack.Children().Append(badgeTb);
        }

        Grid::SetColumn(textStack, 2);
        card.Children().Append(textStack);

        MessageListView().Items().Append(card);
    }

    if (restore_idx >= 0) {
        MessageListView().SelectedIndex(restore_idx);
    }
    suppress_msg_selection_ = false;
    UpdateActionToolbarState();

    FolderCountText().Text(std::to_wstring(shown) + (shown == 1 ? L" message" : L" messages"));
    bm_message_summary_list_free(list);
}

void MainWindow::OnMessageSelectionChanged(IInspectable const&, SelectionChangedEventArgs const&)
{
    if (suppress_msg_selection_) return;
    int idx = MessageListView().SelectedIndex();
    if (!active_nav_.is_unified_inbox && active_nav_.folder_id == "__LOCAL_DRAFTS__") {
        if (idx >= 0 && static_cast<size_t>(idx) < local_drafts_.size()) {
            OpenLocalDraftInCompose(local_drafts_[static_cast<size_t>(idx)].draft_id);
        }
        return;
    }
    if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) {
        if (compose_mode_) HideFullCompose();
        HideInlineReply();
        active_msg_ = messages_[static_cast<size_t>(idx)];
        has_active_msg_ = true;
        UpdateActionToolbarState();
        LoadAndRenderMessage(active_msg_);
    }
}

void MainWindow::OnSearchTextChanged(AutoSuggestBox const&, AutoSuggestBoxTextChangedEventArgs const&)
{
    RefreshMessageListUi();
}

void MainWindow::LoadAndRenderMessage(const MsgEntry& msg)
{
    if (!client_) return;

    bm_message_detail_t* detail = nullptr;
    bm_error_t* err = nullptr;
    if (bm_fetch_message(client_, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(), nullptr, &detail, &err) != BM_OK || !detail) {
        ShowToast(L"Load Failed", Utf8ToW(err ? err->message : ""), InfoBarSeverity::Error);
        bm_error_free(err);
        return;
    }

    EmptyReadingState().Visibility(Visibility::Collapsed);
    MailHeaderPanel().Visibility(Visibility::Visible);
    MailBodyCard().Visibility(Visibility::Visible);

    std::string subj = (detail->summary.subject && detail->summary.subject[0] != '\0') ? detail->summary.subject : "(no subject)";
    std::string email = detail->summary.from.email ? detail->summary.from.email : "";
    std::string name = (detail->summary.from.display_name && detail->summary.from.display_name[0] != '\0') ? detail->summary.from.display_name : email;

    active_msg_.from_email = email;
    active_msg_.from_name = name;
    active_msg_.subject = subj;
    active_msg_.message_id = detail->summary.message_id ? detail->summary.message_id : "";
    active_msg_.flags = detail->summary.flags;
    UpdateActionToolbarState();

    std::wstring wname = Utf8ToW(name.c_str());
    SubjectText().Text(Utf8ToW(subj.c_str()));
    FromNameText().Text(wname);
    FromEmailText().Text(Utf8ToW(email.c_str()));
    DateText().Text(FormatDateFullW(detail->summary.date_ms));
    HeaderAvatar().DisplayName(wname);

    if (detail->body_html && detail->body_html[0] != '\0') {
        current_is_plain_ = false;
        current_html_ = detail->body_html;
        current_plain_text_.clear();
    } else if (detail->body_plain && detail->body_plain[0] != '\0') {
        current_is_plain_ = true;
        current_plain_text_ = detail->body_plain;
        current_html_.clear();
    } else {
        current_is_plain_ = true;
        current_plain_text_ = "(empty message)";
        current_html_.clear();
    }
    html_renderer_.ClearInlineAssets();
    active_attachments_ = BurnMail::UiCommon::ExtractVisibleAttachments(detail);
    RebuildReadAttachmentsUi();
    std::vector<std::pair<std::string, std::string>> inline_parts;
    for (size_t i = 0; i < detail->attachment_count; ++i) {
        const auto& att = detail->attachments[i];
        if (att.part_id && att.part_id[0] && att.content_id && att.content_id[0]) {
            inline_parts.emplace_back(att.part_id, att.content_id);
        }
    }
    bm_message_detail_free(detail);

    uint64_t seq = msg_load_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (!inline_parts.empty()) {
        auto dq = DispatcherQueue();
        auto alive = alive_;
        bm_client_t* cli = client_;
        std::thread([this, dq, alive, cli, msg, seq, inline_parts = std::move(inline_parts)]() {
            auto assets = BurnMail::UiCommon::FetchInlineCidAttachments(cli, msg.account_id, msg.folder_id, msg.uid, inline_parts);
            if (!assets.empty() && alive->load(std::memory_order_acquire)) {
                dq.TryEnqueue([this, alive, seq, assets = std::move(assets)]() mutable {
                    if (!alive->load(std::memory_order_acquire) || msg_load_seq_.load(std::memory_order_acquire) != seq) return;
                    html_renderer_.SetInlineAssets(std::move(assets));
                    RenderCurrentHtml();
                });
            }
        }).detach();
    }

    RenderCurrentHtml();
    PlayEntranceAnimation(ReadingContentPanel(), ReadingTransform());
}

void MainWindow::RebuildReadAttachmentsUi()
{
    ReadAttachmentsPanel().Children().Clear();
    if (active_attachments_.empty()) {
        ReadAttachmentsBar().Visibility(Visibility::Collapsed);
        return;
    }
    ReadAttachmentsBar().Visibility(Visibility::Visible);
    for (const auto& att : active_attachments_) {
        Button chip;
        chip.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
        chip.Padding(ThicknessHelper::FromLengths(10, 5, 10, 5));
        StackPanel sp;
        sp.Orientation(Orientation::Horizontal);
        sp.Spacing(6);
        FontIcon ic;
        ic.Glyph(L"\uE723");
        ic.FontSize(12);
        TextBlock tb;
        std::string lbl = att.filename + " (" + BurnMail::UiCommon::FormatByteSize(att.size_bytes) + ")";
        tb.Text(Utf8ToW(lbl.c_str()));
        tb.FontSize(12);
        sp.Children().Append(ic);
        sp.Children().Append(tb);
        chip.Content(sp);
        ToolTipService::SetToolTip(chip, box_value(L"Click to download and save"));
        auto att_copy = att;
        chip.Click([this, att_copy](auto const&, auto const&) {
            DownloadAndSaveAttachment(att_copy);
        });
        ReadAttachmentsPanel().Children().Append(chip);
    }
}

void MainWindow::DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att)
{
    if (!client_ || !has_active_msg_) return;
    std::string dest = BurnMail::UiCommon::PickSaveAttachmentPathWin(GetActiveWindow(), att.filename);
    if (dest.empty()) return;

    SetStatus(L"Downloading " + Utf8ToW(att.filename.c_str()) + L"...");
    auto dq = DispatcherQueue();
    auto alive = alive_;
    bm_client_t* cli = client_;
    MsgEntry msg = active_msg_;

    std::thread([this, dq, alive, cli, msg, att, dest]() {
        uint8_t* bytes = nullptr;
        size_t len = 0;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_fetch_attachment(
            cli, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(),
            att.part_id.c_str(), nullptr, &bytes, &len, &err);
        std::string err_msg;
        bool ok = false;
        if (st == BM_OK) {
            ok = BurnMail::UiCommon::WriteBytesToFile(dest, bytes, len, err_msg);
        } else {
            err_msg = (err && err->message) ? err->message : "Attachment download failed";
        }
        if (bytes) bm_bytes_free(bytes);
        bm_error_free(err);
        if (!alive->load(std::memory_order_acquire)) return;
        dq.TryEnqueue([this, alive, ok, att, err_msg]() {
            if (!alive->load(std::memory_order_acquire)) return;
            if (ok) {
                SetStatus(L"Attachment saved");
                ShowToast(L"Attachment Saved", Utf8ToW(att.filename.c_str()), InfoBarSeverity::Success);
            } else {
                SetStatus(L"Download failed");
                ShowToast(L"Attachment Error", Utf8ToW(err_msg.c_str()), InfoBarSeverity::Error);
            }
        });
    }).detach();
}

void MainWindow::PickComposeAttachments()
{
    auto paths = BurnMail::UiCommon::PickFilesToAttachWin(GetActiveWindow());
    if (paths.empty()) return;
    for (const auto& p : paths) {
        BurnMail::UiCommon::DraftAttachment da;
        std::string err;
        if (BurnMail::UiCommon::ReadFileToDraftAttachment(p, da, err)) {
            compose_attachments_.push_back(std::move(da));
        } else {
            ShowToast(L"Cannot Attach File", Utf8ToW(err.c_str()), InfoBarSeverity::Warning);
        }
    }
    RebuildComposeAttachmentsUi();
}

void MainWindow::RebuildComposeAttachmentsUi()
{
    ComposeAttachmentsPanel().Children().Clear();
    if (compose_attachments_.empty()) {
        ComposeAttachmentsBar().Visibility(Visibility::Collapsed);
        return;
    }
    ComposeAttachmentsBar().Visibility(Visibility::Visible);
    for (size_t i = 0; i < compose_attachments_.size(); ++i) {
        const auto& da = compose_attachments_[i];
        Button chip;
        chip.CornerRadius(CornerRadiusHelper::FromUniformRadius(6));
        chip.Padding(ThicknessHelper::FromLengths(10, 4, 10, 4));
        std::string lbl = da.filename + " (" + BurnMail::UiCommon::FormatByteSize(da.bytes.size()) + ")  \xC3\x97";
        chip.Content(box_value(Utf8ToW(lbl.c_str())));
        ToolTipService::SetToolTip(chip, box_value(L"Click to remove attachment"));
        chip.Click([this, idx = i](auto const&, auto const&) {
            if (idx < compose_attachments_.size()) {
                compose_attachments_.erase(compose_attachments_.begin() + static_cast<ptrdiff_t>(idx));
                RebuildComposeAttachmentsUi();
            }
        });
        ComposeAttachmentsPanel().Children().Append(chip);
    }
}

void MainWindow::RenderCurrentHtml()
{
    std::string html_to_render = current_html_;
    if (current_is_plain_) {
        const char* bg = dark_paper_ ? "#1f1f1f" : "#ffffff";
        const char* fg = dark_paper_ ? "#e6e6e6" : "#1b1b1b";
        html_to_render = std::string("<html><body style='background:") + bg
            + ";color:" + fg
            + ";font-family:Segoe UI,Microsoft YaHei;font-size:14.5px;line-height:1.65;margin:8px'>"
            + EscapeHtml(current_plain_text_)
            + "</body></html>";
        MailBodyCard().Background(SolidColorBrush(
            dark_paper_ ? Windows::UI::Color{255, 31, 31, 31} : Windows::UI::Color{255, 255, 255, 255}
        ));
    } else {
        MailBodyCard().Background(SolidColorBrush(Windows::UI::Color{255, 255, 255, 255}));
    }

    if (html_to_render.empty()) return;

    float viewport_w = static_cast<float>(BodyScrollViewer().ActualWidth()) - 96.0f;
    if (viewport_w < 320.0f) viewport_w = 640.0f;
    float scale = static_cast<float>(RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0);

    if (html_renderer_.LoadHtml(html_to_render, viewport_w)) {
        Media::Imaging::WriteableBitmap wb{ nullptr };
        float lw = 0.0f, lh = 0.0f;
        if (html_renderer_.RenderToBitmap(viewport_w, scale, wb, lw, lh)) {
            HtmlCanvasImage().Width(lw);
            HtmlCanvasImage().Height(lh);
            HtmlCanvasImage().Source(wb);
            HtmlSelectionCanvas().Width(lw);
            HtmlSelectionCanvas().Height(lh);
            ClearHtmlSelection();
        }
    }
}

void MainWindow::OnTogglePaperThemeClick(IInspectable const&, RoutedEventArgs const&)
{
    dark_paper_ = !dark_paper_;
    PaperThemeIcon().Glyph(dark_paper_ ? L"\uE706" : L"\uE708");
    if (current_is_plain_) {
        RenderCurrentHtml();
    }
}

void MainWindow::OnReadingPaneSizeChanged(IInspectable const&, SizeChangedEventArgs const&)
{
    if (dragging_nav_splitter_ || dragging_list_splitter_) return;
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
}

void MainWindow::ApplyNavPaneWidth(double width, bool persist)
{
    double max_w = 480.0;
    double root_w = RootGrid().ActualWidth();
    if (root_w > 600.0) {
        max_w = std::min(max_w, std::max(220.0, root_w - list_pane_width_ - 320.0));
    }
    nav_pane_width_ = std::clamp(width, 180.0, max_w);
    NavView().OpenPaneLength(nav_pane_width_);
    if (NavView().IsPaneOpen()) {
        TitleBarLeftCol().Width(GridLengthHelper::FromPixels(std::max(nav_pane_width_, 220.0)));
        DispatcherQueue().TryEnqueue([this]() { UpdateTitleBarPassthroughRegions(); });
    }
    if (persist) {
        SavePaneWidths();
    }
}

void MainWindow::ApplyListPaneWidth(double width, bool persist)
{
    double max_w = 620.0;
    double ws_w = WorkspaceGrid().ActualWidth();
    if (ws_w > 500.0) {
        max_w = std::min(max_w, std::max(260.0, ws_w - 320.0));
    }
    list_pane_width_ = std::clamp(width, 250.0, max_w);
    MessageListCol().Width(GridLengthHelper::FromPixels(list_pane_width_));
    if (persist) {
        SavePaneWidths();
    }
}

void MainWindow::LoadPaneWidths()
{
    DWORD nav_w = 0, list_w = 0;
    DWORD cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent2", L"NavPaneWidth", RRF_RT_REG_DWORD, nullptr, &nav_w, &cb) == ERROR_SUCCESS
        && nav_w >= 180 && nav_w <= 480) {
        nav_pane_width_ = static_cast<double>(nav_w);
    }
    cb = sizeof(DWORD);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent2", L"ListPaneWidth", RRF_RT_REG_DWORD, nullptr, &list_w, &cb) == ERROR_SUCCESS
        && list_w >= 250 && list_w <= 620) {
        list_pane_width_ = static_cast<double>(list_w);
    }
    NavView().OpenPaneLength(nav_pane_width_);
    TitleBarLeftCol().Width(GridLengthHelper::FromPixels(std::max(nav_pane_width_, 220.0)));
    MessageListCol().Width(GridLengthHelper::FromPixels(list_pane_width_));
}

void MainWindow::SavePaneWidths() const
{
    DWORD nav_w = static_cast<DWORD>(nav_pane_width_ + 0.5);
    DWORD list_w = static_cast<DWORD>(list_pane_width_ + 0.5);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent2", L"NavPaneWidth", REG_DWORD, &nav_w, sizeof(nav_w));
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\BurnMail\\Fluent2", L"ListPaneWidth", REG_DWORD, &list_w, sizeof(list_w));
}

void MainWindow::OnNavSplitterPointerEntered(IInspectable const&, Input::PointerRoutedEventArgs const&)
{
    hovering_nav_splitter_ = true;
    NavSplitterVisual().Opacity(dragging_nav_splitter_ ? 1.0 : 0.75);
}

void MainWindow::OnNavSplitterPointerExited(IInspectable const&, Input::PointerRoutedEventArgs const&)
{
    hovering_nav_splitter_ = false;
    if (!dragging_nav_splitter_) {
        NavSplitterVisual().Opacity(0.0);
    }
}

void MainWindow::OnNavSplitterPointerPressed(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    auto pt = args.GetCurrentPoint(RootGrid());
    if (!pt.Properties().IsLeftButtonPressed()) return;
    dragging_nav_splitter_ = true;
    drag_start_x_ = pt.Position().X;
    drag_start_width_ = NavView().OpenPaneLength();
    NavPaneSplitter().CapturePointer(args.Pointer());
    NavSplitterVisual().Opacity(1.0);
    args.Handled(true);
}

void MainWindow::OnNavSplitterPointerMoved(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    if (!dragging_nav_splitter_) return;
    double cur_x = args.GetCurrentPoint(RootGrid()).Position().X;
    ApplyNavPaneWidth(drag_start_width_ + (cur_x - drag_start_x_), false);
    args.Handled(true);
}

void MainWindow::OnNavSplitterPointerReleased(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    if (!dragging_nav_splitter_) return;
    dragging_nav_splitter_ = false;
    NavPaneSplitter().ReleasePointerCaptures();
    NavSplitterVisual().Opacity(hovering_nav_splitter_ ? 0.75 : 0.0);
    SavePaneWidths();
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
    args.Handled(true);
}

void MainWindow::OnNavSplitterPointerCaptureLost(IInspectable const&, Input::PointerRoutedEventArgs const&)
{
    if (!dragging_nav_splitter_) return;
    dragging_nav_splitter_ = false;
    NavSplitterVisual().Opacity(hovering_nav_splitter_ ? 0.75 : 0.0);
    SavePaneWidths();
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
}

void MainWindow::OnNavSplitterDoubleTapped(IInspectable const&, Input::DoubleTappedRoutedEventArgs const& args)
{
    ApplyNavPaneWidth(268.0, true);
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
    args.Handled(true);
}

void MainWindow::OnListSplitterPointerEntered(IInspectable const&, Input::PointerRoutedEventArgs const&)
{
    hovering_list_splitter_ = true;
    ListSplitterVisual().Opacity(dragging_list_splitter_ ? 1.0 : 0.75);
}

void MainWindow::OnListSplitterPointerExited(IInspectable const&, Input::PointerRoutedEventArgs const&)
{
    hovering_list_splitter_ = false;
    if (!dragging_list_splitter_) {
        ListSplitterVisual().Opacity(0.0);
    }
}

void MainWindow::OnListSplitterPointerPressed(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    auto pt = args.GetCurrentPoint(RootGrid());
    if (!pt.Properties().IsLeftButtonPressed()) return;
    dragging_list_splitter_ = true;
    drag_start_x_ = pt.Position().X;
    drag_start_width_ = MessageListCol().ActualWidth();
    ListPaneSplitter().CapturePointer(args.Pointer());
    ListSplitterVisual().Opacity(1.0);
    args.Handled(true);
}

void MainWindow::OnListSplitterPointerMoved(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    if (!dragging_list_splitter_) return;
    double cur_x = args.GetCurrentPoint(RootGrid()).Position().X;
    ApplyListPaneWidth(drag_start_width_ + (cur_x - drag_start_x_), false);
    args.Handled(true);
}

void MainWindow::OnListSplitterPointerReleased(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    if (!dragging_list_splitter_) return;
    dragging_list_splitter_ = false;
    ListPaneSplitter().ReleasePointerCaptures();
    ListSplitterVisual().Opacity(hovering_list_splitter_ ? 0.75 : 0.0);
    SavePaneWidths();
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
    args.Handled(true);
}

void MainWindow::OnListSplitterPointerCaptureLost(IInspectable const&, Input::PointerRoutedEventArgs const&)
{
    if (!dragging_list_splitter_) return;
    dragging_list_splitter_ = false;
    ListSplitterVisual().Opacity(hovering_list_splitter_ ? 0.75 : 0.0);
    SavePaneWidths();
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
}

void MainWindow::OnListSplitterDoubleTapped(IInspectable const&, Input::DoubleTappedRoutedEventArgs const& args)
{
    ApplyListPaneWidth(356.0, true);
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
    args.Handled(true);
}

void MainWindow::ApplyHtmlSelection(const BurnMail::Fluent2::HtmlRendererD2D::TextSelection& sel)
{
    html_selected_text_ = sel.text;
    auto canvas = HtmlSelectionCanvas();
    canvas.Children().Clear();
    if (sel.rects.empty()) return;
    SolidColorBrush brush(Windows::UI::Color{76, 0, 120, 212});
    for (const auto& r : sel.rects) {
        Shapes::Rectangle rect;
        rect.Width(std::max(1.0f, r.width));
        rect.Height(std::max(1.0f, r.height));
        rect.RadiusX(2.0);
        rect.RadiusY(2.0);
        rect.Fill(brush);
        rect.IsHitTestVisible(false);
        Canvas::SetLeft(rect, r.x);
        Canvas::SetTop(rect, r.y);
        canvas.Children().Append(rect);
    }
}

void MainWindow::ClearHtmlSelection()
{
    html_selected_text_.clear();
    HtmlSelectionCanvas().Children().Clear();
}

void MainWindow::OnHtmlCanvasPointerReleased(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    auto pt = args.GetCurrentPoint(HtmlCanvasImage()).Position();
    bool was_dragged = html_dragged_;
    if (html_selecting_) {
        html_selecting_ = false;
        html_dragged_ = false;
        HtmlCanvasImage().ReleasePointerCapture(args.Pointer());
    }
    if (!was_dragged) {
        std::string url = html_renderer_.HitTestLink(static_cast<float>(pt.X), static_cast<float>(pt.Y));
        if (!url.empty()) {
            std::wstring wurl = Utf8ToW(url.c_str());
            ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            SetStatus(L"Opened link");
        }
    }
}

void MainWindow::ToggleFlagForMsg(
    const std::string& account_id,
    const std::string& folder_id,
    const std::string& uid,
    uint32_t current_flags,
    uint32_t flag
) {
    if (!client_ || account_id.empty() || uid.empty()) return;
    bool has_flag = (current_flags & flag) != 0;
    uint32_t add_f = has_flag ? 0 : flag;
    uint32_t rem_f = has_flag ? flag : 0;

    SetStatus(L"Updating...");
    auto dq = DispatcherQueue();
    std::thread([this, dq, account_id, folder_id, uid, add_f, rem_f]() {
        const char* uid_ptr = uid.c_str();
        bm_error_t* err = nullptr;
        bm_status_t st = bm_set_message_flags(client_, account_id.c_str(), folder_id.c_str(), &uid_ptr, 1, add_f, rem_f, nullptr, &err);
        std::wstring err_msg = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);

        dq.TryEnqueue([this, st, err_msg]() {
            if (st == BM_OK) {
                SetStatus(L"Updated");
                RefreshMessageListUi();
            } else {
                SetStatus(L"Update failed");
                ShowToast(L"Flag Update Failed", err_msg, InfoBarSeverity::Error);
            }
        });
    }).detach();
}

void MainWindow::OnToggleReadClick(IInspectable const&, RoutedEventArgs const&)
{
    if (!has_active_msg_) return;
    ToggleFlagForMsg(active_msg_.account_id, active_msg_.folder_id, active_msg_.uid, active_msg_.flags, BM_FLAG_SEEN);
}

void MainWindow::OnToggleStarClick(IInspectable const&, RoutedEventArgs const&)
{
    if (!has_active_msg_) return;
    ToggleFlagForMsg(active_msg_.account_id, active_msg_.folder_id, active_msg_.uid, active_msg_.flags, BM_FLAG_FLAGGED);
}

void MainWindow::ShowFullCompose(const std::wstring& to, const std::wstring& subject)
{
    if (!client_ || accounts_.empty()) {
        ShowToast(L"No Account", L"Add an account first.", InfoBarSeverity::Informational);
        return;
    }
    HideInlineReply();
    active_draft_id_.clear();
    compose_mode_ = true;

    // Default From ComboBox to the currently active account if viewing one
    if (!active_nav_.is_unified_inbox && !active_nav_.account_id.empty()) {
        for (size_t i = 0; i < accounts_.size(); ++i) {
            if (accounts_[i].account_id == active_nav_.account_id) {
                ComposeFromCombo().SelectedIndex(static_cast<int32_t>(i));
                break;
            }
        }
    }

    ComposeToBox().Text(to);
    ComposeCcBox().Text(L"");
    ComposeSubjectBox().Text(subject);
    ComposeBodyBox().Text(L"");
    compose_attachments_.clear();
    RebuildComposeAttachmentsUi();
    ComposeModeSelector().SelectedItem(ComposeWriteTab());
    ComposeBodyBox().Visibility(Visibility::Visible);
    ComposePreviewScrollViewer().Visibility(Visibility::Collapsed);
    ReadingModePane().Visibility(Visibility::Collapsed);
    ComposeModePane().Visibility(Visibility::Visible);
    PlayEntranceAnimation(ComposeModePane(), ComposeTransform());
    if (to.empty()) ComposeToBox().Focus(FocusState::Programmatic);
    else ComposeBodyBox().Focus(FocusState::Programmatic);
}

void MainWindow::HideFullCompose()
{
    compose_mode_ = false;
    ComposeModePane().Visibility(Visibility::Collapsed);
    ReadingModePane().Visibility(Visibility::Visible);
}

void MainWindow::RenderComposePreview()
{
    std::string md = WToUtf8(ComposeBodyBox().Text());
    if (md.empty()) {
        md = "*Nothing to preview yet...*";
    }

    auto chk = ComposeMarkdownToggle().IsChecked();
    bool use_md = chk ? chk.Value() : true;
    std::string html;
    std::unordered_map<std::string, std::vector<uint8_t>> assets;
    bool is_typst = (md.rfind("#import", 0) == 0 || md.rfind("#include", 0) == 0 ||
                     md.rfind("#set ", 0) == 0 || md.rfind("#show ", 0) == 0 || md.rfind("// typst", 0) == 0);
    if (use_md) {
        bm_compiled_markdown_t* compiled = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = BM_ERR_INTERNAL;
        if (is_typst) {
            bm_typst_options_t topts{};
            topts.struct_size = sizeof(topts);
            topts.flags       = BM_TYPST_DEFAULT | (dark_paper_ ? BM_TYPST_DARK_THEME : 0);
            st = bm_typst_compile(md.data(), md.size(), &topts, &compiled, &err);
        } else {
            BurnMail::WinCommon::WinMathRenderConfig math_cfg{ dark_paper_, 14.5f };
            bm_markdown_options_t mopts{};
            mopts.struct_size    = sizeof(mopts);
            mopts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS | (dark_paper_ ? BM_MD_DARK_THEME : 0);
            mopts.math_renderer  = &BurnMail::WinCommon::RenderLatexToPngWin;
            mopts.math_user_data = &math_cfg;
            st = bm_markdown_compile(md.data(), md.size(), &mopts, &compiled, &err);
        }
        if (st == BM_OK && compiled && compiled->html) {
            html = compiled->html;
            for (size_t i = 0; i < compiled->inline_asset_count; ++i) {
                const auto& a = compiled->inline_assets[i];
                if (a.content_id && a.data && a.data_len > 0) {
                    assets[a.content_id] = std::vector<uint8_t>(a.data, a.data + a.data_len);
                }
            }
        }
        bm_error_free(err);
        bm_compiled_markdown_free(compiled);
    } else {
        const char* bg = dark_paper_ ? "#1f1f1f" : "#ffffff";
        const char* fg = dark_paper_ ? "#e6e6e6" : "#1b1b1b";
        html = std::string("<html><body style='background:") + bg
            + ";color:" + fg
            + ";font-family:Segoe UI,Microsoft YaHei;font-size:14.5px;line-height:1.65;margin:8px'>"
            + EscapeHtml(md) + "</body></html>";
    }

    ComposePreviewCard().Background(SolidColorBrush(
        dark_paper_ ? Windows::UI::Color{255, 31, 31, 31} : Windows::UI::Color{255, 255, 255, 255}));

    float viewport_w = static_cast<float>(ComposeModePane().ActualWidth()) - 88.0f;
    if (viewport_w < 320.0f) viewport_w = 600.0f;
    float scale = static_cast<float>(RootGrid().XamlRoot() ? RootGrid().XamlRoot().RasterizationScale() : 1.0);

    compose_preview_renderer_.SetDarkBackground(dark_paper_);
    compose_preview_renderer_.SetInlineAssets(std::move(assets));
    if (compose_preview_renderer_.LoadHtml(html, viewport_w)) {
        Media::Imaging::WriteableBitmap wb{ nullptr };
        float lw = 0.0f, lh = 0.0f;
        if (compose_preview_renderer_.RenderToBitmap(viewport_w, scale, wb, lw, lh)) {
            ComposePreviewImage().Width(lw);
            ComposePreviewImage().Height(lh);
            ComposePreviewImage().Source(wb);
        }
    }
}

void MainWindow::OnComposeMarkdownToggled(IInspectable const&, RoutedEventArgs const&)
{
    if (!ComposeBodyBox() || !ComposeModeSelector()) return;
    auto chk = ComposeMarkdownToggle().IsChecked();
    bool use_md = chk ? chk.Value() : true;
    ComposeBodyBox().PlaceholderText(use_md
        ? L"Write in Markdown (GFM tables, checklists, > [!NOTE], $LaTeX$)... (Ctrl+Enter to send)"
        : L"Write plain text message... (Ctrl+Enter to send)");
    if (ComposeModeSelector().SelectedItem() == ComposePreviewTab()) {
        RenderComposePreview();
    }
}

void MainWindow::OnComposeModeSelectionChanged(SelectorBar const&, SelectorBarSelectionChangedEventArgs const&)
{
    if (!ComposeBodyBox() || !ComposePreviewScrollViewer() || !ComposePreviewTab()) return;
    bool is_preview = (ComposeModeSelector().SelectedItem() == ComposePreviewTab());
    ComposeBodyBox().Visibility(is_preview ? Visibility::Collapsed : Visibility::Visible);
    ComposePreviewScrollViewer().Visibility(is_preview ? Visibility::Visible : Visibility::Collapsed);
    if (is_preview) {
        RenderComposePreview();
    }
}

void MainWindow::ScheduleComposeLspSync()
{
    if (!compose_mode_) return;
    auto chk = ComposeMarkdownToggle().IsChecked();
    if (chk && !chk.Value()) return;
    std::string body = WToUtf8(ComposeBodyBox().Text());
    bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                     body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";
    uint64_t seq = lsp_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
    auto dq = DispatcherQueue();
    std::thread([this, dq, lang, body, seq]() {
        std::this_thread::sleep_for(std::chrono::milliseconds(280));
        if (lsp_seq_.load(std::memory_order_acquire) != seq) return;
        auto snap = lsp_.SyncAndDiagnose(lang, body);
        std::wstring msg = Utf8ToW(BurnMail::UiCommon::EditorLspController::FormatStatusLine(snap).c_str());
        dq.TryEnqueue([this, seq, msg = std::move(msg)]() {
            if (lsp_seq_.load(std::memory_order_acquire) != seq || !compose_mode_) return;
            SetStatus(msg);
        });
    }).detach();
}

void MainWindow::TriggerComposeCompletion()
{
    if (!compose_mode_) return;
    auto chk = ComposeMarkdownToggle().IsChecked();
    if (chk && !chk.Value()) return;
    std::wstring wfull(ComposeBodyBox().Text().c_str());
    int32_t sel_start = ComposeBodyBox().SelectionStart();
    size_t wpos = std::min<size_t>(static_cast<size_t>(std::max(0, sel_start)), wfull.size());
    std::string pre_utf8 = WToUtf8(winrt::hstring(wfull.substr(0, wpos)));
    std::string full_utf8 = WToUtf8(winrt::hstring(wfull));
    bool is_typst = (full_utf8.rfind("#import", 0) == 0 || full_utf8.rfind("#include", 0) == 0 ||
                     full_utf8.rfind("#set ", 0) == 0 || full_utf8.rfind("#show ", 0) == 0 || full_utf8.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";
    auto dq = DispatcherQueue();

    std::thread([this, dq, lang, full_utf8, cursor_bytes = pre_utf8.size()]() {
        auto items = lsp_.Complete(lang, full_utf8, cursor_bytes);
        if (items.empty()) return;
        dq.TryEnqueue([this, items = std::move(items)]() {
            if (!compose_mode_) return;
            MenuFlyout flyout;
            for (size_t i = 0; i < std::min<size_t>(items.size(), 12); ++i) {
                const auto& ci = items[i];
                MenuFlyoutItem mi;
                std::string lbl = ci.detail.empty() ? ci.label : (ci.label + "   — " + ci.detail);
                mi.Text(Utf8ToW(lbl.c_str()));
                std::string ins = ci.insert_text;
                mi.Click([this, ins](auto const&, auto const&) {
                    std::wstring wf(ComposeBodyBox().Text().c_str());
                    size_t pos = std::min<size_t>(static_cast<size_t>(std::max(0, ComposeBodyBox().SelectionStart())), wf.size());
                    std::string pre = WToUtf8(winrt::hstring(wf.substr(0, pos)));
                    size_t tok_start = pre.size();
                    BurnMail::UiCommon::ExtractTokenPrefix(pre, pre.size(), &tok_start);
                    std::wstring wtok = Utf8ToW(pre.substr(tok_start).c_str());
                    size_t repl_start = (pos >= wtok.size()) ? (pos - wtok.size()) : 0;
                    std::wstring wins = Utf8ToW(ins.c_str());
                    std::wstring next = wf.substr(0, repl_start) + wins + wf.substr(pos);
                    ComposeBodyBox().Text(next);
                    ComposeBodyBox().SelectionStart(static_cast<int32_t>(repl_start + wins.size()));
                });
                flyout.Items().Append(mi);
            }
            flyout.ShowAt(ComposeBodyBox());
        });
    }).detach();
}

void MainWindow::ShowInlineReply()
{
    if (!client_ || accounts_.empty() || !has_active_msg_) return;
    if (compose_mode_) HideFullCompose();
    inline_reply_open_ = true;
    std::wstring target = Utf8ToW(active_msg_.from_name.empty() ? active_msg_.from_email.c_str() : active_msg_.from_name.c_str());
    InlineReplyToText().Text(L"Replying to " + target + L" <" + Utf8ToW(active_msg_.from_email.c_str()) + L">");
    InlineReplyBodyBox().Text(L"");
    InlineReplyCard().Visibility(Visibility::Visible);
    BodyScrollViewer().ChangeView(nullptr, 0.0, nullptr);
    PlayEntranceAnimation(InlineReplyCard(), InlineReplyTransform());
    InlineReplyBodyBox().Focus(FocusState::Programmatic);
}

void MainWindow::HideInlineReply()
{
    inline_reply_open_ = false;
    InlineReplyCard().Visibility(Visibility::Collapsed);
}

void MainWindow::SendMailAsync(
    const std::string& from_account_id,
    const std::string& to,
    const std::string& cc,
    const std::string& subject,
    const std::string& body,
    const std::string& in_reply_to,
    bool is_inline_reply,
    bool compile_markdown
) {
    if (!client_ || from_account_id.empty()) return;
    if (to.empty()) {
        ShowToast(L"Missing Recipient", L"Please enter a recipient email address.", InfoBarSeverity::Warning);
        return;
    }

    SetStatus(L"Sending...");
    FullComposeSendBtn().IsEnabled(false);
    InlineReplySendBtn().IsEnabled(false);

    auto dq = DispatcherQueue();
    auto user_atts = is_inline_reply ? std::vector<BurnMail::UiCommon::DraftAttachment>{} : compose_attachments_;
    std::thread([this, dq, from_account_id, to, cc, subject, body, in_reply_to, is_inline_reply, compile_markdown, user_atts = std::move(user_atts)]() {
        bm_compiled_markdown_t* compiled = nullptr;
        std::vector<bm_attachment_input_t> all_atts;
        if (compile_markdown) {
            bool is_typst = (body.rfind("#import", 0) == 0 || body.rfind("#include", 0) == 0 ||
                             body.rfind("#set ", 0) == 0 || body.rfind("#show ", 0) == 0 || body.rfind("// typst", 0) == 0);
            bm_error_t* merr = nullptr;
            bm_status_t cst = BM_ERR_INTERNAL;
            if (is_typst) {
                bm_typst_options_t topts{};
                topts.struct_size = sizeof(topts);
                topts.flags       = BM_TYPST_DEFAULT;
                cst = bm_typst_compile(body.data(), body.size(), &topts, &compiled, &merr);
            } else {
                BurnMail::WinCommon::WinMathRenderConfig math_cfg{ false, 14.5f };
                bm_markdown_options_t mopts{};
                mopts.struct_size    = sizeof(mopts);
                mopts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
                mopts.math_renderer  = &BurnMail::WinCommon::RenderLatexToPngWin;
                mopts.math_user_data = &math_cfg;
                cst = bm_markdown_compile(body.data(), body.size(), &mopts, &compiled, &merr);
            }
            if (cst == BM_OK && compiled) {
                for (size_t i = 0; i < compiled->inline_asset_count; ++i) {
                    const auto& a = compiled->inline_assets[i];
                    bm_attachment_input_t att{};
                    att.filename = a.filename;
                    att.mime_type = a.mime_type;
                    att.data = a.data;
                    att.data_len = a.data_len;
                    att.content_id = a.content_id;
                    att.is_inline = true;
                    all_atts.push_back(att);
                }
            }
            bm_error_free(merr);
        }
        for (const auto& ua : user_atts) {
            bm_attachment_input_t att{};
            att.filename   = ua.filename.c_str();
            att.mime_type  = ua.mime_type.c_str();
            att.data       = ua.bytes.empty() ? nullptr : ua.bytes.data();
            att.data_len   = ua.bytes.size();
            att.content_id = nullptr;
            att.is_inline  = false;
            all_atts.push_back(att);
        }

        bm_address_t to_addr{nullptr, to.c_str()};
        bm_address_t cc_addr{nullptr, cc.c_str()};
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to = &to_addr;
        draft.to_count = 1;
        if (!cc.empty()) {
            draft.cc = &cc_addr;
            draft.cc_count = 1;
        }
        draft.subject = subject.c_str();
        draft.body_plain = (compiled && compiled->plain_text) ? compiled->plain_text : body.c_str();
        if (compiled && compiled->html) {
            draft.body_html = compiled->html;
        }
        if (!all_atts.empty()) {
            draft.attachments = all_atts.data();
            draft.attachment_count = all_atts.size();
        }
        if (!in_reply_to.empty()) {
            draft.in_reply_to = in_reply_to.c_str();
            draft.references = in_reply_to.c_str();
        }

        bm_error_t* err = nullptr;
        bm_status_t st = bm_send_message(client_, from_account_id.c_str(), &draft, nullptr, &err);
        std::wstring err_msg = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);
        bm_compiled_markdown_free(compiled);

        dq.TryEnqueue([this, st, err_msg, is_inline_reply]() {
            FullComposeSendBtn().IsEnabled(true);
            InlineReplySendBtn().IsEnabled(true);
            if (st == BM_OK) {
                SetStatus(L"Sent");
                if (is_inline_reply) HideInlineReply();
                else {
                    if (!active_draft_id_.empty() && client_) {
                        BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
                        active_draft_id_.clear();
                        RebuildNavigationTree();
                        if (!active_nav_.is_unified_inbox && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageListUi();
                    }
                    compose_attachments_.clear();
                    RebuildComposeAttachmentsUi();
                    HideFullCompose();
                }
                ShowToast(L"Message Sent", L"Delivered via SMTP.", InfoBarSeverity::Success);
            } else {
                SetStatus(L"Send failed");
                ShowToast(L"Send Failed", err_msg, InfoBarSeverity::Error);
            }
        });
    }).detach();
}

void MainWindow::OnComposeClick(IInspectable const&, RoutedEventArgs const&)
{
    ShowFullCompose(L"", L"");
}

void MainWindow::OnReplyClick(IInspectable const&, RoutedEventArgs const&)
{
    ShowInlineReply();
}

void MainWindow::OnFullComposeSendClick(IInspectable const&, RoutedEventArgs const&)
{
    if (accounts_.empty()) return;
    int32_t from_idx = ComposeFromCombo().SelectedIndex();
    if (from_idx < 0 || static_cast<size_t>(from_idx) >= accounts_.size()) from_idx = 0;

    auto chk = ComposeMarkdownToggle().IsChecked();
    bool use_md = chk ? chk.Value() : true;
    SendMailAsync(
        accounts_[static_cast<size_t>(from_idx)].account_id,
        WToUtf8(ComposeToBox().Text()),
        WToUtf8(ComposeCcBox().Text()),
        WToUtf8(ComposeSubjectBox().Text()),
        WToUtf8(ComposeBodyBox().Text()),
        "",
        false,
        use_md
    );
}

void MainWindow::SaveCurrentDraft()
{
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    d.draft_id = active_draft_id_;
    if (!accounts_.empty()) {
        int fi = std::max(0, ComposeFromCombo().SelectedIndex());
        d.account_id = accounts_[static_cast<size_t>(fi % static_cast<int>(accounts_.size()))].account_id;
    }
    d.to          = WToUtf8(ComposeToBox().Text());
    d.cc          = WToUtf8(ComposeCcBox().Text());
    d.subject     = WToUtf8(ComposeSubjectBox().Text());
    d.body        = WToUtf8(ComposeBodyBox().Text());
    d.format      = ComposeMarkdownToggle().IsChecked().GetBoolean() ? "markdown" : "plain";
    d.attachments = compose_attachments_;
    if (d.to.empty() && d.subject.empty() && d.body.empty() && d.attachments.empty()) {
        ShowToast(L"Empty Draft", L"Write something before saving.", InfoBarSeverity::Informational);
        return;
    }
    std::string err;
    std::string id = BurnMail::UiCommon::SaveLocalDraft(client_, d, &err);
    if (!id.empty()) {
        active_draft_id_ = id;
        RebuildNavigationTree();
        if (!active_nav_.is_unified_inbox && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageListUi();
        ShowToast(L"Draft Saved", L"Saved offline in local SQLite.", InfoBarSeverity::Success);
    } else {
        ShowToast(L"Save Failed", Utf8ToW(err.c_str()), InfoBarSeverity::Error);
    }
}

void MainWindow::OpenLocalDraftInCompose(const std::string& draft_id)
{
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    if (!BurnMail::UiCommon::LoadLocalDraft(client_, draft_id, d)) {
        ShowToast(L"Draft Missing", L"Could not load draft.", InfoBarSeverity::Warning);
        return;
    }
    HideInlineReply();
    active_draft_id_ = d.draft_id;
    compose_mode_    = true;
    ComposeToBox().Text(Utf8ToW(d.to.c_str()));
    ComposeCcBox().Text(Utf8ToW(d.cc.c_str()));
    ComposeSubjectBox().Text(Utf8ToW(d.subject.c_str()));
    ComposeBodyBox().Text(Utf8ToW(d.body.c_str()));
    ComposeMarkdownToggle().IsChecked(d.format != "plain");
    compose_attachments_ = std::move(d.attachments);
    RebuildComposeAttachmentsUi();
    ComposeModeSelector().SelectedItem(ComposeWriteTab());
    ComposeBodyBox().Visibility(Visibility::Visible);
    ComposePreviewScrollViewer().Visibility(Visibility::Collapsed);
    ReadingModePane().Visibility(Visibility::Collapsed);
    ComposeModePane().Visibility(Visibility::Visible);
    PlayEntranceAnimation(ComposeModePane(), ComposeTransform());
    ComposeBodyBox().Focus(FocusState::Programmatic);
}

void MainWindow::OnFullComposeDiscardClick(IInspectable const&, RoutedEventArgs const&)
{
    if (!active_draft_id_.empty() && client_) {
        BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
        active_draft_id_.clear();
        RebuildNavigationTree();
        if (!active_nav_.is_unified_inbox && active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageListUi();
    }
    HideFullCompose();
}

void MainWindow::OnInlineReplySendClick(IInspectable const&, RoutedEventArgs const&)
{
    if (!has_active_msg_) return;
    std::string subj = active_msg_.subject;
    if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) {
        subj = "Re: " + subj;
    }
    SendMailAsync(
        active_msg_.account_id,
        active_msg_.from_email,
        "",
        subj,
        WToUtf8(InlineReplyBodyBox().Text()),
        active_msg_.message_id,
        true,
        true
    );
}

void MainWindow::OnInlineReplyDiscardClick(IInspectable const&, RoutedEventArgs const&)
{
    HideInlineReply();
}

void MainWindow::OnAccelNewMail(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    args.Handled(true);
    ShowFullCompose(L"", L"");
}

void MainWindow::OnAccelSync(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    args.Handled(true);
    OnSyncClick(nullptr, nullptr);
}

void MainWindow::OnAccelSearch(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    args.Handled(true);
    SearchBox().Focus(FocusState::Keyboard);
}

void MainWindow::OnAccelReply(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    args.Handled(true);
    ShowInlineReply();
}

void MainWindow::OnAccelToggleRead(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    args.Handled(true);
    OnToggleReadClick(nullptr, nullptr);
}

void MainWindow::OnAccelSend(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    if (compose_mode_) {
        args.Handled(true);
        OnFullComposeSendClick(nullptr, nullptr);
    } else if (inline_reply_open_) {
        args.Handled(true);
        OnInlineReplySendClick(nullptr, nullptr);
    }
}

void MainWindow::OnAccelEscape(Input::KeyboardAccelerator const&, Input::KeyboardAcceleratorInvokedEventArgs const& args)
{
    if (inline_reply_open_) {
        args.Handled(true);
        HideInlineReply();
    } else if (compose_mode_) {
        args.Handled(true);
        HideFullCompose();
    }
}

} // namespace winrt::BurnMailFluent2::implementation
