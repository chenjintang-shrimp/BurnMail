#pragma once

#include "AeroHtmlCanvas.h"
#include "AeroIcons.h"
#include "AeroSystemIcons.h"
#include "AeroTheme.h"
#include "CredentialStore.h"
#include "../Common/UiSwitcher.h"
#include "../Common/WindowsTrayNotifier.h"
#include "../../Common/AttachmentHelper.h"
#include "../../Common/EditorLspController.h"
#include "../../Common/IdleWatchManager.h"
#include "../../Common/LocalDraftHelper.h"
#include "../../Common/OAuthVaultHelper.h"

#include <burnmail/burnmail.h>

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>

#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::Aero {

class AeroApp {
public:
    AeroApp();
    ~AeroApp();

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
        int              indent = 0;
        D2D1_RECT_F      rect{};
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

    struct CmdButton {
        int          id = 0;
        D2D1_RECT_F  rect{};
        AeroIconKind icon = AeroIconKind::None;
        std::wstring label;
        bool         enabled = true;
        float        glow = 0.0f; // Smooth 180ms Windows 7 luminous hover glow (0..1)
    };

    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(UINT msg, WPARAM wp, LPARAM lp);

    bool CreateDeviceIndependentResources();
    bool CreateDeviceResources();
    void DiscardDeviceResources();
    void UpdateDpiScale();
    void CreateNativeControls();
    void LayoutNativeControls();

    void PostUiTask(std::function<void()> fn);
    void DrainUiTasks();
    void EnsureAnimLoop();
    void TickAnimations(float dt);
    void Render();

    void ApplyDwmBackdropForCurrentPreset();
    bool UseCustomTitleBar() const { return glass_backend_ != GlassBackend::NativeWin7Frame; }
    float GlassBarH() const { return UseCustomTitleBar() ? 29.0f : 0.0f; }
    float TopTotalH() const { return GlassBarH() + 34.0f; }
    float OverlayFieldsTop() const { return TopTotalH() + (UseCustomTitleBar() ? 266.0f : 226.0f); }
    float FrameInset() const;
    void DrawGlassTitleBar(const AeroGlassPreset& p, float W);
    void DrawAeroCommandBar(const AeroGlassPreset& p, float fx, float fw);
    void DrawNavPane(const AeroGlassPreset& p, float fx, float bot);
    void DrawMessageList(const AeroGlassPreset& p, float list_x, float list_w, float bot);
    void DrawReadingOrCompose(const AeroGlassPreset& p, float rx, float rw, float bot);
    void DrawStatusBar(const AeroGlassPreset& p, float fx, float fw, float bot);
    void DrawAccountsOverlay(const AeroGlassPreset& p, float W, float H);
    void DrawAeroToast(const AeroGlassPreset& p, float W);
    void DrawAeroMarqueeBar(float x, float y, float w, float h);

    void OnMouseMove(float x, float y);
    void OnLButtonDown(float x, float y);
    void OnLButtonUp(float x, float y);
    void OnLButtonDblClk(float x, float y);
    void OnMouseWheel(float x, float y, int delta);
    void OnKeyDown(WPARAM vk);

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

    void SetOverlayOpen(bool open);
    void ShowToast(const std::wstring& title, const std::wstring& body);
    void SaveSettingsToRegistry() const;
    void LoadSettingsFromRegistry();
    std::string EmailForAccountId(const std::string& id) const;

    HINSTANCE hinst_     = nullptr;
    HWND      hwnd_      = nullptr;
    float     dpi_scale_ = 1.0f;
    float     client_w_  = 1280.0f;
    float     client_h_  = 820.0f;

    // Native Win32 EDIT controls (full Chinese IME + selection + undo)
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
    IDWriteTextFormat*     tf_title_      = nullptr;
    IDWriteTextFormat*     tf_cmd_        = nullptr;
    IDWriteTextFormat*     tf_nav_        = nullptr;
    IDWriteTextFormat*     tf_nav_b_      = nullptr;
    IDWriteTextFormat*     tf_sender_     = nullptr;
    IDWriteTextFormat*     tf_sender_b_   = nullptr;
    IDWriteTextFormat*     tf_subject_    = nullptr;
    IDWriteTextFormat*     tf_snippet_    = nullptr;
    IDWriteTextFormat*     tf_caption_    = nullptr;
    IDWriteTextFormat*     tf_reading_h_  = nullptr;
    IDWriteTextFormat*     tf_center_     = nullptr;
    IDWriteTextFormat*     tf_avatar_     = nullptr;

    // Theme & Resizable Layout
    GlassBackend glass_backend_   = GlassBackend::SoftwareFallback;
    GlassBlurMode blur_mode_      = GlassBlurMode::SystemBlur;
    int          glass_idx_       = 0;
    float nav_width_       = 236.0f;
    float list_width_      = 352.0f;
    bool  drag_nav_split_  = false;
    bool  drag_list_split_ = false;
    float drag_start_x_    = 0.0f;
    float drag_start_w_    = 0.0f;

    // VSync Animations
    LARGE_INTEGER qpc_freq_{};
    LARGE_INTEGER qpc_last_{};
    bool          anim_active_  = false;
    float         marquee_time_ = 0.0f;
    float         cap_glow_[3]{ 0.0f, 0.0f, 0.0f }; // Smooth Aero glow on Min / Max / Ruby Close!

    AeroTween nav_sel_y_anim_;
    bool      nav_sel_anim_init_ = false;
    AeroTween reading_fade_anim_;
    AeroTween inline_reply_anim_;
    AeroTween overlay_anim_;
    AeroTween toast_anim_;
    float     toast_hold_sec_ = 0.0f;

    SmoothScroll nav_scroll_;
    SmoothScroll list_scroll_;
    SmoothScroll reading_scroll_;

    // Hover & Press
    float mouse_x_       = -1.0f;
    float mouse_y_       = -1.0f;
    int   hover_cap_     = -1;
    int   hover_cmd_id_  = 0;
    int   pressed_cmd_id_= 0;
    int   hover_nav_idx_ = -1;
    int   hover_msg_idx_ = -1;
    bool  html_selecting_ = false;
    bool  html_dragged_   = false;
    float html_sel_down_x_ = 0.0f;
    float html_sel_down_y_ = 0.0f;
    float html_sel_anchor_x_ = 0.0f;
    float html_sel_anchor_y_ = 0.0f;

    // Modes & Core State
    bool overlay_open_       = false;
    bool overlay_add_mode_   = false;
    bool overlay_direct_proxy_ = false;
    bool compose_open_       = false;
    bool compose_markdown_   = true;
    bool compose_preview_    = false;
    int  compose_from_idx_   = 0;
    bool inline_reply_open_  = false;
    bool syncing_            = false;
    bool sending_            = false;

    std::wstring status_text_ = L"Ready";
    std::wstring toast_title_;
    std::wstring toast_body_;

    bm_client_t* client_ = nullptr;
    bool         current_direct_proxy_ = false;
    FilterKind   filter_ = FilterKind::All;

    std::vector<SavedAccount>                                 accounts_;
    std::unordered_map<std::string, std::vector<FolderEntry>> folders_by_account_;
    std::vector<NavItem>                                      nav_items_;
    NavItem                                                   active_nav_{ true, false, "", "INBOX", "All Inboxes", L"All Inboxes", BM_FOLDER_ALL, 0, {} };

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
    AeroHtmlCanvas        html_canvas_;
    AeroHtmlCanvas        preview_canvas_;
    AeroSystemIcons       sys_icons_;

    // Cached interactive rects
    std::vector<CmdButton> cmd_buttons_;
    D2D1_RECT_F            cap_rects_[3]{};
    D2D1_RECT_F            filter_rects_[3]{};
    D2D1_RECT_F            html_area_rect_{};
    std::vector<std::pair<BurnMail::UiCommon::AttachmentItem, D2D1_RECT_F>> read_att_rects_;
    D2D1_RECT_F            inline_send_rect_{};
    D2D1_RECT_F            inline_discard_rect_{};
    D2D1_RECT_F            compose_send_rect_{};
    D2D1_RECT_F            compose_save_draft_rect_{};
    D2D1_RECT_F            compose_discard_rect_{};
    D2D1_RECT_F            compose_attach_rect_{};
    std::vector<D2D1_RECT_F> compose_att_rects_;
    D2D1_RECT_F            compose_md_rect_{};
    D2D1_RECT_F            compose_write_rect_{};
    D2D1_RECT_F            compose_preview_rect_{};
    D2D1_RECT_F            compose_from_rect_{};
    D2D1_RECT_F            overlay_close_rect_{};
    D2D1_RECT_F            overlay_glass_rects_[kGlassPresetCount]{};
    D2D1_RECT_F            overlay_blur_rects_[kGlassBlurModeCount]{};
    D2D1_RECT_F            overlay_era_rects_[BurnMail::Windows::kUiEraCount]{};
    D2D1_RECT_F            overlay_add_toggle_rect_{};
    D2D1_RECT_F            overlay_ms_oauth_rect_{};
    D2D1_RECT_F            overlay_refresh_rect_{};
    D2D1_RECT_F            overlay_qr_rect_{};
    D2D1_RECT_F            overlay_proxy_rect_{};
    D2D1_RECT_F            overlay_save_rect_{};
    std::vector<std::pair<std::string, D2D1_RECT_F>> overlay_remove_rects_;

    int  auto_refresh_minutes_ = BurnMail::UiCommon::kDefaultAutoRefreshMinutes;
    BurnMail::UiCommon::IdleWatchManager idle_watch_;
    BurnMail::WinCommon::WindowsTrayNotifier tray_;
    bool really_quit_          = false;
    bool oauth_in_progress_    = false;

    std::mutex                         ui_mutex_;
    std::vector<std::function<void()>> ui_tasks_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::atomic<uint64_t>              msg_load_seq_{ 0 };
    BurnMail::UiCommon::EditorLspController lsp_;
    std::atomic<uint64_t>                   lsp_seq_{ 0 };
};

} // namespace BurnMail::Aero
