#include "pch.h"
#include "MainWindow.xaml.h"
#if __has_include("MainWindow.g.cpp")
#    include "MainWindow.g.cpp"
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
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

} // namespace

MainWindow::MainWindow()
{
    InitializeComponent();
    ExtendsContentIntoTitleBar(true);
    SetTitleBar(AppTitleBar());

    if (auto appWin = AppWindow()) {
        appWin.Resize({1280, 820});
    }

    UpdateActionToolbarState();

    BurnMail::Fluent2::SavedAccount restored;
    if (BurnMail::Fluent2::LoadAccountFromVault(restored)) {
        saved_account_ = restored;
        ConnectAccount(saved_account_, false);
    } else {
        bm_client_options_t opts{};
        opts.struct_size = sizeof(opts);
        opts.db_path = "burnmail_fluent2.db";
        opts.proxy.mode = BM_PROXY_SYSTEM;
        bm_error_t* err = nullptr;
        if (bm_client_create(&opts, &client_, &err) != BM_OK) {
            SetStatus(L"Core init failed");
            bm_error_free(err);
        }
    }
}

MainWindow::~MainWindow()
{
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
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
    ComposeButtonLabel().Visibility(Visibility::Visible);
    AccountInfoStack().Visibility(Visibility::Visible);
    AccountGearIcon().Visibility(Visibility::Visible);
}

void MainWindow::OnNavPaneClosing(NavigationView const&, NavigationViewPaneClosingEventArgs const&)
{
    ComposeButtonLabel().Visibility(Visibility::Collapsed);
    AccountInfoStack().Visibility(Visibility::Collapsed);
    AccountGearIcon().Visibility(Visibility::Collapsed);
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

bool MainWindow::ConnectAccount(const BurnMail::Fluent2::SavedAccount& acc, bool persist)
{
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }

    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    opts.db_path = "burnmail_fluent2.db";
    opts.proxy.mode = acc.direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    bm_error_t* err = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(L"Core Error", Utf8ToW(err ? err->message : "Failed to open cache"), InfoBarSeverity::Error);
        bm_error_free(err);
        return false;
    }

    bm_account_config_t cfg{};
    cfg.struct_size = sizeof(cfg);
    cfg.account_id = account_id_.c_str();
    cfg.email = acc.email.c_str();
    cfg.provider = BM_PROVIDER_IMAP_SMTP;
    cfg.auth_kind = BM_AUTH_PASSWORD;
    cfg.imap = {acc.imap_host.c_str(), 993, BM_SECURITY_IMPLICIT_TLS};
    cfg.smtp = {acc.smtp_host.c_str(), 465, BM_SECURITY_IMPLICIT_TLS};
    cfg.username = acc.email.c_str();
    cfg.password = acc.password.c_str();

    if (bm_account_upsert(client_, &cfg, &err) != BM_OK) {
        ShowToast(L"Account Error", Utf8ToW(err ? err->message : "Account setup failed"), InfoBarSeverity::Error);
        bm_error_free(err);
        return false;
    }

    if (persist) {
        BurnMail::Fluent2::SaveAccountToVault(acc);
    }

    saved_account_ = acc;
    account_configured_ = true;
    std::wstring wemail = Utf8ToW(acc.email.c_str());
    AccountSubtitleText().Text(wemail);
    AccountMetaText().Text(acc.direct_proxy ? L"Direct" : L"System Proxy");
    AccountAvatar().DisplayName(wemail);
    ComposeFromText().Text(L"From: " + wemail);
    SetStatus(L"Loading mailboxes...");

    RefreshFolderListUi(false);
    RefreshFolderListUi(true);
    return true;
}

void MainWindow::OnAccountSetupClick(IInspectable const&, RoutedEventArgs const&)
{
    StackPanel panel;
    panel.Spacing(10);

    TextBox emailBox;
    emailBox.Header(box_value(L"Email"));
    emailBox.PlaceholderText(L"you@example.com");
    emailBox.Text(Utf8ToW(saved_account_.email.c_str()));
    emailBox.IsSpellCheckEnabled(false);

    PasswordBox passBox;
    passBox.Header(box_value(L"Password / App Password"));
    passBox.Password(Utf8ToW(saved_account_.password.c_str()));

    TextBox imapHostBox;
    imapHostBox.Header(box_value(L"IMAP Host"));
    imapHostBox.Text(saved_account_.imap_host.empty() ? L"imap.feishu.cn" : Utf8ToW(saved_account_.imap_host.c_str()));
    imapHostBox.IsSpellCheckEnabled(false);

    TextBox smtpHostBox;
    smtpHostBox.Header(box_value(L"SMTP Host"));
    smtpHostBox.Text(saved_account_.smtp_host.empty() ? L"smtp.feishu.cn" : Utf8ToW(saved_account_.smtp_host.c_str()));
    smtpHostBox.IsSpellCheckEnabled(false);

    CheckBox directProxyBox;
    directProxyBox.Content(box_value(L"Bypass system proxy (Direct connection)"));
    directProxyBox.IsChecked(saved_account_.direct_proxy);

    CheckBox rememberBox;
    rememberBox.Content(box_value(L"Remember securely in Windows Credential Manager"));
    rememberBox.IsChecked(true);

    panel.Children().Append(emailBox);
    panel.Children().Append(passBox);
    panel.Children().Append(imapHostBox);
    panel.Children().Append(smtpHostBox);
    panel.Children().Append(directProxyBox);
    panel.Children().Append(rememberBox);

    ContentDialog dlg;
    dlg.XamlRoot(RootGrid().XamlRoot());
    dlg.Title(box_value(L"Connect Mail Account"));
    dlg.Content(panel);
    dlg.PrimaryButtonText(L"Connect");
    dlg.CloseButtonText(L"Cancel");
    dlg.DefaultButton(ContentDialogButton::Primary);

    auto op = dlg.ShowAsync();
    op.Completed([this, emailBox, passBox, imapHostBox, smtpHostBox, directProxyBox, rememberBox](auto const& asyncOp, auto) {
        if (asyncOp.GetResults() != ContentDialogResult::Primary) return;

        BurnMail::Fluent2::SavedAccount acc;
        acc.email = WToUtf8(emailBox.Text());
        acc.password = WToUtf8(passBox.Password());
        acc.imap_host = WToUtf8(imapHostBox.Text());
        acc.smtp_host = WToUtf8(smtpHostBox.Text());
        acc.direct_proxy = directProxyBox.IsChecked() && directProxyBox.IsChecked().Value();
        bool remember = rememberBox.IsChecked() && rememberBox.IsChecked().Value();

        ConnectAccount(acc, remember);
    });
}

void MainWindow::RefreshFolderListUi(bool refresh_remote)
{
    if (!client_ || !account_configured_) return;

    auto dq = DispatcherQueue();
    std::thread([this, dq, refresh_remote]() {
        bm_folder_list_t* folders = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_list_folders(client_, account_id_.c_str(), refresh_remote, nullptr, &folders, &err);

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

        dq.TryEnqueue([this, st, refresh_remote, entries = std::move(entries), err_msg = std::move(err_msg)]() mutable {
            if (st != BM_OK) {
                if (refresh_remote) {
                    ShowToast(L"Mailbox Sync Failed", err_msg, InfoBarSeverity::Warning);
                }
                return;
            }
            if (entries.empty() && !refresh_remote) return;

            folders_ = std::move(entries);
            NavView().MenuItems().Clear();

            NavigationViewItem selectedItem{ nullptr };
            for (size_t i = 0; i < folders_.size(); ++i) {
                const auto& f = folders_[i];
                NavigationViewItem item;
                item.Content(box_value(Utf8ToW(f.display_name.c_str())));
                item.Tag(box_value(static_cast<int32_t>(i)));

                FontIcon icon;
                icon.Glyph(FolderGlyph(f.role));
                item.Icon(icon);

                NavView().MenuItems().Append(item);

                if (!selectedItem || f.folder_id == active_folder_ || (active_folder_ == "INBOX" && f.role == BM_FOLDER_INBOX)) {
                    selectedItem = item;
                }
            }
            if (selectedItem) {
                NavView().SelectedItem(selectedItem);
            }
            SetStatus(L"Connected");
        });
    }).detach();
}

void MainWindow::OnNavSelectionChanged(NavigationView const&, NavigationViewSelectionChangedEventArgs const& args)
{
    auto item = args.SelectedItem().try_as<NavigationViewItem>();
    if (!item || !item.Tag()) return;
    int32_t idx = unbox_value_or<int32_t>(item.Tag(), -1);
    if (idx >= 0 && static_cast<size_t>(idx) < folders_.size()) {
        active_folder_ = folders_[static_cast<size_t>(idx)].folder_id;
        FolderTitleText().Text(Utf8ToW(folders_[static_cast<size_t>(idx)].display_name.c_str()));
        RefreshMessageListUi();
    }
}

void MainWindow::OnSyncClick(IInspectable const&, RoutedEventArgs const&)
{
    if (!client_ || !account_configured_) {
        ShowToast(L"No Account", L"Click 'Connect account' in the sidebar first.", InfoBarSeverity::Informational);
        return;
    }

    SyncProgressBar().Visibility(Visibility::Visible);
    SyncButton().IsEnabled(false);
    SetStatus(L"Syncing...");
    auto dq = DispatcherQueue();
    std::string folder = active_folder_;
    std::thread([this, dq, folder]() {
        bm_error_t* err = nullptr;
        bm_status_t st = bm_sync_folder(client_, account_id_.c_str(), folder.c_str(), 25, nullptr, nullptr, nullptr, &err);
        std::wstring err_msg = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);

        dq.TryEnqueue([this, st, err_msg]() {
            SyncProgressBar().Visibility(Visibility::Collapsed);
            SyncButton().IsEnabled(true);
            if (st != BM_OK) {
                SetStatus(L"Sync failed");
                ShowToast(L"Sync Failed", err_msg, InfoBarSeverity::Error);
            } else {
                SetStatus(L"Up to date");
                RefreshMessageListUi();
            }
        });
    }).detach();
}

void MainWindow::RefreshMessageListUi()
{
    if (!client_ || !account_configured_) return;

    std::string query = WToUtf8(SearchBox().Text());
    bm_message_summary_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    if (bm_query_messages(client_, account_id_.c_str(), active_folder_.c_str(),
            query.empty() ? nullptr : query.c_str(), 0, 50, &list, &err) != BM_OK || !list) {
        bm_error_free(err);
        return;
    }

    suppress_msg_selection_ = true;
    messages_.clear();
    MessageListView().Items().Clear();

    int restore_idx = -1;
    size_t shown = 0;
    for (size_t i = 0; i < list->count; ++i) {
        const auto& m = list->items[i];
        bool unread = (m.flags & BM_FLAG_SEEN) == 0;
        bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;

        if (filter_ == MessageFilter::Unread && !unread) continue;
        if (filter_ == MessageFilter::Starred && !starred) continue;

        std::string uid = m.message_uid ? m.message_uid : "";
        std::string email = m.from.email ? m.from.email : "";
        std::string sender = (m.from.display_name && m.from.display_name[0] != '\0') ? m.from.display_name : email;
        std::string subject = (m.subject && m.subject[0] != '\0') ? m.subject : "(no subject)";
        std::string msg_id = m.message_id ? m.message_id : "";
        uint32_t flags = m.flags;

        if (has_active_msg_ && active_msg_.uid == uid) {
            restore_idx = static_cast<int>(messages_.size());
            active_msg_.flags = flags;
        }
        messages_.push_back({uid, email, sender, subject, msg_id, flags});
        ++shown;

        Grid card;
        card.Padding(ThicknessHelper::FromLengths(6, 10, 8, 10));
        card.ColumnSpacing(10);

        MenuFlyout flyout;
        MenuFlyoutItem readItem;
        readItem.Text(unread ? L"Mark as Read" : L"Mark as Unread");
        readItem.Click([this, uid, flags](auto const&, auto const&) { ToggleFlagByUid(uid, flags, BM_FLAG_SEEN); });

        MenuFlyoutItem starItem;
        starItem.Text(starred ? L"Remove Star" : L"Star Message");
        starItem.Click([this, uid, flags](auto const&, auto const&) { ToggleFlagByUid(uid, flags, BM_FLAG_FLAGGED); });

        MenuFlyoutItem replyItem;
        replyItem.Text(L"Reply");
        replyItem.Click([this, uid](auto const&, auto const&) {
            for (const auto& entry : messages_) {
                if (entry.uid == uid) {
                    active_msg_ = entry;
                    has_active_msg_ = true;
                    LoadAndRenderMessage(uid);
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
    if (idx >= 0 && static_cast<size_t>(idx) < messages_.size()) {
        if (compose_mode_) HideFullCompose();
        HideInlineReply();
        active_msg_ = messages_[static_cast<size_t>(idx)];
        has_active_msg_ = true;
        UpdateActionToolbarState();
        LoadAndRenderMessage(active_msg_.uid);
    }
}

void MainWindow::OnSearchTextChanged(AutoSuggestBox const&, AutoSuggestBoxTextChangedEventArgs const&)
{
    RefreshMessageListUi();
}

void MainWindow::LoadAndRenderMessage(const std::string& uid)
{
    if (!client_) return;

    bm_message_detail_t* detail = nullptr;
    bm_error_t* err = nullptr;
    if (bm_fetch_message(client_, account_id_.c_str(), active_folder_.c_str(), uid.c_str(), nullptr, &detail, &err) != BM_OK || !detail) {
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
    bm_message_detail_free(detail);

    RenderCurrentHtml();
    PlayEntranceAnimation(ReadingContentPanel(), ReadingTransform());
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
    if (!current_html_.empty() || current_is_plain_) {
        RenderCurrentHtml();
    }
}

void MainWindow::OnHtmlCanvasPointerReleased(IInspectable const&, Input::PointerRoutedEventArgs const& args)
{
    auto pt = args.GetCurrentPoint(HtmlCanvasImage()).Position();
    std::string url = html_renderer_.HitTestLink(static_cast<float>(pt.X), static_cast<float>(pt.Y));
    if (!url.empty()) {
        std::wstring wurl = Utf8ToW(url.c_str());
        ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        SetStatus(L"Opened link");
    }
}

void MainWindow::ToggleFlagByUid(const std::string& uid, uint32_t current_flags, uint32_t flag)
{
    if (!client_ || uid.empty()) return;
    bool has_flag = (current_flags & flag) != 0;
    uint32_t add_f = has_flag ? 0 : flag;
    uint32_t rem_f = has_flag ? flag : 0;

    SetStatus(L"Updating...");
    auto dq = DispatcherQueue();
    std::string folder = active_folder_;
    std::thread([this, dq, folder, uid, add_f, rem_f]() {
        const char* uid_ptr = uid.c_str();
        bm_error_t* err = nullptr;
        bm_status_t st = bm_set_message_flags(client_, account_id_.c_str(), folder.c_str(), &uid_ptr, 1, add_f, rem_f, nullptr, &err);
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
    ToggleFlagByUid(active_msg_.uid, active_msg_.flags, BM_FLAG_SEEN);
}

void MainWindow::OnToggleStarClick(IInspectable const&, RoutedEventArgs const&)
{
    if (!has_active_msg_) return;
    ToggleFlagByUid(active_msg_.uid, active_msg_.flags, BM_FLAG_FLAGGED);
}

// --- In-Place Compose & Inline Reply (Windows 10 Mail / Apple Mail UX!) ---

void MainWindow::ShowFullCompose(const std::wstring& to, const std::wstring& subject)
{
    if (!client_ || !account_configured_) {
        ShowToast(L"No Account", L"Connect an account first.", InfoBarSeverity::Informational);
        return;
    }
    HideInlineReply();
    compose_mode_ = true;
    ComposeToBox().Text(to);
    ComposeCcBox().Text(L"");
    ComposeSubjectBox().Text(subject);
    ComposeBodyBox().Text(L"");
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

void MainWindow::ShowInlineReply()
{
    if (!client_ || !account_configured_ || !has_active_msg_) return;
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
    const std::string& to,
    const std::string& cc,
    const std::string& subject,
    const std::string& body,
    const std::string& in_reply_to,
    bool is_inline_reply
) {
    if (!client_ || !account_configured_) return;
    if (to.empty()) {
        ShowToast(L"Missing Recipient", L"Please enter a recipient email address.", InfoBarSeverity::Warning);
        return;
    }

    SetStatus(L"Sending...");
    FullComposeSendBtn().IsEnabled(false);
    InlineReplySendBtn().IsEnabled(false);

    auto dq = DispatcherQueue();
    std::thread([this, dq, to, cc, subject, body, in_reply_to, is_inline_reply]() {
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
        draft.body_plain = body.c_str();
        if (!in_reply_to.empty()) {
            draft.in_reply_to = in_reply_to.c_str();
            draft.references = in_reply_to.c_str();
        }

        bm_error_t* err = nullptr;
        bm_status_t st = bm_send_message(client_, account_id_.c_str(), &draft, nullptr, &err);
        std::wstring err_msg = (st != BM_OK && err) ? Utf8ToW(err->message) : L"";
        bm_error_free(err);

        dq.TryEnqueue([this, st, err_msg, is_inline_reply]() {
            FullComposeSendBtn().IsEnabled(true);
            InlineReplySendBtn().IsEnabled(true);
            if (st == BM_OK) {
                SetStatus(L"Sent");
                if (is_inline_reply) HideInlineReply();
                else HideFullCompose();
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
    SendMailAsync(
        WToUtf8(ComposeToBox().Text()),
        WToUtf8(ComposeCcBox().Text()),
        WToUtf8(ComposeSubjectBox().Text()),
        WToUtf8(ComposeBodyBox().Text()),
        "",
        false
    );
}

void MainWindow::OnFullComposeDiscardClick(IInspectable const&, RoutedEventArgs const&)
{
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
        active_msg_.from_email,
        "",
        subj,
        WToUtf8(InlineReplyBodyBox().Text()),
        active_msg_.message_id,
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
