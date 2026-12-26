#pragma once

#include "BreezeTheme.h"
#include "CredentialStore.h"
#include "QtHtmlWidget.h"
#include "../../Common/AttachmentHelper.h"
#include "../../Common/EditorLspController.h"
#include "../../Common/IdleWatchManager.h"
#include "../../Common/LocalDraftHelper.h"
#include "../../Common/OAuthVaultHelper.h"

#include <burnmail/burnmail.h>

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QStackedWidget>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::QtBreeze {

class BreezeWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit BreezeWindow(QWidget* parent = nullptr);
    ~BreezeWindow() override;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    enum class FilterKind { All, Unread, Starred };

    struct FolderEntry {
        std::string      folder_id;
        std::string      display_name;
        bm_folder_role_t role = BM_FOLDER_CUSTOM;
    };

    struct NavTarget {
        bool             is_unified = true;
        std::string      account_id;
        std::string      folder_id = "INBOX";
        QString          label     = QStringLiteral("All Inboxes");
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

    void BuildUi();
    void WireShortcuts();
    void ApplyTheme();
    void RefreshIcons();
    void LoadSettings();
    void SaveSettings() const;

    void ShowToast(const QString& title, const QString& body);
    void SetupSystemTray();
    void SendSystemNotification(const QString& title, const QString& body);
    void PositionToast();
    void UpdateStatusBar();

    bool EnsureClientOpen(bool direct_proxy);
    bool RegisterAccountInCore(const SavedAccount& acc);
    static void BURNMAIL_CALL OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data);
    void ConfigureAutoRefreshTimer(int minutes, bool persist);
    void SyncIdleWatchers();
    void StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email);
    void RebuildNavTree();
    void RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote);
    void RefreshMessageList();
    void SyncCurrentViewAsync();
    void LoadAndShowMessage(const MsgEntry& msg);
    void RelayoutActiveHtml();
    void UpdateActionState();
    void ToggleMessageFlag(const MsgEntry& msg, uint32_t flag);

    void OpenCompose(bool open);
    void SaveCurrentDraft();
    void OpenLocalDraftInCompose(const std::string& draft_id);
    void OpenInlineReply(bool open);
    void RebuildReadAttachmentsUi();
    void DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att);
    void PickComposeAttachments();
    void RebuildComposeAttachmentsUi();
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
    void OpenSettingsDialog();
    std::string EmailForAccountId(const std::string& id) const;

    // Theme state
    bool dark_mode_  = false;
    int  accent_idx_ = 0;

    // Header bar widgets
    QWidget*     header_bar_   = nullptr;
    QPushButton* btn_new_mail_ = nullptr;
    QToolButton* btn_sync_     = nullptr;
    QToolButton* btn_reply_    = nullptr;
    QToolButton* btn_read_     = nullptr;
    QToolButton* btn_flag_     = nullptr;
    QLineEdit*   le_search_    = nullptr;
    QToolButton* btn_theme_    = nullptr;
    QToolButton* btn_settings_ = nullptr;

    // Main 3-pane splitter
    QSplitter*   splitter_       = nullptr;
    QTreeWidget* nav_tree_       = nullptr;

    // Message list pane
    QLabel*       lbl_folder_title_ = nullptr;
    QPushButton*  btn_filter_all_   = nullptr;
    QPushButton*  btn_filter_unread_= nullptr;
    QPushButton*  btn_filter_flag_  = nullptr;
    QProgressBar* sync_progress_    = nullptr;
    QListWidget*  msg_list_         = nullptr;
    QLabel*       lbl_empty_list_   = nullptr;

    // Right pane stack (0=Empty, 1=Reading, 2=Compose)
    QStackedWidget* right_stack_       = nullptr;
    QLabel*         lbl_empty_icon_    = nullptr;
    QFrame*         read_header_card_  = nullptr;
    QLabel*         lbl_read_subject_  = nullptr;
    QLabel*         lbl_read_avatar_   = nullptr;
    QLabel*         lbl_read_sender_   = nullptr;
    QLabel*         lbl_read_email_    = nullptr;
    QLabel*         lbl_read_date_     = nullptr;
    QScrollArea*    read_att_bar_      = nullptr;
    QHBoxLayout*    read_att_layout_   = nullptr;
    QFrame*         inline_reply_card_ = nullptr;
    QLabel*         lbl_inline_reply_  = nullptr;
    QPlainTextEdit* te_inline_reply_   = nullptr;
    QPushButton*    btn_inline_send_   = nullptr;
    QScrollArea*    body_scroll_       = nullptr;
    QtHtmlWidget*   html_view_         = nullptr;

    // Compose widgets
    QPushButton*    btn_comp_send_    = nullptr;
    QPushButton*    btn_comp_attach_  = nullptr;
    QPushButton*    btn_comp_md_      = nullptr;
    QPushButton*    btn_comp_write_   = nullptr;
    QPushButton*    btn_comp_preview_ = nullptr;
    QComboBox*      cb_comp_from_     = nullptr;
    QLineEdit*      le_comp_to_       = nullptr;
    QLineEdit*      le_comp_subj_     = nullptr;
    QScrollArea*    comp_att_bar_     = nullptr;
    QHBoxLayout*    comp_att_layout_  = nullptr;
    QStackedWidget* comp_body_stack_  = nullptr;
    QPlainTextEdit* te_comp_body_     = nullptr;
    QLabel*         lbl_comp_lsp_     = nullptr;
    QTimer*         lsp_debounce_     = nullptr;
    BurnMail::UiCommon::EditorLspController lsp_;
    std::atomic<uint64_t> lsp_seq_{ 0 };
    std::atomic<uint64_t> msg_load_seq_{ 0 };
    QScrollArea*    preview_scroll_   = nullptr;
    QtHtmlWidget*   preview_view_     = nullptr;

    // Status bar & Kirigami-style passive toast
    QLabel*  lbl_status_left_  = nullptr;
    QLabel*  lbl_status_right_ = nullptr;
    QFrame*  toast_frame_      = nullptr;
    QLabel*  lbl_toast_title_  = nullptr;
    QLabel*  lbl_toast_body_   = nullptr;
    QTimer*  toast_timer_        = nullptr;
    QTimer*  auto_refresh_timer_ = nullptr;
    int      auto_refresh_minutes_ = BurnMail::UiCommon::kDefaultAutoRefreshMinutes;
    BurnMail::UiCommon::IdleWatchManager idle_watch_;
    QSystemTrayIcon* tray_icon_    = nullptr;
    bool     really_quit_          = false;
    bool     shown_tray_hint_      = false;
    bool     oauth_in_progress_    = false;

    // Core & App state
    bm_client_t* client_               = nullptr;
    bool         current_direct_proxy_ = false;
    FilterKind   filter_               = FilterKind::All;
    bool         updating_ui_          = false;
    bool         compose_open_         = false;
    bool         compose_markdown_     = true;
    bool         compose_preview_      = false;
    bool         inline_reply_open_    = false;
    bool         syncing_              = false;
    bool         sending_              = false;
    QString      status_text_          = QStringLiteral("Ready");

    std::vector<SavedAccount>                                 accounts_;
    std::unordered_map<std::string, std::vector<FolderEntry>> folders_by_account_;
    NavTarget                                                 active_nav_;

    std::vector<MsgEntry> messages_;
    MsgEntry              active_msg_;
    bool                  has_active_msg_  = false;
    std::string           active_html_;
    bool                  active_is_plain_ = false;
    std::string           active_plain_;
    std::vector<BurnMail::UiCommon::AttachmentItem>  active_attachments_;
    std::vector<BurnMail::UiCommon::DraftAttachment> compose_attachments_;
    std::vector<BurnMail::UiCommon::LocalDraft>      local_drafts_;
    std::string                                      active_draft_id_;
};

} // namespace BurnMail::QtBreeze
