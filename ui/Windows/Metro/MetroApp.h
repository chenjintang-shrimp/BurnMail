#pragma once

#include "CredentialStore.h"
#include "../../Common/AttachmentHelper.h"
#include "../../Common/OAuthVaultHelper.h"
#include "../Common/UiSwitcher.h"
#include "../Common/WindowsTrayNotifier.h"
#include "../../Common/EditorLspController.h"
#include "../../Common/IdleWatchManager.h"
#include "../../Common/LocalDraftHelper.h"
#include "MetroAnim.h"
#include "MetroHtmlCanvas.h"
#include "MetroIcons.h"
#include "MetroTheme.h"

#include <burnmail/burnmail.h>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::Metro {

class MetroApp {
public:
    MetroApp();
    ~MetroApp();

    bool Initialize(HINSTANCE hinst, int show_cmd);
    int  Run();

private:
    enum class FilterKind { All, Unread, Starred };
    enum class PhoneView  { List, Reading, Compose };

    struct FolderEntry {
        std::string      folder_id;
        std::string      display_name;
        bm_folder_role_t role = BM_FOLDER_CUSTOM;
    };

    struct NavItem {
        bool        is_unified   = false;
        bool        is_account   = false;
        std::string account_id;
        std::string folder_id;
        std::string title;
        std::wstring label;
        int         indent       = 0;
        D2D1_RECT_F rect{};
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

    struct RectButton {
        int           id = 0;
        D2D1_RECT_F   rect{};
        MetroIconKind icon = MetroIconKind::None;
        std::wstring  label;
        bool          enabled = true;
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    // Direct2D / DirectWrite resources
    bool CreateDeviceIndependentResources();
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    void UpdateDpiScale();
    void CreateNativeControls();
    void LayoutNativeControls();
    void UpdateEditBrush();

    // Animation & Rendering
    void PostUiTask(std::function<void()> fn);
    void DrainUiTasks();
    void EnsureAnimTimer();
    bool IsAnimating() const;
    void TickAnimations(float dt);
    void Render();

    void DrawTopChrome(const MetroPalette& pal, float W);
    void DrawNavRail(const MetroPalette& pal, float H);
    void DrawMessageList(const MetroPalette& pal, float list_x, float list_w, float H);
    void DrawReadingOrComposePane(const MetroPalette& pal, float rx, float rw, float H);
    void DrawBottomAppBar(const MetroPalette& pal, float W, float H);
    void DrawSettingsFlyout(const MetroPalette& pal, float W, float H);
    void DrawToast(const MetroPalette& pal, float W);
    void DrawMetroSyncDots(const MetroPalette& pal, float x, float y, float width);

    // Responsive Windows Phone 8.1 / Windows 10 Mobile mode (< 600 dip)
    bool IsPhoneMode() const { return client_w_ < 600.0f; }
    void DrawPhoneTopChrome(const MetroPalette& pal, float W);
    void DrawPhoneListScreen(const MetroPalette& pal, float W, float H);
    void DrawPhoneReadingScreen(const MetroPalette& pal, float W, float H);
    void DrawPhoneComposeScreen(const MetroPalette& pal, float W, float H);
    void DrawPhoneBottomAppBar(const MetroPalette& pal, float W, float H);
    void DrawPhoneNavDrawer(const MetroPalette& pal, float W, float H);
    void SetPhoneView(PhoneView view, bool forward);
    void SetPhoneDrawerOpen(bool open);
    void SetPhoneAppBarExpanded(bool expanded);
    void TogglePhoneWindowSize();
    bool HandlePhoneMouseMove(float x, float y);
    bool HandlePhoneLButtonDown(float x, float y);
    bool HandlePhoneLButtonUp(float x, float y);

    // Input & Hit-testing
    void OnMouseMove(float x, float y);
    void OnLButtonDown(float x, float y);
    void OnLButtonUp(float x, float y);
    void OnLButtonDblClk(float x, float y);
    void OnRButtonUp(float x, float y);
    void OnMouseWheel(float x, float y, int delta);
    void OnKeyDown(WPARAM vk);

    // Mail core actions
    bool EnsureClientOpen(bool direct_proxy);
    bool RegisterAccountInCore(const SavedAccount& acc);
    static void BURNMAIL_CALL OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data);
    void ConfigureAutoRefreshTimer(int minutes, bool persist);
    void SyncIdleWatchers();
    void StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email);
    void RebuildNavItems();
    void RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote);
    void RefreshMessageList();
    void SyncCurrentViewAsync();
    void LoadAndShowMessage(const MsgEntry& msg);
    void RenderActiveBody(float viewport_w);
    void ToggleMessageFlag(const MsgEntry& msg, uint32_t flag);
    void OpenCompose(bool open);
    void SaveCurrentDraft();
    void OpenLocalDraftInCompose(const std::string& draft_id);
    void OpenInlineReply(bool open);
    void DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att);
    void PickComposeAttachments();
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

    void ToggleAppBar();
    void SetAppBarOpen(bool open);
    void SetFlyoutOpen(bool open);
    void ShowToast(const std::wstring& title, const std::wstring& body);
    void SaveSettingsToRegistry() const;
    void LoadSettingsFromRegistry();
    std::string EmailForAccountId(const std::string& id) const;

    // Win32 handles
    HINSTANCE hinst_     = nullptr;
    HWND      hwnd_      = nullptr;
    float     dpi_scale_ = 1.0f;
    float     client_w_  = 1280.0f;
    float     client_h_  = 800.0f;

    // Native Win32 EDIT controls (full Chinese IME + selection + clipboard!)
    HFONT  edit_font_       = nullptr;
    HFONT  edit_subj_font_  = nullptr;
    HBRUSH edit_bg_brush_   = nullptr;
    HWND   edit_search_     = nullptr;
    HWND   edit_compose_to_ = nullptr;
    HWND   edit_compose_subj_ = nullptr;
    HWND   edit_compose_body_ = nullptr;
    HWND   edit_inline_reply_ = nullptr;
    HWND   edit_acc_email_  = nullptr;
    HWND   edit_acc_pass_   = nullptr;
    HWND   edit_acc_imap_   = nullptr;
    HWND   edit_acc_smtp_   = nullptr;

    // Direct2D / DirectWrite
    ID2D1Factory*          d2d_factory_   = nullptr;
    ID2D1HwndRenderTarget* rt_            = nullptr;
    ID2D1SolidColorBrush*  brush_         = nullptr;
    IDWriteFactory*        dwrite_        = nullptr;
    IDWriteTextFormat*     tf_brand_      = nullptr;
    IDWriteTextFormat*     tf_page_title_ = nullptr;
    IDWriteTextFormat*     tf_section_    = nullptr;
    IDWriteTextFormat*     tf_nav_        = nullptr;
    IDWriteTextFormat*     tf_nav_small_  = nullptr;
    IDWriteTextFormat*     tf_sender_     = nullptr;
    IDWriteTextFormat*     tf_sender_b_   = nullptr;
    IDWriteTextFormat*     tf_subject_    = nullptr;
    IDWriteTextFormat*     tf_snippet_    = nullptr;
    IDWriteTextFormat*     tf_caption_    = nullptr;
    IDWriteTextFormat*     tf_reading_h_  = nullptr;
    IDWriteTextFormat*     tf_avatar_     = nullptr;
    IDWriteTextFormat*     tf_btn_center_ = nullptr;
    IDWriteTextFormat*     tf_icon_       = nullptr;
    IDWriteTextFormat*     tf_appbar_lbl_ = nullptr;
    IDWriteTextFormat*     tf_wp_app_hdr_ = nullptr;
    IDWriteTextFormat*     tf_wp_pivot_   = nullptr;
    IDWriteTextFormat*     tf_wp_menu_    = nullptr;

    // Theme & Resizable Pane Layout
    int   accent_idx_        = 0;
    bool  dark_mode_         = false;
    float nav_width_         = 248.0f;
    float list_width_        = 356.0f;
    bool  drag_nav_split_    = false;
    bool  drag_list_split_   = false;
    float drag_start_x_      = 0.0f;
    float drag_start_w_      = 0.0f;

    // Animations & Timing
    LARGE_INTEGER qpc_freq_{};
    LARGE_INTEGER qpc_last_{};
    bool          anim_timer_on_ = false;
    float         sync_dot_time_ = 0.0f;

    SpringTween launch_anim_;
    SpringTween nav_sel_y_anim_;    // Smooth vertical glide for active nav highlight & white bar
    bool        nav_sel_anim_init_ = false;
    SpringTween list_enter_anim_;
    SpringTween reading_enter_anim_;
    SpringTween appbar_anim_;       // 0 = hidden, 1 = visible
    SpringTween flyout_anim_;       // 0 = hidden, 1 = visible
    SpringTween dark_switch_anim_;  // 0 = light, 1 = dark
    SpringTween inline_reply_anim_; // 0 = hidden, 1 = open
    SpringTween toast_anim_;        // 0 = hidden, 1 = visible
    SpringTween press_scale_anim_;  // 1.0 -> 0.965 Metro tile press snap
    SpringTween phone_page_anim_;   // 0 -> 1 Windows Phone Continuum page slide
    SpringTween phone_pivot_anim_;  // 0 -> 1 Windows Phone 8.1 Pivot horizontal glide
    SpringTween phone_drawer_anim_; // 0 = closed, 1 = open W10M slide-in nav drawer
    SpringTween phone_appbar_anim_; // 0 = 54px collapsed circles, 1 = expanded WP AppBar menu
    float       toast_hold_sec_ = 0.0f;

    // Windows Phone 8.1 / Windows 10 Mobile responsive state
    bool        was_phone_mode_       = false;
    PhoneView   phone_view_           = PhoneView::List;
    float       phone_page_dir_       = 1.0f;  // +1 forward slide, -1 back slide
    float       phone_pivot_dir_      = 1.0f;  // +1 slide left, -1 slide right
    bool        phone_drawer_open_    = false;
    bool        phone_appbar_expanded_= false;
    bool        phone_search_open_    = false;
    float       saved_desktop_w_      = 1280.0f;
    float       saved_desktop_h_      = 820.0f;

    SmoothScroll nav_scroll_;
    SmoothScroll list_scroll_;
    SmoothScroll reading_scroll_;

    // Interactive Hover / Press Tracking
    float mouse_x_ = -1.0f;
    float mouse_y_ = -1.0f;
    int   hover_nav_idx_   = -1;
    int   hover_msg_idx_   = -1;
    int   hover_cap_btn_   = -1; // 0=min, 1=max, 2=close
    int   hover_appbar_id_ = 0;
    int   hover_cmd_id_    = 0;
    int   pressed_kind_    = 0;  // 1=nav, 2=msg, 3=appbar, 4=cmd
    int   pressed_idx_     = -1;
    bool  html_selecting_  = false;
    bool  html_dragged_    = false;
    float html_sel_down_x_ = 0.0f;
    float html_sel_down_y_ = 0.0f;
    float html_sel_anchor_x_ = 0.0f;
    float html_sel_anchor_y_ = 0.0f;

    // Overlay States
    bool appbar_open_       = false;
    bool flyout_open_       = false;
    bool flyout_add_mode_   = false;
    bool flyout_direct_proxy_ = false;
    bool compose_open_      = false;
    bool compose_markdown_  = true;
    bool compose_preview_   = false;
    int  compose_from_idx_  = 0;
    bool inline_reply_open_ = false;
    bool syncing_           = false;
    bool sending_           = false;

    std::wstring status_text_ = L"Ready";
    std::wstring toast_title_;
    std::wstring toast_body_;

    // Mail Core State
    bm_client_t* client_ = nullptr;
    bool         current_direct_proxy_ = false;
    FilterKind   filter_ = FilterKind::All;

    std::vector<SavedAccount>                             accounts_;
    std::unordered_map<std::string, std::vector<FolderEntry>> folders_by_account_;
    std::vector<NavItem>                                  nav_items_;
    NavItem                                               active_nav_{ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", 0, {} };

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
    MetroHtmlCanvas       html_canvas_;
    MetroHtmlCanvas       preview_canvas_;

    // Cached interactive rects computed each frame
    std::vector<RectButton> appbar_buttons_;
    std::vector<RectButton> reading_cmd_buttons_;
    D2D1_RECT_F             cap_min_rect_{};
    D2D1_RECT_F             cap_max_rect_{};
    D2D1_RECT_F             cap_close_rect_{};
    D2D1_RECT_F             nav_new_btn_rect_{};
    D2D1_RECT_F             nav_settings_rect_{};
    D2D1_RECT_F             nav_appbar_rect_{};
    D2D1_RECT_F             sync_btn_rect_{};
    D2D1_RECT_F             filter_rects_[3]{};
    D2D1_RECT_F             peek_bar_rect_{};
    D2D1_RECT_F             html_area_rect_{};
    std::vector<std::pair<BurnMail::UiCommon::AttachmentItem, D2D1_RECT_F>> read_att_rects_;
    D2D1_RECT_F             inline_send_rect_{};
    D2D1_RECT_F             inline_discard_rect_{};
    D2D1_RECT_F             compose_send_rect_{};
    D2D1_RECT_F             compose_save_draft_rect_{};
    D2D1_RECT_F             compose_discard_rect_{};
    D2D1_RECT_F             compose_attach_rect_{};
    std::vector<D2D1_RECT_F> compose_att_rects_;
    D2D1_RECT_F             compose_md_rect_{};
    D2D1_RECT_F             compose_write_rect_{};
    D2D1_RECT_F             compose_preview_rect_{};
    D2D1_RECT_F             compose_from_rect_{};
    D2D1_RECT_F             flyout_back_rect_{};
    D2D1_RECT_F             flyout_dark_rect_{};
    D2D1_RECT_F             flyout_accent_rects_[kAccentPresetCount]{};
    D2D1_RECT_F             flyout_era_rects_[BurnMail::Windows::kUiEraCount]{};
    D2D1_RECT_F             flyout_add_toggle_rect_{};
    D2D1_RECT_F             flyout_ms_oauth_rect_{};
    D2D1_RECT_F             flyout_qr_rect_{};
    D2D1_RECT_F             flyout_refresh_rect_{};
    D2D1_RECT_F             flyout_proxy_rect_{};
    D2D1_RECT_F             flyout_save_rect_{};
    D2D1_RECT_F             flyout_phone_rect_{};

    int                     auto_refresh_minutes_ = BurnMail::UiCommon::kDefaultAutoRefreshMinutes;
    BurnMail::UiCommon::IdleWatchManager idle_watch_;
    BurnMail::WinCommon::WindowsTrayNotifier tray_;
    bool                    really_quit_          = false;
    bool                    oauth_in_progress_    = false;
    D2D1_RECT_F             phone_back_rect_{};
    D2D1_RECT_F             phone_folder_hdr_rect_{};
    D2D1_RECT_F             phone_ellipsis_rect_{};
    std::vector<RectButton> phone_appbar_buttons_;
    std::vector<RectButton> phone_menu_items_;
    int                     hover_phone_btn_id_ = 0;
    std::vector<std::pair<std::string, D2D1_RECT_F>> flyout_remove_rects_;

    // Thread-safe UI task queue
    std::mutex                        ui_mutex_;
    std::vector<std::function<void()>> ui_tasks_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::atomic<uint64_t>              msg_load_seq_{ 0 };
    BurnMail::UiCommon::EditorLspController lsp_;
    std::atomic<uint64_t>                   lsp_seq_{ 0 };
};

} // namespace BurnMail::Metro
