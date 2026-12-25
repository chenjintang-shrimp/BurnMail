#pragma once

#include "MainWindow.g.h"
#include "HtmlRendererD2D.h"
#include "CredentialStore.h"

#include <string>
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

        // In-place Compose & Inline Reply handlers (no modal blocking!)
        void OnFullComposeSendClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnFullComposeDiscardClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnInlineReplySendClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);
        void OnInlineReplyDiscardClick(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::RoutedEventArgs const&);

        void OnMessageSelectionChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Controls::SelectionChangedEventArgs const&);
        void OnSearchTextChanged(winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBox const&, winrt::Microsoft::UI::Xaml::Controls::AutoSuggestBoxTextChangedEventArgs const&);
        void OnHtmlCanvasPointerReleased(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::Input::PointerRoutedEventArgs const&);
        void OnReadingPaneSizeChanged(winrt::Windows::Foundation::IInspectable const&, winrt::Microsoft::UI::Xaml::SizeChangedEventArgs const&);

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

        struct MsgEntry {
            std::string uid;
            std::string from_email;
            std::string from_name;
            std::string subject;
            std::string message_id;
            uint32_t flags = 0;
        };

        bool ConnectAccount(const BurnMail::Fluent2::SavedAccount& acc, bool persist);
        void RefreshFolderListUi(bool refresh_remote);
        void RefreshMessageListUi();
        void LoadAndRenderMessage(const std::string& uid);
        void RenderCurrentHtml();
        void PlayEntranceAnimation(winrt::Microsoft::UI::Xaml::UIElement const& target, winrt::Microsoft::UI::Xaml::Media::CompositeTransform const& transform);
        void UpdateActionToolbarState();
        void ToggleFlagByUid(const std::string& uid, uint32_t current_flags, uint32_t flag);
        void ShowFullCompose(const std::wstring& to, const std::wstring& subject);
        void HideFullCompose();
        void ShowInlineReply();
        void HideInlineReply();
        void SendMailAsync(const std::string& to, const std::string& cc, const std::string& subject, const std::string& body, const std::string& in_reply_to, bool is_inline_reply);
        void SetStatus(const std::wstring& msg);
        void ShowToast(const std::wstring& title, const std::wstring& msg, winrt::Microsoft::UI::Xaml::Controls::InfoBarSeverity severity);

        bm_client_t* client_ = nullptr;
        std::string account_id_ = "fluent2-main";
        std::string active_folder_ = "INBOX";
        bool account_configured_ = false;
        bool dark_paper_ = false;
        bool suppress_msg_selection_ = false;
        bool compose_mode_ = false;
        bool inline_reply_open_ = false;
        MessageFilter filter_ = MessageFilter::All;
        BurnMail::Fluent2::SavedAccount saved_account_;

        std::vector<FolderEntry> folders_;
        std::vector<MsgEntry> messages_;
        MsgEntry active_msg_;
        bool has_active_msg_ = false;
        std::string current_html_;
        bool current_is_plain_ = false;
        std::string current_plain_text_;
        BurnMail::Fluent2::HtmlRendererD2D html_renderer_;
    };
}

namespace winrt::BurnMailFluent2::factory_implementation
{
    struct MainWindow : MainWindowT<MainWindow, implementation::MainWindow>
    {
    };
}
