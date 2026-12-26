#pragma once

#include "pch.h"
#include "CredentialStore.h"
#include "HtmlRendererD2D.h"
#include "../../Common/EditorLspController.h"
#include "../../Common/IdleWatchManager.h"
#include "../../Common/LocalDraftHelper.h"
#include "../../Common/OAuthVaultHelper.h"
#include "../../Common/AttachmentHelper.h"
#include "../Common/UiSwitcher.h"
#include "../Common/WindowsTrayNotifier.h"

namespace BurnMail::Fluent1 {

struct Fluent1Accent {
    const wchar_t* name;
    uint32_t       rgb;
    uint32_t       hover_rgb;
};

inline constexpr Fluent1Accent kAccents[] = {
    { L"Windows Blue", 0x0078D7, 0x106EBE },
    { L"Mail Azure",   0x0063B1, 0x004E8C },
    { L"Fluent Teal",  0x008272, 0x006B5E },
    { L"Iris Violet",  0x744DA9, 0x5E3C8C },
    { L"Crimson Red",  0xE74856, 0xC93644 },
    { L"Warm Amber",   0xCA5010, 0xA8410B }
};
inline constexpr int kAccentCount = static_cast<int>(sizeof(kAccents) / sizeof(kAccents[0]));

class Fluent1App {
public:
    Fluent1App();
    ~Fluent1App();

    bool Initialize(HINSTANCE hinst, int show_cmd);
    int  Run();

private:
    enum class FilterKind { All, Unread, Starred };

    struct FolderEntry {
        std::string      folder_id;
        std::string      display_name;
        bm_folder_role_t role = BM_FOLDER_CUSTOM;
    };

    struct NavItem {
        bool             is_unified = false;
        bool             is_account = false;
        std::string      account_id;
        std::string      folder_id;
        std::string      title;
        std::wstring     label;
        bm_folder_role_t role = BM_FOLDER_CUSTOM;
    };

    struct MsgEntry {
        std::string account_id;
        std::string folder_id;
        std::string uid;
        std::string from_email;
        std::string from_name;
        std::string subject;
        std::string snippet;
        std::string message_id;
        int64_t     date_ms = 0;
        uint32_t    flags   = 0;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool BuildXamlTree();
    void WireEvents();
    void ApplyThemeAndAccent();
    void UpdateMaximizeGlyph();
    void UpdateDpiScale();
    void ResizeXamlIsland();

    void PostUiTask(std::function<void()> fn);
    void DrainUiTasks();
    void ShowToast(const std::wstring& title, const std::wstring& body);
    void AnimateEntrance(const winrt::Windows::UI::Xaml::UIElement& el);

    void SetNavCollapsed(bool collapsed);
    void OnNavAnimTick();
    void ApplyNavLabelOpacity(double alpha, bool show_labels);
    void UpdateNavSelection(bool animate);
    void UpdateNavPillPosition(bool animate);
    void SetSettingsOpen(bool open);
    void RefreshSettingsAccountsList();

    bool EnsureClientOpen(bool direct_proxy);
    bool RegisterAccountInCore(const SavedAccount& acc);
    static void BURNMAIL_CALL OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data);
    void ConfigureAutoRefreshTimer(int minutes, bool persist);
    void SyncIdleWatchers();
    void StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email);
    void RebuildNavList();
    void RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote);
    void RefreshMessageList();
    void SyncCurrentViewAsync();
    void LoadAndShowMessage(const MsgEntry& msg);
    void RenderActiveBody();
    void RebuildReadAttachmentsUi();
    void DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att);
    void PickComposeAttachments();
    void RebuildComposeAttachmentsUi();
    void UpdateActionBarState();
    void ToggleMessageFlag(const MsgEntry& msg, uint32_t flag);

    void OpenCompose(bool open);
    void SaveCurrentDraft();
    void OpenLocalDraftInCompose(const std::string& draft_id);
    void OpenInlineReply(bool open);
    void UpdateComposePreview();
    void ScheduleComposeLspSync();
    void TriggerComposeCompletion();
    void SendMailAsync(
        const std::string& from_account_id,
        const std::string& to,
        const std::string& subject,
        const std::string& body,
        const std::string& in_reply_to,
        bool is_inline,
        bool compile_markdown
    );

    void OnKeyAccelerator(WPARAM vk);
    void SaveSettingsToRegistry() const;
    void LoadSettingsFromRegistry();
    std::string EmailForAccountId(const std::string& id) const;

    // Win32 + XAML Island host
    HINSTANCE hinst_     = nullptr;
    HWND      hwnd_      = nullptr;
    HWND      xaml_hwnd_ = nullptr;
    float     dpi_scale_ = 1.0f;

    winrt::Windows::UI::Xaml::Hosting::WindowsXamlManager     xaml_manager_{ nullptr };
    winrt::Windows::UI::Xaml::Hosting::DesktopWindowXamlSource xaml_source_{ nullptr };
    winrt::com_ptr<IDesktopWindowXamlSourceNative2>           xaml_native2_;

    // XAML UI references
    winrt::Windows::UI::Xaml::Controls::Grid        root_grid_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ColumnDefinition col_nav_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ColumnDefinition col_list_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Grid        nav_pane_bg_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Grid        list_pane_bg_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Grid        reading_pane_bg_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Grid        title_drag_zone_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      top_resize_strip_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   title_brand_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_min_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_max_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_close_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   max_glyph_tb_{ nullptr };

    // Navigation controls
    struct NavRowWidget {
        NavItem                                        item;
        winrt::Windows::UI::Xaml::Controls::Button     btn{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock  icon{ nullptr };
        winrt::Windows::UI::Xaml::Controls::TextBlock  label{ nullptr };
    };
    winrt::Windows::UI::Xaml::Controls::Button      btn_hamburger_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   glyph_hamburger_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_new_mail_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   lbl_new_mail_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::StackPanel  nav_items_panel_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      nav_active_pill_{ nullptr };
    winrt::Windows::UI::Xaml::Media::CompositeTransform nav_pill_transform_{ nullptr };
    std::vector<NavRowWidget>                       nav_row_widgets_;
    std::vector<winrt::Windows::UI::Xaml::Controls::TextBlock> nav_account_headers_;
    double                                          nav_pill_y_ = -1.0;

    // VSync sidebar expand/collapse animation
    winrt::event_token                              nav_render_token_{};
    bool                                            nav_animating_   = false;
    double                                          nav_anim_from_w_ = 248.0;
    double                                          nav_anim_to_w_   = 248.0;
    double                                          nav_anim_cur_w_  = 248.0;
    std::chrono::steady_clock::time_point           nav_anim_start_{};

    // Bulletproof XAML Island titlebar drag & top-edge resize state
    bool                                            dragging_window_ = false;
    bool                                            resizing_top_    = false;
    bool                                            drag_moved_      = false;
    POINT                                           drag_start_cursor_{};
    RECT                                            drag_start_rect_{};

    winrt::Windows::UI::Xaml::Controls::Button      btn_theme_quick_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   glyph_theme_quick_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   lbl_theme_quick_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_settings_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   lbl_settings_{ nullptr };

    // Splitters
    winrt::Windows::UI::Xaml::Controls::Border      nav_splitter_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      list_splitter_{ nullptr };
    bool   dragging_nav_split_  = false;
    bool   dragging_list_split_ = false;
    double split_start_x_       = 0.0;
    double split_start_w_       = 0.0;

    // Message list controls
    winrt::Windows::UI::Xaml::Controls::TextBlock   folder_title_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   status_sub_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_list_sync_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_filter_all_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_filter_unread_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_filter_flagged_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      ind_filter_all_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      ind_filter_unread_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      ind_filter_flagged_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_search_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ProgressBar sync_progress_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ListView    msg_list_view_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   empty_list_tb_{ nullptr };

    // Reading pane & action bar
    winrt::Windows::UI::Xaml::Controls::Grid        action_bar_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_act_reply_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_act_read_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   glyph_act_read_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   lbl_act_read_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_act_flag_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   glyph_act_flag_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   lbl_act_flag_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_act_sync_{ nullptr };

    winrt::Windows::UI::Xaml::Controls::Grid        empty_reading_panel_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Grid        reading_content_grid_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   read_subject_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      read_avatar_bg_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   read_avatar_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   read_sender_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   read_email_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   read_date_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ScrollViewer read_att_bar_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::StackPanel  read_att_panel_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      inline_reply_card_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   inline_reply_lbl_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_inline_reply_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_inline_send_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_inline_discard_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ScrollViewer body_scroller_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Image       body_image_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Canvas      body_selection_canvas_{ nullptr };

    // Compose view
    winrt::Windows::UI::Xaml::Controls::Grid        compose_grid_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_send_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_save_draft_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_discard_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_attach_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_md_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_write_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_comp_preview_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ComboBox    cb_comp_from_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_comp_to_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_comp_subj_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ScrollViewer comp_att_bar_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::StackPanel  comp_att_panel_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_comp_body_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ScrollViewer preview_scroller_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Image       preview_image_{ nullptr };

    // Slide-in Settings & Accounts Pane
    winrt::Windows::UI::Xaml::Controls::Grid        settings_overlay_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      settings_backdrop_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Grid        settings_drawer_{ nullptr };
    winrt::Windows::UI::Xaml::Media::TranslateTransform settings_transform_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_settings_close_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ToggleSwitch ts_dark_mode_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ToggleSwitch ts_acrylic_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::StackPanel  accent_swatches_panel_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ComboBox    cb_ui_era_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_ui_switch_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ComboBox    cb_auto_refresh_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_acc_ms_oauth_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_export_qr_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_acc_add_toggle_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::StackPanel  acc_list_panel_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::StackPanel  acc_add_form_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_acc_email_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::PasswordBox pb_acc_pass_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_acc_imap_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBox     tb_acc_smtp_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::ToggleSwitch ts_acc_direct_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Button      btn_acc_save_{ nullptr };

    // Toast banner
    winrt::Windows::UI::Xaml::Controls::Border      toast_card_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::Border      toast_accent_bar_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   toast_title_tb_{ nullptr };
    winrt::Windows::UI::Xaml::Controls::TextBlock   toast_body_tb_{ nullptr };
    winrt::Windows::UI::Xaml::DispatcherTimer       toast_timer_{ nullptr };
    winrt::Windows::UI::Xaml::DispatcherTimer       auto_refresh_timer_{ nullptr };
    int                                             auto_refresh_minutes_ = BurnMail::UiCommon::kDefaultAutoRefreshMinutes;
    BurnMail::UiCommon::IdleWatchManager            idle_watch_;
    BurnMail::WinCommon::WindowsTrayNotifier        tray_;
    bool                                            really_quit_ = false;
    bool                                            oauth_in_progress_ = false;

    // Style & layout state
    bool   dark_mode_        = false;
    bool   acrylic_enabled_  = true;
    int    accent_idx_       = 0;
    bool   nav_collapsed_    = false;
    double nav_width_        = 248.0;
    double list_width_       = 342.0;
    bool   updating_ui_      = false;

    // App & mail state
    bool   settings_open_    = false;
    bool   acc_add_mode_     = false;
    bool   compose_open_     = false;
    bool   compose_markdown_ = true;
    bool   compose_preview_  = false;
    bool   inline_reply_open_= false;
    bool   syncing_          = false;
    bool   sending_          = false;

    bm_client_t* client_ = nullptr;
    bool         current_direct_proxy_ = false;
    FilterKind   filter_ = FilterKind::All;

    std::vector<SavedAccount>                                 accounts_;
    std::unordered_map<std::string, std::vector<FolderEntry>> folders_by_account_;
    std::vector<NavItem>                                      nav_items_;
    NavItem                                                   active_nav_{ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", BM_FOLDER_ALL };

    std::vector<MsgEntry> messages_;
    MsgEntry              active_msg_;
    bool                  has_active_msg_ = false;
    std::string           active_html_;
    bool                  active_is_plain_ = false;
    std::string           active_plain_;
    std::vector<BurnMail::UiCommon::AttachmentItem>  active_attachments_;
    std::vector<BurnMail::UiCommon::DraftAttachment> compose_attachments_;
    std::vector<BurnMail::UiCommon::LocalDraft>      local_drafts_;
    std::string                                      active_draft_id_;
    HtmlRendererD2D       html_renderer_;
    HtmlRendererD2D       preview_renderer_;
    bool                  html_selecting_ = false;
    bool                  html_dragged_   = false;
    float                 html_sel_down_x_ = 0.0f;
    float                 html_sel_down_y_ = 0.0f;
    std::string           html_selected_text_;
    void ApplyHtmlSelection(const HtmlRendererD2D::TextSelection& sel);
    void ClearHtmlSelection();

    std::mutex                         ui_mutex_;
    std::vector<std::function<void()>> ui_tasks_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::atomic<uint64_t>              msg_load_seq_{ 0 };
    BurnMail::UiCommon::EditorLspController lsp_;
    std::atomic<uint64_t>                   lsp_seq_{ 0 };
};

} // namespace BurnMail::Fluent1
