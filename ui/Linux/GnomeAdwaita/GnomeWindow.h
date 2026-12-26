#pragma once

#include "CredentialStore.h"
#include "GtkHtmlCanvas.h"
#include "../../Common/AttachmentHelper.h"
#include "../../Common/EditorLspController.h"
#include "../../Common/IdleWatchManager.h"
#include "../../Common/LocalDraftHelper.h"
#include "../../Common/OAuthVaultHelper.h"
#include "../Common/LinuxDbusTrayNotifier.h"

#include <adwaita.h>
#include <burnmail/burnmail.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::Gnome {

struct FolderItem {
    std::string account_id;
    std::string folder_id;
    std::string display_name;
    bm_folder_role_t role = BM_FOLDER_CUSTOM;
    uint32_t unread_count = 0;
    bool is_unified = false;
};

struct MessageItem {
    std::string account_id;
    std::string folder_id;
    std::string uid;
    std::string message_id;
    std::string from_name;
    std::string from_email;
    std::string subject;
    std::string snippet;
    int64_t     date_ms = 0;
    uint32_t    flags   = 0;
    // Optional pre-populated body + inline CID PNG assets for --demo preview mode
    std::string demo_html;
    std::unordered_map<std::string, std::vector<uint8_t>> demo_assets;
};

class GnomeWindow {
public:
    GnomeWindow(AdwApplication* app, bool demo_mode, const std::string& snapshot_path);
    ~GnomeWindow();

    GnomeWindow(const GnomeWindow&) = delete;
    GnomeWindow& operator=(const GnomeWindow&) = delete;

    void Present();

    // Actions callable from accelerators
    void OpenCompose(const std::string& to = {}, const std::string& subject = {},
                     const std::string& in_reply_to = {});
    void SaveCurrentDraft();
    void OpenLocalDraftInCompose(const std::string& draft_id);
    void TriggerSync();
    void ToggleSearch();
    void ToggleQuickReply();
    void ToggleReadFlag();
    void ToggleStarFlag();
    void ToggleDarkTheme();
    void OpenPreferences();

private:
    enum class FilterMode { All = 0, Unread = 1, Flagged = 2 };
    enum class ComposeFormat { Markdown = 0, Typst = 1, Plain = 2 };

    void InstallCss();
    void BuildUi();
    void SetupActions();

    // Backend lifecycle
    void InitClient();
    void LoadSavedAccounts();
    void LoadDemoData();
    static void BURNMAIL_CALL OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data);
    void ConfigureAutoRefreshTimer(int minutes, bool persist);
    void SyncIdleWatchers();
    void StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email);

    // UI refresh
    void RebuildSidebar();
    void QueryCurrentFolder();
    void RebuildMessageList();
    void ShowMessage(const MessageItem& msg);
    void RenderReadHtml(const std::string& html, bool dark_surface);
    void RebuildReadAttachmentsUi();
    void DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att);
    void PickComposeAttachments();
    void RebuildComposeAttachmentsUi();
    void RenderComposePreview();
    void ScheduleComposeLspSync();
    void TriggerComposeCompletion();
    void UpdateActionStates();
    void UpdateThemeButtonIcon();
    void SetSyncBusy(bool busy, const std::string& subtitle = {});
    void ShowToast(const std::string& text);
    void RestoreFromTray();
    void QuitApplication();

    // Async helpers
    void PostUi(std::function<void()> fn);
    void ConnectAndSyncAccount(const SavedAccount& acc, bool show_toast);
    void SyncCurrentScope();
    void SendQuickReply();
    void SendComposedMail();

    // Snapshot helper for headless / automated verification
    void CaptureSnapshotAndQuit();

    AdwApplication* app_ = nullptr;
    GtkWidget*      window_ = nullptr;
    AdwToastOverlay* toast_overlay_ = nullptr;

    // Sidebar widgets
    GtkWidget* sidebar_list_ = nullptr;

    // Message list widgets
    AdwWindowTitle* list_title_ = nullptr;
    GtkWidget*      sync_btn_ = nullptr;
    GtkWidget*      search_toggle_ = nullptr;
    GtkWidget*      search_bar_ = nullptr;
    GtkWidget*      search_entry_ = nullptr;
    GtkWidget*      filter_all_btn_ = nullptr;
    GtkWidget*      filter_unread_btn_ = nullptr;
    GtkWidget*      filter_flagged_btn_ = nullptr;
    GtkWidget*      sync_progress_ = nullptr;
    GtkWidget*      msg_list_ = nullptr;
    guint           pulse_timer_id_ = 0;

    // Detail / right pane widgets
    GtkWidget* reply_btn_ = nullptr;
    GtkWidget* read_btn_ = nullptr;
    GtkWidget* flag_btn_ = nullptr;
    GtkWidget* theme_btn_ = nullptr;
    GtkWidget* detail_stack_ = nullptr;
    AdwStatusPage* empty_status_ = nullptr;

    // Reading view
    AdwAvatar* read_avatar_ = nullptr;
    GtkWidget* read_subject_lbl_ = nullptr;
    GtkWidget* read_from_lbl_ = nullptr;
    GtkWidget* read_date_lbl_ = nullptr;
    GtkWidget* read_att_scroll_ = nullptr;
    GtkWidget* read_att_box_ = nullptr;
    GtkWidget* quick_reply_revealer_ = nullptr;
    GtkWidget* quick_reply_view_ = nullptr;
    GtkWidget* read_scroll_ = nullptr;
    std::unique_ptr<GtkHtmlCanvas> read_canvas_;

    // Compose view
    GtkWidget* compose_attach_btn_ = nullptr;
    GtkWidget* compose_md_toggle_ = nullptr;
    GtkWidget* compose_write_btn_ = nullptr;
    GtkWidget* compose_preview_btn_ = nullptr;
    GtkWidget* compose_from_dropdown_ = nullptr;
    GtkWidget* compose_to_entry_ = nullptr;
    GtkWidget* compose_subject_entry_ = nullptr;
    GtkWidget* compose_att_scroll_ = nullptr;
    GtkWidget* compose_att_box_ = nullptr;
    GtkWidget* compose_stack_ = nullptr;
    GtkWidget* compose_text_view_ = nullptr;
    GtkWidget* compose_lsp_status_ = nullptr;
    GtkWidget* compose_preview_scroll_ = nullptr;
    std::unique_ptr<GtkHtmlCanvas> compose_preview_canvas_;
    std::string compose_in_reply_to_;
    BurnMail::UiCommon::EditorLspController lsp_;
    std::atomic<uint64_t> lsp_seq_{ 0 };
    guint lsp_debounce_id_ = 0;

    // Core state
    bm_client_t* client_ = nullptr;
    std::vector<SavedAccount> accounts_;
    std::vector<FolderItem>   folders_;
    std::vector<MessageItem>  messages_;
    std::vector<MessageItem>  filtered_messages_;

    bool        selected_unified_ = true;
    std::string selected_account_id_;
    std::string selected_folder_id_ = "INBOX";
    std::string selected_folder_name_ = "All Inboxes";
    FilterMode  filter_mode_ = FilterMode::All;
    std::string search_query_;
    ComposeFormat compose_format_ = ComposeFormat::Markdown;

    bool        has_current_msg_ = false;
    MessageItem current_msg_;
    std::string current_raw_html_;
    bool        current_is_plain_text_ = false;
    std::vector<BurnMail::UiCommon::AttachmentItem>  active_attachments_;
    std::vector<BurnMail::UiCommon::DraftAttachment> compose_attachments_;
    std::vector<BurnMail::UiCommon::LocalDraft>      local_drafts_;
    std::string                                      active_draft_id_;
    bool        sync_busy_ = false;
    bool        rebuilding_ui_ = false;
    guint       auto_refresh_timer_id_ = 0;
    int         auto_refresh_minutes_ = BurnMail::UiCommon::kDefaultAutoRefreshMinutes;
    BurnMail::UiCommon::IdleWatchManager idle_watch_;
    BurnMail::LinuxCommon::LinuxDbusTrayNotifier dbus_tray_;
    bool        really_quit_ = false;
    bool        holding_app_ = false;
    bool        shown_tray_hint_ = false;
    bool        oauth_in_progress_ = false;

    bool        demo_mode_ = false;
    std::string snapshot_path_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
};

} // namespace BurnMail::Gnome
