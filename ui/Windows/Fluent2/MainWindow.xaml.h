#pragma once

#include "MainWindow.g.h"
#include "HtmlRendererD2D.h"
#include "CredentialStore.h"
#include "../../Common/EditorLspController.h"
#include "../../Common/IdleWatchManager.h"
#include "../../Common/OAuthVaultHelper.h"
#include "../../Common/AttachmentHelper.h"
#include "../../Common/LocalDraftHelper.h"
#include "../Common/WindowsTrayNotifier.h"

#include <string>
#include <unordered_map>
#include <vector>

namespace winrt::BurnMailFluent2::implementation
{
    struct MainWindow : MainWindowT<MainWindow>
    {
        MainWindow();
        ~MainWindow();

        void OnNavPaneOpening(winrt::Microsoft::UI::Xaml::Controls::NavigationView const&, winrt::Windows::Foundation::IInspectable const&);
        void OnNavPaneClosing(winrt::Microsoft::UI::Xaml::Controls::NavigationView const&, winrt::Microsoft::UI::Xaml::Controls::NavigationViewPaneClosingEventArgs const&);
        void OnNavSelectionChanged(winrt::Microsoft::UI::Xaml::Controls::NavigationView const&, winrt::Microsoft::UI::Xaml::Controls::NavigationViewSelectionChangedEventArgs const&);
        void OnFilterSelectionChanged(winrt::Microsoft::UI::Xaml::Controls::SelectorBar const&, winrt::Microsoft::UI::Xaml::Controls::SelectorBarSelectionChangedEventArgs const&);

        void OnAccountSetupClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnSyncClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnComposeClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnReplyClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnToggleReadClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnToggleStarClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnTogglePaperThemeClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void OnFullComposeSendClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnFullComposeDiscardClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnComposeMarkdownToggled(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnComposeModeSelectionChanged(winrt::Microsoft::UI::Xaml::Controls::SelectorBar const&, winrt::Microsoft::UI::Xaml::Controls::SelectorBarSelectionChangedEventArgs const&);
        void OnInlineReplySendClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnInlineReplyDiscardClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void OnMessageSelectionChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
        void OnSearchTextChanged(winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const&, winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxTextChangedEventArgs const&);
        void OnHtmlCanvasPointerReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnReadingPaneSizeChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::SizeChangedEventArgs const&);

        void OnNavSplitterPointerEntered(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnNavSplitterPointerExited(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnNavSplitterPointerPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnNavSplitterPointerMoved(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnNavSplitterPointerReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnNavSplitterPointerCaptureLost(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnNavSplitterDoubleTapped(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);

        void OnListSplitterPointerEntered(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListSplitterPointerExited(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListSplitterPointerPressed(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListSplitterPointerMoved(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListSplitterPointerReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListSplitterPointerCaptureLost(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnListSplitterDoubleTapped(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::DoubleTappedRoutedEventArgs const&);

        void OnAccelNewMail(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);
        void OnAccelSync(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);
        void OnAccelSearch(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);
        void OnAccelReply(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);
        void OnAccelToggleRead(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);
        void OnAccelSend(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);
        void OnAccelEscape(winrt::Microsoft::UI::Xaml::Input::KeyboardAccelerator const&, winrt::Microsoft::UI::Xaml::Input::KeyboardAcceleratorInvokedEventArgs const&);

    private:
        enum class MessageFilter { All, Unread, Starred };

        struct FolderEntry {
            std::string folder_id;
            std::string display_name;
            bm_folder_role_t role = BM_FOLDER_CUSTOM;
        };

        struct NavTarget {
            bool is_unified_inbox = false;
            std::string account_id;
            std::string folder_id;
            std::string title;
        };

        struct MsgEntry {
            std::string account_id;
            std::string folder_id;
            std::string uid;
            std::string from_email;
            std::string from_name;
            std::string subject;
            std::string message_id;
            uint32_t flags = 0;
        };

        bool EnsureClientOpen(bool direct_proxy);
        bool RegisterAccountInCore(const BurnMail::Fluent2::SavedAccount& acc);
        static void BURNMAIL_CALL OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data);
        void StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email);
        void ConfigureAutoRefreshTimer(int minutes, bool persist);
        void TriggerBackgroundAutoRefresh();
        void SyncIdleWatchers();
        void RebuildNavigationTree();
        void RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote);
        void UpdateAccountsFooterAndCompose();
        void RefreshMessageListUi();
        void LoadAndRenderMessage(const MsgEntry& msg);
        void RenderCurrentHtml();
        void RebuildReadAttachmentsUi();
        void DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att);
        void PickComposeAttachments();
        void RebuildComposeAttachmentsUi();
        void PlayEntranceAnimation(winrt::Microsoft::UI::Xaml::UIElement const& target, winrt::Microsoft::UI::Xaml::Media::CompositeTransform const& transform);
        void UpdateActionToolbarState();
        void UpdateTitleBarPassthroughRegions();
        void ToggleFlagForMsg(const std::string& account_id, const std::string& folder_id, const std::string& uid, uint32_t current_flags, uint32_t flag);
        void ShowFullCompose(const std::wstring& to, const std::wstring& subject);
        void SaveCurrentDraft();
        void OpenLocalDraftInCompose(const std::string& draft_id);
        void HideFullCompose();
        void RenderComposePreview();
        void ScheduleComposeLspSync();
        void TriggerComposeCompletion();
        void ShowInlineReply();
        void HideInlineReply();
        void SendMailAsync(
            const std::string& from_account_id,
            const std::string& to,
            const std::string& cc,
            const std::string& subject,
            const std::string& body,
            const std::string& in_reply_to,
            bool is_inline_reply,
            bool compile_markdown
        );
        std::string EmailForAccountId(const std::string& account_id) const;
        void OpenAddAccountDialog();
        void SetStatus(const std::wstring& msg);
        void ShowToast(const std::wstring& title, const std::wstring& msg, winrt::Microsoft::UI::Xaml::Controls::InfoBarSeverity severity);
        void ApplyNavPaneWidth(double width, bool persist);
        void ApplyListPaneWidth(double width, bool persist);
        void LoadPaneWidths();
        void SavePaneWidths() const;

        bm_client_t* client_ = nullptr;
        bool current_direct_proxy_ = false;
        bool dark_paper_ = false;
        bool suppress_nav_selection_ = false;
        bool suppress_msg_selection_ = false;
        bool compose_mode_ = false;
        bool inline_reply_open_ = false;
        bool dragging_nav_splitter_ = false;
        bool dragging_list_splitter_ = false;
        bool hovering_nav_splitter_ = false;
        bool hovering_list_splitter_ = false;
        double drag_start_x_ = 0.0;
        double drag_start_width_ = 0.0;
        double nav_pane_width_ = 268.0;
        double list_pane_width_ = 356.0;
        MessageFilter filter_ = MessageFilter::All;

        std::vector<BurnMail::Fluent2::SavedAccount> accounts_;
        std::unordered_map<std::string, std::vector<FolderEntry>> folders_by_account_;
        std::vector<NavTarget> nav_targets_;
        NavTarget active_nav_{ true, "", "INBOX", "All Inboxes" };

        std::vector<MsgEntry> messages_;
        MsgEntry active_msg_;
        bool has_active_msg_ = false;
        std::string current_html_;
        bool current_is_plain_ = false;
        std::string current_plain_text_;
        std::vector<BurnMail::UiCommon::AttachmentItem>  active_attachments_;
        std::vector<BurnMail::UiCommon::DraftAttachment> compose_attachments_;
        std::vector<BurnMail::UiCommon::LocalDraft>      local_drafts_;
        std::string                                      active_draft_id_;
        BurnMail::Fluent2::HtmlRendererD2D html_renderer_;
        BurnMail::Fluent2::HtmlRendererD2D compose_preview_renderer_;
        bool html_selecting_ = false;
        bool html_dragged_ = false;
        float html_sel_down_x_ = 0.0f;
        float html_sel_down_y_ = 0.0f;
        std::string html_selected_text_;
        void ApplyHtmlSelection(const BurnMail::Fluent2::HtmlRendererD2D::TextSelection& sel);
        void ClearHtmlSelection();
        BurnMail::UiCommon::EditorLspController lsp_;
        std::atomic<uint64_t>                   lsp_seq_{ 0 };
        std::shared_ptr<std::atomic<bool>>      alive_ = std::make_shared<std::atomic<bool>>(true);
        std::atomic<uint64_t>                   msg_load_seq_{ 0 };
        winrt::Microsoft::UI::Xaml::DispatcherTimer auto_refresh_timer_{ nullptr };
        int  auto_refresh_minutes_ = BurnMail::UiCommon::kDefaultAutoRefreshMinutes;
        BurnMail::UiCommon::IdleWatchManager idle_watch_;
        BurnMail::WinCommon::WindowsTrayNotifier tray_;
        bool really_quit_ = false;
        bool syncing_ = false;
        bool oauth_in_progress_ = false;
    };
}

namespace winrt::BurnMailFluent2::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
