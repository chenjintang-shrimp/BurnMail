#include "GnomeWindow.h"
#include "MathPngRenderer.h"
#include "../Common/LinuxUiSwitcher.h"
#include "../../Common/BurnMailUriHelper.h"
#include "../../Common/QrCodeHelper.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <thread>

namespace BurnMail::Gnome {
namespace {

struct IdlePayload {
    std::shared_ptr<std::atomic<bool>> alive;
    std::function<void()> fn;
};

gboolean DispatchIdle(gpointer data) {
    auto* p = static_cast<IdlePayload*>(data);
    if (p->alive && p->alive->load(std::memory_order_acquire) && p->fn) {
        p->fn();
    }
    return G_SOURCE_REMOVE;
}

void DestroyIdlePayload(gpointer data) {
    delete static_cast<IdlePayload*>(data);
}

std::string FormatShortDate(int64_t ms) {
    if (ms <= 0) return "";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tm_val{};
    localtime_r(&t, &tm_val);

    std::time_t now = std::time(nullptr);
    std::tm now_tm{};
    localtime_r(&now, &now_tm);

    char buf[64]{};
    if (tm_val.tm_year == now_tm.tm_year && tm_val.tm_yday == now_tm.tm_yday) {
        std::strftime(buf, sizeof(buf), "%H:%M", &tm_val);
    } else if (tm_val.tm_year == now_tm.tm_year) {
        std::strftime(buf, sizeof(buf), "%b %d", &tm_val);
    } else {
        std::strftime(buf, sizeof(buf), "%Y-%m-%d", &tm_val);
    }
    return buf;
}

std::string FormatFullDate(int64_t ms) {
    if (ms <= 0) return "";
    std::time_t t = static_cast<std::time_t>(ms / 1000);
    std::tm tm_val{};
    localtime_r(&t, &tm_val);
    char buf[64]{};
    std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm_val);
    return buf;
}

std::string EscapeHtml(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 32);
    for (char c : in) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

std::string WrapPlainTextAsHtml(const std::string& plain, bool dark) {
    const char* bg = dark ? "#242424" : "#ffffff";
    const char* fg = dark ? "#f2f2f2" : "#1e1e1e";
    std::ostringstream oss;
    oss << "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>"
        << "body{margin:0;padding:4px 2px;background:" << bg << ";color:" << fg
        << ";font-family:Cantarell,sans-serif;font-size:14.5px;line-height:1.65;white-space:pre-wrap;word-wrap:break-word;}"
        << "</style></head><body>" << EscapeHtml(plain) << "</body></html>";
    return oss.str();
}

const char* IconForRole(bm_folder_role_t role) {
    switch (role) {
        case BM_FOLDER_INBOX:   return "mail-read-symbolic";
        case BM_FOLDER_SENT:    return "mail-send-symbolic";
        case BM_FOLDER_DRAFTS:  return "document-edit-symbolic";
        case BM_FOLDER_TRASH:   return "user-trash-symbolic";
        case BM_FOLDER_JUNK:    return "mail-mark-junk-symbolic";
        case BM_FOLDER_ARCHIVE: return "folder-documents-symbolic";
        default:                return "folder-symbolic";
    }
}

std::string LowercaseAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string GetTextViewString(GtkWidget* tv) {
    GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
    GtkTextIter start, end;
    gtk_text_buffer_get_bounds(buf, &start, &end);
    char* text = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
    std::string out = text ? text : "";
    g_free(text);
    return out;
}

void ClearListBox(GtkWidget* list_box) {
    while (GtkWidget* child = gtk_widget_get_first_child(list_box)) {
        gtk_list_box_remove(GTK_LIST_BOX(list_box), child);
    }
}

std::filesystem::path DbPath() {
    const char* xdg = std::getenv("XDG_DATA_HOME");
    std::filesystem::path base;
    if (xdg && xdg[0]) {
        base = xdg;
    } else {
        const char* home = std::getenv("HOME");
        base = std::filesystem::path(home ? home : ".") / ".local" / "share";
    }
    std::filesystem::path dir = base / "burnmail";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir / "burnmail.db";
}

bool IsDarkActive() {
    AdwStyleManager* sm = adw_style_manager_get_default();
    return adw_style_manager_get_dark(sm) != FALSE;
}

} // namespace

GnomeWindow::GnomeWindow(AdwApplication* app, bool demo_mode, const std::string& snapshot_path)
    : app_(app), demo_mode_(demo_mode), snapshot_path_(snapshot_path) {
    InstallCss();
    BuildUi();
    SetupActions();

    if (demo_mode_) {
        LoadDemoData();
    } else {
        auto alive = alive_;
        dbus_tray_.Initialize(
            "top.lincube.BurnMail.Gnome",
            "BurnMail",
            "mail-unread",
            {
                [this, alive]() {
                    if (!alive->load(std::memory_order_acquire)) return;
                    PostUi([this]() { RestoreFromTray(); });
                },
                [this, alive]() {
                    if (!alive->load(std::memory_order_acquire)) return;
                    PostUi([this]() { TriggerSync(); });
                },
                [this, alive]() {
                    if (!alive->load(std::memory_order_acquire)) return;
                    PostUi([this]() { QuitApplication(); });
                }
            }
        );
        InitClient();
        LoadSavedAccounts();
        ConfigureAutoRefreshTimer(BurnMail::UiCommon::LoadAutoRefreshMinutes(), false);
    }

    if (!snapshot_path_.empty()) {
        g_timeout_add(480, [](gpointer user_data) -> gboolean {
            auto* self = static_cast<GnomeWindow*>(user_data);
            self->CaptureSnapshotAndQuit();
            return G_SOURCE_REMOVE;
        }, this);
    }
}

GnomeWindow::~GnomeWindow() {
    alive_->store(false, std::memory_order_release);
    dbus_tray_.Shutdown();
    if (holding_app_ && app_) {
        g_application_release(G_APPLICATION(app_));
        holding_app_ = false;
    }
    if (lsp_debounce_id_ != 0) {
        g_source_remove(lsp_debounce_id_);
        lsp_debounce_id_ = 0;
    }
    lsp_.Stop();
    if (pulse_timer_id_ != 0) {
        g_source_remove(pulse_timer_id_);
        pulse_timer_id_ = 0;
    }
    if (auto_refresh_timer_id_ != 0) {
        g_source_remove(auto_refresh_timer_id_);
        auto_refresh_timer_id_ = 0;
    }
    idle_watch_.StopAll();
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
}

void GnomeWindow::Present() {
    gtk_window_present(GTK_WINDOW(window_));
}

void GnomeWindow::RestoreFromTray() {
    if (!window_) return;
    gtk_widget_set_visible(window_, TRUE);
    gtk_window_present(GTK_WINDOW(window_));
    if (holding_app_ && app_) {
        g_application_release(G_APPLICATION(app_));
        holding_app_ = false;
    }
}

void GnomeWindow::QuitApplication() {
    really_quit_ = true;
    dbus_tray_.Shutdown();
    if (holding_app_ && app_) {
        g_application_release(G_APPLICATION(app_));
        holding_app_ = false;
    }
    if (app_) {
        g_application_quit(G_APPLICATION(app_));
    }
}

void GnomeWindow::PostUi(std::function<void()> fn) {
    auto* payload = new IdlePayload{ alive_, std::move(fn) };
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, &DispatchIdle, payload, &DestroyIdlePayload);
}

void GnomeWindow::InstallCss() {
    static const char* kCss = R"CSS(
.bm-sidebar-pane {
    background-color: var(--sidebar-bg-color);
}
.bm-sidebar-section {
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 0.04em;
    opacity: 0.58;
    margin: 12px 12px 4px 12px;
}
.bm-count-pill {
    font-size: 11px;
    font-weight: 700;
    padding: 1px 7px;
    border-radius: 999px;
    background-color: color-mix(in srgb, currentColor 12%, transparent);
}
.bm-unread-dot {
    min-width: 8px;
    min-height: 8px;
    border-radius: 999px;
    background-color: var(--accent-bg-color);
}
.bm-star-active {
    color: #e5a50a;
}
.bm-msg-list row {
    border-radius: 10px;
    margin: 2px 6px;
    padding: 8px 10px;
}
.bm-account-tag {
    font-size: 10px;
    padding: 1px 6px;
    border-radius: 6px;
    background-color: color-mix(in srgb, currentColor 10%, transparent);
    opacity: 0.78;
}
.bm-filter-bar {
    padding: 4px 10px 8px 10px;
}
.bm-header-card {
    padding: 14px 16px;
}
.bm-body-card {
    overflow: hidden;
    padding: 0;
}
.bm-compose-editor {
    font-family: Cantarell, sans-serif;
    font-size: 14.5px;
    padding: 10px 12px;
}
.bm-quick-reply-card {
    padding: 10px 12px;
}
.bm-thin-progress progressbar trough {
    min-height: 3px;
}
.bm-thin-progress progressbar progress {
    min-height: 3px;
}
)CSS";
    GtkCssProvider* provider = gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider, kCss);
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION
    );
    g_object_unref(provider);
}

void GnomeWindow::BuildUi() {
    window_ = adw_application_window_new(GTK_APPLICATION(app_));
    gtk_window_set_title(GTK_WINDOW(window_), "BurnMail");
    gtk_window_set_default_size(GTK_WINDOW(window_), 1320, 820);
    g_signal_connect(window_, "close-request", G_CALLBACK(+[](GtkWindow*, gpointer ud) -> gboolean {
        auto* self = static_cast<GnomeWindow*>(ud);
        if (!self->really_quit_ && !self->demo_mode_ && self->dbus_tray_.IsConnected()) {
            if (!self->holding_app_ && self->app_) {
                g_application_hold(G_APPLICATION(self->app_));
                self->holding_app_ = true;
            }
            gtk_widget_set_visible(self->window_, FALSE);
            if (!self->shown_tray_hint_) {
                self->shown_tray_hint_ = true;
                self->dbus_tray_.ShowNotification(
                    "BurnMail is running in the background",
                    "IMAP IDLE stays connected for instant mail. Click the tray icon to reopen.");
            }
            return TRUE;
        }
        return FALSE;
    }), this);

    toast_overlay_ = ADW_TOAST_OVERLAY(adw_toast_overlay_new());
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(window_), GTK_WIDGET(toast_overlay_));

    // ======================== Pane 1: Sidebar ========================
    AdwToolbarView* sidebar_tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    gtk_widget_add_css_class(GTK_WIDGET(sidebar_tv), "bm-sidebar-pane");
    gtk_widget_set_size_request(GTK_WIDGET(sidebar_tv), 210, -1);

    AdwHeaderBar* sidebar_hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(sidebar_hb, FALSE);
    adw_header_bar_set_show_end_title_buttons(sidebar_hb, FALSE);
    GtkWidget* brand_title = gtk_label_new("BurnMail");
    gtk_widget_add_css_class(brand_title, "heading");
    adw_header_bar_set_title_widget(sidebar_hb, brand_title);

    GtkWidget* compose_btn = gtk_button_new_from_icon_name("mail-message-new-symbolic");
    gtk_widget_set_tooltip_text(compose_btn, "New Message (Ctrl+N)");
    gtk_widget_add_css_class(compose_btn, "suggested-action");
    g_signal_connect_swapped(compose_btn, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->OpenCompose(); }), this);
    adw_header_bar_pack_start(sidebar_hb, compose_btn);

    GtkWidget* prefs_btn = gtk_button_new_from_icon_name("preferences-system-symbolic");
    gtk_widget_set_tooltip_text(prefs_btn, "Accounts & Preferences");
    g_signal_connect_swapped(prefs_btn, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->OpenPreferences(); }), this);
    adw_header_bar_pack_end(sidebar_hb, prefs_btn);

    adw_toolbar_view_add_top_bar(sidebar_tv, GTK_WIDGET(sidebar_hb));

    sidebar_list_ = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(sidebar_list_), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(sidebar_list_, "navigation-sidebar");
    g_signal_connect(sidebar_list_, "row-selected", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        if (!row || self->rebuilding_ui_) return;
        int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "folder-idx")) - 1;
        if (idx < 0 || idx >= static_cast<int>(self->folders_.size())) return;
        const auto& f = self->folders_[idx];
        self->selected_unified_ = f.is_unified;
        self->selected_account_id_ = f.account_id;
        self->selected_folder_id_ = f.folder_id;
        self->selected_folder_name_ = f.display_name;
        self->QueryCurrentFolder();
    }), this);

    GtkWidget* sidebar_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sidebar_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sidebar_scroll), sidebar_list_);
    adw_toolbar_view_set_content(sidebar_tv, sidebar_scroll);

    // ======================== Pane 2: Message List ========================
    AdwToolbarView* list_tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    gtk_widget_set_size_request(GTK_WIDGET(list_tv), 300, -1);

    AdwHeaderBar* list_hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(list_hb, FALSE);
    adw_header_bar_set_show_end_title_buttons(list_hb, FALSE);
    list_title_ = ADW_WINDOW_TITLE(adw_window_title_new("All Inboxes", "0 messages"));
    adw_header_bar_set_title_widget(list_hb, GTK_WIDGET(list_title_));

    sync_btn_ = gtk_button_new_from_icon_name("view-refresh-symbolic");
    gtk_widget_set_tooltip_text(sync_btn_, "Sync Folder (F5)");
    g_signal_connect_swapped(sync_btn_, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->TriggerSync(); }), this);
    adw_header_bar_pack_start(list_hb, sync_btn_);

    search_toggle_ = gtk_toggle_button_new();
    gtk_button_set_icon_name(GTK_BUTTON(search_toggle_), "system-search-symbolic");
    gtk_widget_set_tooltip_text(search_toggle_, "Search Messages (Ctrl+F)");
    adw_header_bar_pack_end(list_hb, search_toggle_);

    adw_toolbar_view_add_top_bar(list_tv, GTK_WIDGET(list_hb));

    // Search bar
    search_bar_ = gtk_search_bar_new();
    search_entry_ = gtk_search_entry_new();
    gtk_widget_set_hexpand(search_entry_, TRUE);
    gtk_search_bar_set_child(GTK_SEARCH_BAR(search_bar_), search_entry_);
    gtk_search_bar_connect_entry(GTK_SEARCH_BAR(search_bar_), GTK_EDITABLE(search_entry_));
    g_object_bind_property(search_toggle_, "active", search_bar_, "search-mode-enabled",
                           static_cast<GBindingFlags>(G_BINDING_BIDIRECTIONAL | G_BINDING_SYNC_CREATE));
    g_signal_connect(search_entry_, "search-changed", G_CALLBACK(+[](GtkSearchEntry* entry, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        const char* txt = gtk_editable_get_text(GTK_EDITABLE(entry));
        self->search_query_ = txt ? txt : "";
        self->RebuildMessageList();
    }), this);
    adw_toolbar_view_add_top_bar(list_tv, search_bar_);

    // Filter pills (.linked segmented buttons)
    GtkWidget* filter_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(filter_box, "linked");
    gtk_widget_set_halign(filter_box, GTK_ALIGN_CENTER);

    filter_all_btn_ = gtk_toggle_button_new_with_label("All");
    filter_unread_btn_ = gtk_toggle_button_new_with_label("Unread");
    filter_flagged_btn_ = gtk_toggle_button_new_with_label("Flagged");
    gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(filter_unread_btn_), GTK_TOGGLE_BUTTON(filter_all_btn_));
    gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(filter_flagged_btn_), GTK_TOGGLE_BUTTON(filter_all_btn_));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(filter_all_btn_), TRUE);

    auto connect_filter = [this](GtkWidget* btn, FilterMode mode) {
        g_object_set_data(G_OBJECT(btn), "filter-mode", GINT_TO_POINTER(static_cast<int>(mode)));
        g_signal_connect(btn, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer ud) {
            if (!gtk_toggle_button_get_active(b)) return;
            auto* self = static_cast<GnomeWindow*>(ud);
            self->filter_mode_ = static_cast<FilterMode>(GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "filter-mode")));
            self->RebuildMessageList();
        }), this);
    };
    connect_filter(filter_all_btn_, FilterMode::All);
    connect_filter(filter_unread_btn_, FilterMode::Unread);
    connect_filter(filter_flagged_btn_, FilterMode::Flagged);

    gtk_box_append(GTK_BOX(filter_box), filter_all_btn_);
    gtk_box_append(GTK_BOX(filter_box), filter_unread_btn_);
    gtk_box_append(GTK_BOX(filter_box), filter_flagged_btn_);

    GtkWidget* filter_wrap = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(filter_wrap, "bm-filter-bar");
    gtk_box_append(GTK_BOX(filter_wrap), filter_box);

    sync_progress_ = gtk_progress_bar_new();
    gtk_widget_add_css_class(sync_progress_, "bm-thin-progress");
    gtk_widget_set_visible(sync_progress_, FALSE);
    gtk_box_append(GTK_BOX(filter_wrap), sync_progress_);
    adw_toolbar_view_add_top_bar(list_tv, filter_wrap);

    msg_list_ = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(msg_list_), GTK_SELECTION_SINGLE);
    gtk_widget_add_css_class(msg_list_, "bm-msg-list");
    g_signal_connect(msg_list_, "row-selected", G_CALLBACK(+[](GtkListBox*, GtkListBoxRow* row, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        if (!row || self->rebuilding_ui_) return;
        int idx = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(row), "msg-idx")) - 1;
        if (!self->selected_unified_ && self->selected_folder_id_ == "__LOCAL_DRAFTS__") {
            if (idx >= 0 && idx < static_cast<int>(self->local_drafts_.size())) {
                self->OpenLocalDraftInCompose(self->local_drafts_[idx].draft_id);
            }
            return;
        }
        if (idx < 0 || idx >= static_cast<int>(self->filtered_messages_.size())) return;
        self->ShowMessage(self->filtered_messages_[idx]);
    }), this);

    GtkWidget* list_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(list_scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(list_scroll), msg_list_);
    adw_toolbar_view_set_content(list_tv, list_scroll);

    // ======================== Pane 3: Reading / Compose ========================
    AdwToolbarView* detail_tv = ADW_TOOLBAR_VIEW(adw_toolbar_view_new());
    gtk_widget_set_hexpand(GTK_WIDGET(detail_tv), TRUE);

    AdwHeaderBar* detail_hb = ADW_HEADER_BAR(adw_header_bar_new());
    adw_header_bar_set_show_start_title_buttons(detail_hb, FALSE);
    adw_header_bar_set_show_end_title_buttons(detail_hb, TRUE);
    adw_header_bar_set_title_widget(detail_hb, gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));

    // Left-aligned message actions (minimal cursor travel from message list in LTR!)
    reply_btn_ = gtk_button_new_from_icon_name("mail-reply-sender-symbolic");
    gtk_widget_set_tooltip_text(reply_btn_, "Reply (Ctrl+R)");
    g_signal_connect_swapped(reply_btn_, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->ToggleQuickReply(); }), this);
    adw_header_bar_pack_start(detail_hb, reply_btn_);

    read_btn_ = gtk_button_new_from_icon_name("mail-mark-read-symbolic");
    gtk_widget_set_tooltip_text(read_btn_, "Toggle Read / Unread");
    g_signal_connect_swapped(read_btn_, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->ToggleReadFlag(); }), this);
    adw_header_bar_pack_start(detail_hb, read_btn_);

    flag_btn_ = gtk_button_new_from_icon_name("non-starred-symbolic");
    gtk_widget_set_tooltip_text(flag_btn_, "Toggle Star / Flag");
    g_signal_connect_swapped(flag_btn_, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->ToggleStarFlag(); }), this);
    adw_header_bar_pack_start(detail_hb, flag_btn_);

    theme_btn_ = gtk_button_new_from_icon_name("weather-clear-night-symbolic");
    gtk_widget_set_tooltip_text(theme_btn_, "Toggle Light / Dark Appearance");
    g_signal_connect_swapped(theme_btn_, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->ToggleDarkTheme(); }), this);
    adw_header_bar_pack_end(detail_hb, theme_btn_);

    adw_toolbar_view_add_top_bar(detail_tv, GTK_WIDGET(detail_hb));

    detail_stack_ = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(detail_stack_), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(GTK_STACK(detail_stack_), 180);

    // -- Page 1: Empty StatusPage --
    empty_status_ = ADW_STATUS_PAGE(adw_status_page_new());
    adw_status_page_set_icon_name(empty_status_, "mail-read-symbolic");
    adw_status_page_set_title(empty_status_, "Select a Message");
    adw_status_page_set_description(empty_status_, "Press Ctrl+N to compose, F5 to sync, or open Preferences to manage accounts.");
    GtkWidget* add_acc_pill = gtk_button_new_with_label("Manage Accounts");
    gtk_widget_add_css_class(add_acc_pill, "pill");
    gtk_widget_add_css_class(add_acc_pill, "suggested-action");
    gtk_widget_set_halign(add_acc_pill, GTK_ALIGN_CENTER);
    g_signal_connect_swapped(add_acc_pill, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->OpenPreferences(); }), this);
    adw_status_page_set_child(empty_status_, add_acc_pill);
    gtk_stack_add_named(GTK_STACK(detail_stack_), GTK_WIDGET(empty_status_), "empty");

    // -- Page 2: Reading View --
    GtkWidget* read_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(read_box, 14);
    gtk_widget_set_margin_end(read_box, 14);
    gtk_widget_set_margin_top(read_box, 8);
    gtk_widget_set_margin_bottom(read_box, 14);

    // Header card
    GtkWidget* header_card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_widget_add_css_class(header_card, "card");
    gtk_widget_add_css_class(header_card, "bm-header-card");

    read_avatar_ = ADW_AVATAR(adw_avatar_new(42, "BurnMail", TRUE));
    gtk_widget_set_valign(GTK_WIDGET(read_avatar_), GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(header_card), GTK_WIDGET(read_avatar_));

    GtkWidget* meta_col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);
    gtk_widget_set_hexpand(meta_col, TRUE);
    read_subject_lbl_ = gtk_label_new("");
    gtk_widget_add_css_class(read_subject_lbl_, "title-3");
    gtk_label_set_xalign(GTK_LABEL(read_subject_lbl_), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(read_subject_lbl_), TRUE);
    gtk_label_set_selectable(GTK_LABEL(read_subject_lbl_), TRUE);
    gtk_box_append(GTK_BOX(meta_col), read_subject_lbl_);

    GtkWidget* sub_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    read_from_lbl_ = gtk_label_new("");
    gtk_widget_add_css_class(read_from_lbl_, "dim-label");
    gtk_label_set_xalign(GTK_LABEL(read_from_lbl_), 0.0f);
    gtk_widget_set_hexpand(read_from_lbl_, TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(read_from_lbl_), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(sub_row), read_from_lbl_);

    read_date_lbl_ = gtk_label_new("");
    gtk_widget_add_css_class(read_date_lbl_, "dim-label");
    gtk_widget_add_css_class(read_date_lbl_, "caption");
    gtk_box_append(GTK_BOX(sub_row), read_date_lbl_);
    gtk_box_append(GTK_BOX(meta_col), sub_row);

    gtk_box_append(GTK_BOX(header_card), meta_col);
    gtk_box_append(GTK_BOX(read_box), header_card);

    // Received Attachments Strip (click pill to Save As & download)
    read_att_scroll_ = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(read_att_scroll_), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_widget_set_visible(read_att_scroll_, FALSE);
    read_att_box_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(read_att_scroll_), read_att_box_);
    gtk_box_append(GTK_BOX(read_box), read_att_scroll_);

    // Inline quick reply revealer
    quick_reply_revealer_ = gtk_revealer_new();
    gtk_revealer_set_transition_type(GTK_REVEALER(quick_reply_revealer_), GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN);
    gtk_revealer_set_transition_duration(GTK_REVEALER(quick_reply_revealer_), 200);

    GtkWidget* qr_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(qr_card, "card");
    gtk_widget_add_css_class(qr_card, "bm-quick-reply-card");

    quick_reply_view_ = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(quick_reply_view_), GTK_WRAP_WORD_CHAR);
    gtk_widget_set_size_request(quick_reply_view_, -1, 84);
    gtk_widget_add_css_class(quick_reply_view_, "bm-compose-editor");
    GtkWidget* qr_scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(qr_scroll), 84);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(qr_scroll), 160);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(qr_scroll), quick_reply_view_);
    gtk_box_append(GTK_BOX(qr_card), qr_scroll);

    GtkWidget* qr_actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* qr_hint = gtk_label_new("Markdown + LaTeX supported · Ctrl+Enter to send");
    gtk_widget_add_css_class(qr_hint, "dim-label");
    gtk_widget_add_css_class(qr_hint, "caption");
    gtk_widget_set_hexpand(qr_hint, TRUE);
    gtk_label_set_xalign(GTK_LABEL(qr_hint), 0.0f);
    gtk_box_append(GTK_BOX(qr_actions), qr_hint);

    GtkWidget* qr_cancel = gtk_button_new_with_label("Cancel");
    g_signal_connect_swapped(qr_cancel, "clicked", G_CALLBACK(+[](GnomeWindow* w) {
        gtk_revealer_set_reveal_child(GTK_REVEALER(w->quick_reply_revealer_), FALSE);
    }), this);
    gtk_box_append(GTK_BOX(qr_actions), qr_cancel);

    GtkWidget* qr_send = gtk_button_new_with_label("Send Reply");
    gtk_widget_add_css_class(qr_send, "suggested-action");
    g_signal_connect_swapped(qr_send, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->SendQuickReply(); }), this);
    gtk_box_append(GTK_BOX(qr_actions), qr_send);

    gtk_box_append(GTK_BOX(qr_card), qr_actions);
    gtk_revealer_set_child(GTK_REVEALER(quick_reply_revealer_), qr_card);
    gtk_box_append(GTK_BOX(read_box), quick_reply_revealer_);

    // Ctrl+Enter key controller on quick reply
    GtkEventController* qr_key = gtk_event_controller_key_new();
    g_signal_connect(qr_key, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, gpointer ud) -> gboolean {
        auto* self = static_cast<GnomeWindow*>(ud);
        if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
            self->SendQuickReply();
            return TRUE;
        }
        if (keyval == GDK_KEY_Escape) {
            gtk_revealer_set_reveal_child(GTK_REVEALER(self->quick_reply_revealer_), FALSE);
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(quick_reply_view_, qr_key);

    // HTML Body card
    read_canvas_ = std::make_unique<GtkHtmlCanvas>();
    read_canvas_->SetLinkCallback([this](const std::string& url) {
        GtkUriLauncher* launcher = gtk_uri_launcher_new(url.c_str());
        gtk_uri_launcher_launch(launcher, GTK_WINDOW(window_), nullptr, nullptr, nullptr);
        g_object_unref(launcher);
    });

    read_scroll_ = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(read_scroll_, TRUE);
    gtk_widget_add_css_class(read_scroll_, "card");
    gtk_widget_add_css_class(read_scroll_, "bm-body-card");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(read_scroll_), GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(read_scroll_), read_canvas_->Widget());
    gtk_box_append(GTK_BOX(read_box), read_scroll_);

    gtk_stack_add_named(GTK_STACK(detail_stack_), read_box, "read");

    // -- Page 3: Compose View --
    GtkWidget* compose_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_set_margin_start(compose_box, 14);
    gtk_widget_set_margin_end(compose_box, 14);
    gtk_widget_set_margin_top(compose_box, 8);
    gtk_widget_set_margin_bottom(compose_box, 14);

    GtkWidget* compose_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget* send_btn = gtk_button_new_with_label("Send");
    gtk_widget_add_css_class(send_btn, "suggested-action");
    g_signal_connect_swapped(send_btn, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->SendComposedMail(); }), this);
    gtk_box_append(GTK_BOX(compose_bar), send_btn);

    GtkWidget* save_draft_btn = gtk_button_new_with_label("Save Draft");
    g_signal_connect_swapped(save_draft_btn, "clicked", G_CALLBACK(+[](GnomeWindow* w) { w->SaveCurrentDraft(); }), this);
    gtk_box_append(GTK_BOX(compose_bar), save_draft_btn);

    GtkWidget* discard_btn = gtk_button_new_with_label("Discard");
    g_signal_connect_swapped(discard_btn, "clicked", G_CALLBACK(+[](GnomeWindow* w) {
        if (!w->active_draft_id_.empty() && w->client_) {
            BurnMail::UiCommon::DeleteLocalDraft(w->client_, w->active_draft_id_);
            w->active_draft_id_.clear();
            if (!w->selected_unified_ && w->selected_folder_id_ == "__LOCAL_DRAFTS__") w->QueryCurrentFolder();
        }
        gtk_stack_set_visible_child_name(GTK_STACK(w->detail_stack_), w->has_current_msg_ ? "read" : "empty");
        w->UpdateActionStates();
    }), this);
    gtk_box_append(GTK_BOX(compose_bar), discard_btn);

    compose_attach_btn_ = gtk_button_new_with_label("Attach");
    gtk_widget_set_tooltip_text(compose_attach_btn_, "Attach files to this message");
    g_signal_connect_swapped(compose_attach_btn_, "clicked", G_CALLBACK(+[](GnomeWindow* w) {
        w->PickComposeAttachments();
    }), this);
    gtk_box_append(GTK_BOX(compose_bar), compose_attach_btn_);

    GtkWidget* spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(compose_bar), spacer);

    compose_md_toggle_ = gtk_button_new_with_label("Format: Markdown");
    gtk_widget_set_tooltip_text(compose_md_toggle_, "Click to switch compose format: Markdown -> Typst -> Plain");
    g_signal_connect(compose_md_toggle_, "clicked", G_CALLBACK(+[](GtkButton* b, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        int next = (static_cast<int>(self->compose_format_) + 1) % 3;
        self->compose_format_ = static_cast<ComposeFormat>(next);
        const char* lbl = (self->compose_format_ == ComposeFormat::Markdown) ? "Format: Markdown"
                        : (self->compose_format_ == ComposeFormat::Typst)    ? "Format: Typst"
                                                                             : "Format: Plain";
        gtk_button_set_label(b, lbl);
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->compose_preview_btn_))) {
            self->RenderComposePreview();
        }
    }), this);
    gtk_box_append(GTK_BOX(compose_bar), compose_md_toggle_);

    GtkWidget* mode_linked = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_add_css_class(mode_linked, "linked");
    compose_write_btn_ = gtk_toggle_button_new_with_label("Write");
    compose_preview_btn_ = gtk_toggle_button_new_with_label("Preview");
    gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(compose_preview_btn_), GTK_TOGGLE_BUTTON(compose_write_btn_));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(compose_write_btn_), TRUE);

    g_signal_connect(compose_write_btn_, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer ud) {
        if (!gtk_toggle_button_get_active(b)) return;
        auto* self = static_cast<GnomeWindow*>(ud);
        gtk_stack_set_visible_child_name(GTK_STACK(self->compose_stack_), "write");
    }), this);
    g_signal_connect(compose_preview_btn_, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer ud) {
        if (!gtk_toggle_button_get_active(b)) return;
        auto* self = static_cast<GnomeWindow*>(ud);
        self->RenderComposePreview();
        gtk_stack_set_visible_child_name(GTK_STACK(self->compose_stack_), "preview");
    }), this);

    gtk_box_append(GTK_BOX(mode_linked), compose_write_btn_);
    gtk_box_append(GTK_BOX(mode_linked), compose_preview_btn_);
    gtk_box_append(GTK_BOX(compose_bar), mode_linked);
    gtk_box_append(GTK_BOX(compose_box), compose_bar);

    // Boxed metadata fields
    GtkWidget* fields_list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(fields_list), GTK_SELECTION_NONE);
    gtk_widget_add_css_class(fields_list, "boxed-list");

    AdwActionRow* from_row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(from_row), "From");
    compose_from_dropdown_ = gtk_drop_down_new_from_strings(nullptr);
    gtk_widget_set_valign(compose_from_dropdown_, GTK_ALIGN_CENTER);
    adw_action_row_add_suffix(from_row, compose_from_dropdown_);
    gtk_list_box_append(GTK_LIST_BOX(fields_list), GTK_WIDGET(from_row));

    compose_to_entry_ = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(compose_to_entry_), "To");
    gtk_list_box_append(GTK_LIST_BOX(fields_list), compose_to_entry_);

    compose_subject_entry_ = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(compose_subject_entry_), "Subject");
    gtk_list_box_append(GTK_LIST_BOX(fields_list), compose_subject_entry_);

    gtk_box_append(GTK_BOX(compose_box), fields_list);

    // Compose Attachments Strip (click pill to remove)
    compose_att_scroll_ = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(compose_att_scroll_), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_widget_set_visible(compose_att_scroll_, FALSE);
    compose_att_box_ = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(compose_att_scroll_), compose_att_box_);
    gtk_box_append(GTK_BOX(compose_box), compose_att_scroll_);

    compose_stack_ = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(compose_stack_), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
    gtk_stack_set_transition_duration(GTK_STACK(compose_stack_), 150);
    gtk_widget_set_vexpand(compose_stack_, TRUE);

    compose_text_view_ = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(compose_text_view_), GTK_WRAP_WORD_CHAR);
    gtk_widget_add_css_class(compose_text_view_, "bm-compose-editor");
    GtkTextBuffer* comp_buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(compose_text_view_));
    gtk_text_buffer_create_tag(comp_buf, "lsp-error", "underline", PANGO_UNDERLINE_ERROR, nullptr);
    gtk_text_buffer_create_tag(comp_buf, "lsp-warn",  "underline", PANGO_UNDERLINE_SINGLE, nullptr);
    g_signal_connect(comp_buf, "changed", G_CALLBACK(+[](GtkTextBuffer*, gpointer ud) {
        static_cast<GnomeWindow*>(ud)->ScheduleComposeLspSync();
    }), this);

    GtkEventController* comp_key = gtk_event_controller_key_new();
    g_signal_connect(comp_key, "key-pressed", G_CALLBACK(+[](GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, gpointer ud) -> gboolean {
        auto* self = static_cast<GnomeWindow*>(ud);
        if ((state & GDK_CONTROL_MASK) && keyval == GDK_KEY_space) {
            self->TriggerComposeCompletion();
            return TRUE;
        }
        if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter)) {
            self->SendComposedMail();
            return TRUE;
        }
        return FALSE;
    }), this);
    gtk_widget_add_controller(compose_text_view_, comp_key);

    GtkWidget* comp_scroll = gtk_scrolled_window_new();
    gtk_widget_add_css_class(comp_scroll, "card");
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(comp_scroll), compose_text_view_);
    gtk_stack_add_named(GTK_STACK(compose_stack_), comp_scroll, "write");

    compose_preview_canvas_ = std::make_unique<GtkHtmlCanvas>();
    compose_preview_scroll_ = gtk_scrolled_window_new();
    gtk_widget_add_css_class(compose_preview_scroll_, "card");
    gtk_widget_add_css_class(compose_preview_scroll_, "bm-body-card");
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(compose_preview_scroll_), compose_preview_canvas_->Widget());
    gtk_stack_add_named(GTK_STACK(compose_stack_), compose_preview_scroll_, "preview");

    gtk_box_append(GTK_BOX(compose_box), compose_stack_);

    compose_lsp_status_ = gtk_label_new("LSP (ready) · Ctrl+Space complete · Ctrl+Enter send");
    gtk_widget_add_css_class(compose_lsp_status_, "dim-label");
    gtk_widget_add_css_class(compose_lsp_status_, "caption");
    gtk_label_set_xalign(GTK_LABEL(compose_lsp_status_), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(compose_lsp_status_), PANGO_ELLIPSIZE_END);
    gtk_box_append(GTK_BOX(compose_box), compose_lsp_status_);

    gtk_stack_add_named(GTK_STACK(detail_stack_), compose_box, "compose");

    adw_toolbar_view_set_content(detail_tv, detail_stack_);

    // ======================== Assemble 3-Pane Split ========================
    GtkWidget* inner_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(inner_paned), GTK_WIDGET(list_tv));
    gtk_paned_set_end_child(GTK_PANED(inner_paned), GTK_WIDGET(detail_tv));
    gtk_paned_set_resize_start_child(GTK_PANED(inner_paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(inner_paned), FALSE);
    gtk_paned_set_position(GTK_PANED(inner_paned), 360);

    GtkWidget* outer_paned = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_paned_set_start_child(GTK_PANED(outer_paned), GTK_WIDGET(sidebar_tv));
    gtk_paned_set_end_child(GTK_PANED(outer_paned), inner_paned);
    gtk_paned_set_resize_start_child(GTK_PANED(outer_paned), FALSE);
    gtk_paned_set_shrink_start_child(GTK_PANED(outer_paned), FALSE);
    gtk_paned_set_position(GTK_PANED(outer_paned), 236);

    adw_toast_overlay_set_child(toast_overlay_, outer_paned);

    // React to dark mode changes for theme icon + plain text re-render
    AdwStyleManager* sm = adw_style_manager_get_default();
    g_signal_connect(sm, "notify::dark", G_CALLBACK(+[](GObject*, GParamSpec*, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        self->UpdateThemeButtonIcon();
        if (self->has_current_msg_ && self->current_is_plain_text_) {
            self->RenderReadHtml(WrapPlainTextAsHtml(self->current_raw_html_, IsDarkActive()), IsDarkActive());
        }
        if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(self->compose_preview_btn_))) {
            self->RenderComposePreview();
        }
    }), this);

    UpdateThemeButtonIcon();
    UpdateActionStates();
}

void GnomeWindow::SetupActions() {
    auto add_action = [this](const char* name, const char* accel, std::function<void(GnomeWindow*)> cb) {
        GSimpleAction* act = g_simple_action_new(name, nullptr);
        auto* fn = new std::function<void(GnomeWindow*)>(std::move(cb));
        g_object_set_data_full(G_OBJECT(act), "cb", fn, [](gpointer p) {
            delete static_cast<std::function<void(GnomeWindow*)>*>(p);
        });
        g_signal_connect(act, "activate", G_CALLBACK(+[](GSimpleAction* a, GVariant*, gpointer ud) {
            auto* f = static_cast<std::function<void(GnomeWindow*)>*>(g_object_get_data(G_OBJECT(a), "cb"));
            if (f && *f) (*f)(static_cast<GnomeWindow*>(ud));
        }), this);
        g_action_map_add_action(G_ACTION_MAP(app_), G_ACTION(act));
        g_object_unref(act);
        if (accel) {
            const char* accels[] = { accel, nullptr };
            std::string full = std::string("app.") + name;
            gtk_application_set_accels_for_action(GTK_APPLICATION(app_), full.c_str(), accels);
        }
    };

    add_action("new-mail", "<Primary>n", [](GnomeWindow* w) { w->OpenCompose(); });
    add_action("sync",     "F5",         [](GnomeWindow* w) { w->TriggerSync(); });
    add_action("search",   "<Primary>f", [](GnomeWindow* w) { w->ToggleSearch(); });
    add_action("reply",    "<Primary>r", [](GnomeWindow* w) { w->ToggleQuickReply(); });
    add_action("quit",     "<Primary>q", [](GnomeWindow* w) { w->QuitApplication(); });
}

void BURNMAIL_CALL GnomeWindow::OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data) {
    BurnMail::UiCommon::PersistRefreshedTokensToVault<SavedAccount>(account_id, new_tokens);
    auto* self = static_cast<GnomeWindow*>(user_data);
    if (!self || !account_id || !new_tokens) return;
    std::string aid = account_id;
    std::string at = (new_tokens->access_token) ? new_tokens->access_token : "";
    std::string rt = (new_tokens->refresh_token) ? new_tokens->refresh_token : "";
    int64_t exp = new_tokens->expires_at_ms;
    self->PostUi([self, aid, at, rt, exp]() {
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

void GnomeWindow::ConfigureAutoRefreshTimer(int minutes, bool persist) {
    auto_refresh_minutes_ = BurnMail::UiCommon::NormalizeAutoRefreshMinutes(minutes);
    if (persist) {
        BurnMail::UiCommon::SaveAutoRefreshMinutes(auto_refresh_minutes_);
    }
    if (auto_refresh_timer_id_ != 0) {
        g_source_remove(auto_refresh_timer_id_);
        auto_refresh_timer_id_ = 0;
    }
    if (!demo_mode_ && auto_refresh_minutes_ > 0) {
        auto_refresh_timer_id_ = g_timeout_add_seconds(
            static_cast<guint>(auto_refresh_minutes_) * 60u,
            [](gpointer ud) -> gboolean {
                auto* self = static_cast<GnomeWindow*>(ud);
                if (!self->demo_mode_ && !self->sync_busy_ && self->client_ && !self->accounts_.empty()) {
                    self->SyncCurrentScope();
                }
                return G_SOURCE_CONTINUE;
            },
            this
        );
    }
}

void GnomeWindow::StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email) {
    if (oauth_in_progress_) {
        ShowToast("Microsoft sign-in is already waiting in your browser");
        return;
    }
    oauth_in_progress_ = true;
    ShowToast("Opening browser for Microsoft (Outlook) sign-in...");
    auto alive = alive_;

    std::thread([this, alive, direct_proxy, hint_email]() {
        auto res = BurnMail::UiCommon::RunOutlookOAuthSignIn<SavedAccount>(direct_proxy, hint_email);
        if (!alive->load(std::memory_order_acquire)) return;
        PostUi([this, res = std::move(res)]() mutable {
            oauth_in_progress_ = false;
            if (!res.ok) {
                ShowToast("Microsoft sign-in failed: " + res.error);
                return;
            }
            SaveAccountToVault(res.account);
            accounts_ = LoadAccountsFromVault();
            ConnectAndSyncAccount(res.account, true);
        });
    }).detach();
}

void GnomeWindow::SyncIdleWatchers() {
    if (demo_mode_) return;
    auto alive = alive_;
    idle_watch_.SetCallback([this, alive](const std::string& account_id, const std::string& folder_id, bm_watch_event_kind_t kind) {
        if (!alive->load(std::memory_order_acquire)) return;
        if (kind == BM_WATCH_NEW_MAIL || kind == BM_WATCH_FLAGS_CHANGED) {
            PostUi([this, alive, account_id, folder_id, kind]() {
                if (!alive->load(std::memory_order_acquire) || demo_mode_) return;
                if (kind == BM_WATCH_NEW_MAIL) {
                    std::string who = account_id;
                    for (const auto& a : accounts_) {
                        if (a.account_id == account_id) { who = a.email; break; }
                    }
                    dbus_tray_.ShowNotification("New Mail in BurnMail", who + " (" + folder_id + ")");
                }
                if (sync_busy_ || !client_) return;
                SyncCurrentScope();
            });
        }
    });
    std::vector<std::string> ids;
    ids.reserve(accounts_.size());
    for (const auto& a : accounts_) ids.push_back(a.account_id);
    idle_watch_.SyncAccounts(client_, ids);
}

void GnomeWindow::InitClient() {
    bm_client_options_t opts{};
    opts.struct_size = sizeof(opts);
    auto db = DbPath().string();
    opts.db_path = db.c_str();
    opts.proxy.mode = BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &GnomeWindow::OnTokenRefreshedStatic;
    opts.user_data = this;

    bm_error_t* err = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        if (err) {
            ShowToast(std::string("Core init error: ") + (err->message ? err->message : ""));
            bm_error_free(err);
        }
    }
}

void GnomeWindow::LoadSavedAccounts() {
    accounts_ = LoadAccountsFromVault();
    folders_.clear();

    FolderItem unified;
    unified.is_unified = true;
    unified.folder_id = "INBOX";
    unified.display_name = "All Inboxes";
    unified.role = BM_FOLDER_INBOX;
    folders_.push_back(unified);

    FolderItem drafts;
    drafts.is_unified = false;
    drafts.account_id = "";
    drafts.folder_id = "__LOCAL_DRAFTS__";
    drafts.display_name = "Local Drafts";
    drafts.role = BM_FOLDER_DRAFTS;
    folders_.push_back(drafts);

    for (const auto& acc : accounts_) {
        FolderItem inbox;
        inbox.account_id = acc.account_id;
        inbox.folder_id = "INBOX";
        inbox.display_name = "Inbox";
        inbox.role = BM_FOLDER_INBOX;
        folders_.push_back(inbox);
    }

    RebuildSidebar();
    QueryCurrentFolder();

    for (const auto& acc : accounts_) {
        ConnectAndSyncAccount(acc, false);
    }
}

void GnomeWindow::LoadDemoData() {
    SavedAccount a1;
    a1.account_id = "acc-demo-1";
    a1.email = "marser@lincube.top";
    a1.display_name = "MARSER";
    a1.imap_host = "imap.feishu.cn";
    a1.smtp_host = "smtp.feishu.cn";
    accounts_.push_back(a1);

    folders_.clear();
    folders_.push_back({ "", "INBOX", "All Inboxes", BM_FOLDER_INBOX, 2, true });
    folders_.push_back({ a1.account_id, "INBOX", "Inbox", BM_FOLDER_INBOX, 2, false });
    folders_.push_back({ a1.account_id, "Sent", "Sent", BM_FOLDER_SENT, 0, false });
    folders_.push_back({ a1.account_id, "Drafts", "Drafts", BM_FOLDER_DRAFTS, 0, false });
    folders_.push_back({ a1.account_id, "Archive", "Archive", BM_FOLDER_ARCHIVE, 0, false });
    folders_.push_back({ a1.account_id, "Trash", "Trash", BM_FOLDER_TRASH, 0, false });

    int64_t now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();

    // Compile a rich GFM + LaTeX Markdown email using burnmail_core + 2x HiDPI PNG math!
    const char* sample_md = R"MD(## BurnMail for GNOME（GTK 4 + libadwaita）

Hi 虾酱！「汉字与全角标点：，。！？（测试）」现在与 Latin 字体严格共享同一基线，公式直接渲染为 2x HiDPI 透明 PNG 内嵌图（`cid:math-*@burnmail`）。

> [!TIP]
> 发信时公式 PNG 也会随 `multipart/related` 内嵌发送，Gmail / 飞书 / Apple Mail 原生可见！

| Layer | Implementation | Notes |
| :--- | :--- | :--- |
| UI Shell | `AdwToolbarView` + `AdwHeaderBar` | GNOME HIG 3-pane |
| HTML & Math | `litehtml` + 2x HiDPI PNG | Cairo + Pango |

### Math & Code Support

行内欧拉公式：$e^{i\pi} + 1 = 0$，块级分数、根号与级数：

$$-\frac{2}{4} = -\frac{1}{2}, \quad \sqrt{a^2 + b^2}, \quad \sum_{k=1}^{\infty} \frac{1}{k^2} = \frac{\pi^2}{6}$$

```cpp
bm_html_doc_create(html, nullptr, &host, &doc, &err);
```
)MD";

    std::string compiled_html;
    std::unordered_map<std::string, std::vector<uint8_t>> compiled_assets;
    MathRenderConfig math_cfg{ IsDarkActive(), 15.0f };
    bm_markdown_options_t md_opts{};
    md_opts.struct_size    = sizeof(md_opts);
    md_opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS | (IsDarkActive() ? BM_MD_DARK_THEME : 0);
    md_opts.math_renderer  = &RenderLatexToPng;
    md_opts.math_user_data = &math_cfg;
    bm_compiled_markdown_t* md_res = nullptr;
    bm_error_t* md_err = nullptr;
    if (bm_markdown_compile(sample_md, std::char_traits<char>::length(sample_md), &md_opts, &md_res, &md_err) == BM_OK && md_res) {
        if (md_res->html) compiled_html = md_res->html;
        for (size_t i = 0; i < md_res->inline_asset_count; ++i) {
            const auto& a = md_res->inline_assets[i];
            if (a.content_id && a.data && a.data_len > 0) {
                compiled_assets[a.content_id] = std::vector<uint8_t>(a.data, a.data + a.data_len);
            }
        }
        bm_compiled_markdown_free(md_res);
    }
    bm_error_free(md_err);

    MessageItem m1;
    m1.account_id = a1.account_id;
    m1.folder_id = "INBOX";
    m1.uid = "101";
    m1.from_name = "MARSER";
    m1.from_email = "marser@lincube.top";
    m1.subject = "Welcome to BurnMail for GNOME (GTK 4 + libadwaita)";
    m1.snippet = "BurnMail now runs natively on GTK 4 + libadwaita with litehtml -> Cairo/Pango rendering...";
    m1.date_ms = now_ms - 180 * 1000;
    m1.flags = BM_FLAG_FLAGGED; // Unread + Flagged
    m1.demo_html = compiled_html;
    m1.demo_assets = std::move(compiled_assets);

    MessageItem m2;
    m2.account_id = a1.account_id;
    m2.folder_id = "INBOX";
    m2.uid = "102";
    m2.from_name = "Lincube Engineering";
    m2.from_email = "dev@lincube.top";
    m2.subject = "Re: Cross-platform xmake monorepo & musl core";
    m2.snippet = "Pure xmake build succeeded on Arch Linux with zero CMake wrappers and shared C11 ABI.";
    m2.date_ms = now_ms - 3600 * 1000 * 3;
    m2.flags = BM_FLAG_NONE; // Unread
    m2.demo_html = WrapPlainTextAsHtml(
        "Pure xmake build succeeded on Arch Linux!\n\n"
        "- burnmail_core supports both glibc and --linux_musl=y static/portable builds.\n"
        "- ui_linux_gnome links native libadwaita-1 + gtk4 via pkgconfig::.\n"
        "- Shared XDG account vault at ~/.config/burnmail/accounts.tsv.",
        false);

    MessageItem m3;
    m3.account_id = a1.account_id;
    m3.folder_id = "INBOX";
    m3.uid = "103";
    m3.from_name = "Lark Mail";
    m3.from_email = "noreply@feishu.cn";
    m3.subject = "Security notice: IMAP/SMTP client connected";
    m3.snippet = "A new IMAP client signed in using your dedicated app password over implicit TLS.";
    m3.date_ms = now_ms - 86400 * 1000 * 2;
    m3.flags = BM_FLAG_SEEN;
    m3.demo_html = WrapPlainTextAsHtml("A new IMAP client signed in over implicit TLS (port 993).", false);

    messages_ = { m1, m2, m3 };
    RebuildSidebar();
    RebuildMessageList();

    // Select first message automatically in demo mode
    if (GtkListBoxRow* first = gtk_list_box_get_row_at_index(GTK_LIST_BOX(msg_list_), 0)) {
        gtk_list_box_select_row(GTK_LIST_BOX(msg_list_), first);
    }
}

void GnomeWindow::RebuildSidebar() {
    rebuilding_ui_ = true;
    ClearListBox(sidebar_list_);

    std::string last_acc;
    GtkListBoxRow* to_select = nullptr;

    for (size_t i = 0; i < folders_.size(); ++i) {
        const auto& f = folders_[i];

        if (!f.is_unified && f.account_id != last_acc) {
            last_acc = f.account_id;
            std::string acc_label = f.account_id;
            for (const auto& a : accounts_) {
                if (a.account_id == f.account_id) { acc_label = a.email; break; }
            }
            GtkWidget* sec_row = gtk_list_box_row_new();
            gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(sec_row), FALSE);
            gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(sec_row), FALSE);
            GtkWidget* lbl = gtk_label_new(acc_label.c_str());
            gtk_widget_add_css_class(lbl, "bm-sidebar-section");
            gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
            gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
            gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(sec_row), lbl);
            gtk_list_box_append(GTK_LIST_BOX(sidebar_list_), sec_row);
        }

        GtkWidget* row = gtk_list_box_row_new();
        g_object_set_data(G_OBJECT(row), "folder-idx", GINT_TO_POINTER(static_cast<int>(i) + 1));

        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_widget_set_margin_top(box, 6);
        gtk_widget_set_margin_bottom(box, 6);
        gtk_widget_set_margin_start(box, 6);
        gtk_widget_set_margin_end(box, 6);

        const char* icon_name = f.is_unified ? "mail-unread-symbolic" : IconForRole(f.role);
        GtkWidget* icon = gtk_image_new_from_icon_name(icon_name);
        gtk_box_append(GTK_BOX(box), icon);

        GtkWidget* name_lbl = gtk_label_new(f.display_name.c_str());
        gtk_label_set_xalign(GTK_LABEL(name_lbl), 0.0f);
        gtk_widget_set_hexpand(name_lbl, TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(name_lbl), PANGO_ELLIPSIZE_END);
        if (f.is_unified) gtk_widget_add_css_class(name_lbl, "heading");
        gtk_box_append(GTK_BOX(box), name_lbl);

        if (f.unread_count > 0) {
            GtkWidget* badge = gtk_label_new(std::to_string(f.unread_count).c_str());
            gtk_widget_add_css_class(badge, "bm-count-pill");
            gtk_box_append(GTK_BOX(box), badge);
        }

        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);
        gtk_list_box_append(GTK_LIST_BOX(sidebar_list_), row);

        bool match = (f.is_unified && selected_unified_) ||
                     (!f.is_unified && !selected_unified_ &&
                      f.account_id == selected_account_id_ && f.folder_id == selected_folder_id_);
        if (match) to_select = GTK_LIST_BOX_ROW(row);
    }

    if (to_select) gtk_list_box_select_row(GTK_LIST_BOX(sidebar_list_), to_select);
    rebuilding_ui_ = false;
    SyncIdleWatchers();
}

void GnomeWindow::QueryCurrentFolder() {
    if (demo_mode_) {
        RebuildMessageList();
        return;
    }
    messages_.clear();
    if (!client_) {
        RebuildMessageList();
        return;
    }

    if (!selected_unified_ && selected_folder_id_ == "__LOCAL_DRAFTS__") {
        local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
        messages_.clear();
        for (const auto& d : local_drafts_) {
            MessageItem item;
            item.account_id = d.account_id;
            item.folder_id  = "__LOCAL_DRAFTS__";
            item.uid        = d.draft_id;
            item.from_name  = d.to.empty() ? "(No recipient)" : ("To: " + d.to);
            item.from_email = d.format;
            item.subject    = d.subject.empty() ? "(No Subject)" : d.subject;
            item.snippet    = d.body;
            item.date_ms    = d.updated_ms;
            item.flags      = BM_FLAG_SEEN | BM_FLAG_DRAFT;
            messages_.push_back(std::move(item));
        }
        RebuildMessageList();
        return;
    }

    bm_message_summary_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = BM_OK;
    if (selected_unified_) {
        st = bm_query_unified_messages(client_, BM_FOLDER_INBOX, nullptr, 0, 200, &list, &err);
    } else {
        st = bm_query_messages(client_, selected_account_id_.c_str(), selected_folder_id_.c_str(),
                               nullptr, 0, 200, &list, &err);
    }
    bm_error_free(err);

    if (st == BM_OK && list) {
        messages_.reserve(list->count);
        for (size_t i = 0; i < list->count; ++i) {
            const auto& m = list->items[i];
            MessageItem item;
            item.account_id = m.account_id ? m.account_id : selected_account_id_;
            item.folder_id  = m.folder_id ? m.folder_id : selected_folder_id_;
            item.uid        = m.message_uid ? m.message_uid : "";
            item.message_id = m.message_id ? m.message_id : "";
            item.from_name  = (m.from.display_name && m.from.display_name[0]) ? m.from.display_name
                              : (m.from.email ? m.from.email : "Unknown");
            item.from_email = m.from.email ? m.from.email : "";
            item.subject    = (m.subject && m.subject[0]) ? m.subject : "(No Subject)";
            item.snippet    = m.snippet ? m.snippet : "";
            item.date_ms    = m.date_ms;
            item.flags      = m.flags;
            messages_.push_back(std::move(item));
        }
        bm_message_summary_list_free(list);
    }
    RebuildMessageList();
}

void GnomeWindow::RebuildMessageList() {
    rebuilding_ui_ = true;
    ClearListBox(msg_list_);
    filtered_messages_.clear();

    std::string q = LowercaseAscii(search_query_);
    for (const auto& m : messages_) {
        if (filter_mode_ == FilterMode::Unread && (m.flags & BM_FLAG_SEEN)) continue;
        if (filter_mode_ == FilterMode::Flagged && !(m.flags & BM_FLAG_FLAGGED)) continue;
        if (!q.empty()) {
            std::string hay = LowercaseAscii(m.subject + " " + m.from_name + " " + m.from_email + " " + m.snippet);
            if (hay.find(q) == std::string::npos) continue;
        }
        filtered_messages_.push_back(m);
    }

    adw_window_title_set_title(list_title_, selected_folder_name_.c_str());
    if (!sync_busy_) {
        std::string sub = std::to_string(filtered_messages_.size()) +
                          (filtered_messages_.size() == 1 ? " message" : " messages");
        adw_window_title_set_subtitle(list_title_, sub.c_str());
    }

    GtkListBoxRow* to_select = nullptr;
    for (size_t i = 0; i < filtered_messages_.size(); ++i) {
        const auto& m = filtered_messages_[i];
        bool unread  = !(m.flags & BM_FLAG_SEEN);
        bool flagged = (m.flags & BM_FLAG_FLAGGED) != 0;

        GtkWidget* row = gtk_list_box_row_new();
        g_object_set_data(G_OBJECT(row), "msg-idx", GINT_TO_POINTER(static_cast<int>(i) + 1));

        GtkWidget* vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 3);

        // Top line: unread dot + sender + star + date
        GtkWidget* top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        if (unread) {
            GtkWidget* dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
            gtk_widget_add_css_class(dot, "bm-unread-dot");
            gtk_widget_set_valign(dot, GTK_ALIGN_CENTER);
            gtk_box_append(GTK_BOX(top), dot);
        }

        GtkWidget* sender = gtk_label_new(m.from_name.c_str());
        gtk_label_set_xalign(GTK_LABEL(sender), 0.0f);
        gtk_widget_set_hexpand(sender, TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(sender), PANGO_ELLIPSIZE_END);
        if (unread) gtk_widget_add_css_class(sender, "heading");
        gtk_box_append(GTK_BOX(top), sender);

        if (flagged) {
            GtkWidget* star = gtk_image_new_from_icon_name("starred-symbolic");
            gtk_image_set_pixel_size(GTK_IMAGE(star), 13);
            gtk_widget_add_css_class(star, "bm-star-active");
            gtk_box_append(GTK_BOX(top), star);
        }

        GtkWidget* date_lbl = gtk_label_new(FormatShortDate(m.date_ms).c_str());
        gtk_widget_add_css_class(date_lbl, "dim-label");
        gtk_widget_add_css_class(date_lbl, "caption");
        gtk_box_append(GTK_BOX(top), date_lbl);
        gtk_box_append(GTK_BOX(vbox), top);

        // Subject
        GtkWidget* subj = gtk_label_new(m.subject.c_str());
        gtk_label_set_xalign(GTK_LABEL(subj), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(subj), PANGO_ELLIPSIZE_END);
        if (unread) gtk_widget_add_css_class(subj, "heading");
        gtk_box_append(GTK_BOX(vbox), subj);

        // Snippet + optional multi-account badge
        GtkWidget* bottom = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        GtkWidget* snip = gtk_label_new(m.snippet.c_str());
        gtk_widget_add_css_class(snip, "dim-label");
        gtk_widget_add_css_class(snip, "caption");
        gtk_label_set_xalign(GTK_LABEL(snip), 0.0f);
        gtk_widget_set_hexpand(snip, TRUE);
        gtk_label_set_ellipsize(GTK_LABEL(snip), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(bottom), snip);

        if (selected_unified_ && accounts_.size() > 1) {
            std::string acc_email = m.account_id;
            for (const auto& a : accounts_) {
                if (a.account_id == m.account_id) { acc_email = a.email; break; }
            }
            GtkWidget* tag = gtk_label_new(acc_email.c_str());
            gtk_widget_add_css_class(tag, "bm-account-tag");
            gtk_box_append(GTK_BOX(bottom), tag);
        }
        gtk_box_append(GTK_BOX(vbox), bottom);

        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), vbox);
        gtk_list_box_append(GTK_LIST_BOX(msg_list_), row);

        if (has_current_msg_ && m.uid == current_msg_.uid && m.account_id == current_msg_.account_id) {
            to_select = GTK_LIST_BOX_ROW(row);
        }
    }

    if (to_select) gtk_list_box_select_row(GTK_LIST_BOX(msg_list_), to_select);
    rebuilding_ui_ = false;
}

void GnomeWindow::ShowMessage(const MessageItem& msg) {
    has_current_msg_ = true;
    current_msg_ = msg;

    adw_avatar_set_text(read_avatar_, msg.from_name.c_str());
    gtk_label_set_text(GTK_LABEL(read_subject_lbl_), msg.subject.c_str());
    std::string from_str = msg.from_name;
    if (!msg.from_email.empty() && msg.from_email != msg.from_name) {
        from_str += " <" + msg.from_email + ">";
    }
    gtk_label_set_text(GTK_LABEL(read_from_lbl_), from_str.c_str());
    gtk_label_set_text(GTK_LABEL(read_date_lbl_), FormatFullDate(msg.date_ms).c_str());
    gtk_revealer_set_reveal_child(GTK_REVEALER(quick_reply_revealer_), FALSE);
    gtk_stack_set_visible_child_name(GTK_STACK(detail_stack_), "read");
    UpdateActionStates();

    if (demo_mode_) {
        current_is_plain_text_ = false;
        current_raw_html_ = msg.demo_html;
        read_canvas_->SetInlineAssets(msg.demo_assets);
        RenderReadHtml(msg.demo_html, IsDarkActive());
        return;
    }

    read_canvas_->ClearInlineAssets();
    active_attachments_.clear();
    RebuildReadAttachmentsUi();

    RenderReadHtml(WrapPlainTextAsHtml("Loading message...", IsDarkActive()), IsDarkActive());

    std::string acc_id = msg.account_id;
    std::string folder_id = msg.folder_id;
    std::string uid = msg.uid;
    bm_client_t* cli = client_;

    std::thread([this, cli, acc_id, folder_id, uid]() {
        if (!cli) return;
        bm_message_detail_t* detail = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_fetch_message(cli, acc_id.c_str(), folder_id.c_str(), uid.c_str(), nullptr, &detail, &err);
        std::string html;
        bool is_plain = false;
        std::vector<std::pair<std::string, std::string>> inline_parts;
        std::vector<BurnMail::UiCommon::AttachmentItem> visible_atts;
        if (st == BM_OK && detail) {
            if (detail->body_html && detail->body_html[0]) {
                html = detail->body_html;
                is_plain = false;
            } else if (detail->body_plain && detail->body_plain[0]) {
                html = detail->body_plain;
                is_plain = true;
            } else {
                html = "(Empty message)";
                is_plain = true;
            }
            for (size_t i = 0; i < detail->attachment_count; ++i) {
                const auto& att = detail->attachments[i];
                if (att.part_id && att.part_id[0] && att.content_id && att.content_id[0]) {
                    inline_parts.emplace_back(att.part_id, att.content_id);
                }
            }
            visible_atts = BurnMail::UiCommon::ExtractVisibleAttachments(detail);
            bm_message_detail_free(detail);
        } else {
            html = std::string("Failed to load message: ") + (err && err->message ? err->message : "unknown error");
            is_plain = true;
        }
        bm_error_free(err);

        std::unordered_map<std::string, std::vector<uint8_t>> assets;
        if (!inline_parts.empty()) {
            assets = BurnMail::UiCommon::FetchInlineCidAttachments(cli, acc_id, folder_id, uid, inline_parts);
        }

        PostUi([this, acc_id, uid, html = std::move(html), is_plain, assets = std::move(assets), visible_atts = std::move(visible_atts)]() mutable {
            if (!has_current_msg_ || current_msg_.uid != uid || current_msg_.account_id != acc_id) return;
            current_is_plain_text_ = is_plain;
            current_raw_html_ = html;
            active_attachments_ = std::move(visible_atts);
            RebuildReadAttachmentsUi();
            if (!assets.empty()) {
                read_canvas_->SetInlineAssets(std::move(assets));
            }
            if (is_plain) {
                RenderReadHtml(WrapPlainTextAsHtml(html, IsDarkActive()), IsDarkActive());
            } else {
                RenderReadHtml(html, false);
            }
        });
    }).detach();
}

void GnomeWindow::RenderReadHtml(const std::string& html, bool dark_surface) {
    read_canvas_->SetDarkBackground(dark_surface);
    int w = gtk_widget_get_width(read_scroll_);
    float vw = w > 240 ? static_cast<float>(w - 20) : 640.0f;
    read_canvas_->LoadHtml(html, vw);
}

void GnomeWindow::RebuildReadAttachmentsUi() {
    if (!read_att_scroll_ || !read_att_box_) return;
    while (GtkWidget* ch = gtk_widget_get_first_child(read_att_box_)) {
        gtk_box_remove(GTK_BOX(read_att_box_), ch);
    }
    if (active_attachments_.empty()) {
        gtk_widget_set_visible(read_att_scroll_, FALSE);
        return;
    }
    for (const auto& att : active_attachments_) {
        std::string lbl = att.filename + " (" + BurnMail::UiCommon::FormatByteSize(att.size_bytes) + ")";
        GtkWidget* btn = gtk_button_new_with_label(lbl.c_str());
        gtk_widget_add_css_class(btn, "pill");
        gtk_widget_set_tooltip_text(btn, "Click to download and save attachment");
        struct ReadAttClickCtx {
            GnomeWindow* self;
            BurnMail::UiCommon::AttachmentItem att;
        };
        auto* payload = new ReadAttClickCtx{ this, att };
        g_signal_connect_data(
            btn, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer ud) {
                auto* p = static_cast<ReadAttClickCtx*>(ud);
                p->self->DownloadAndSaveAttachment(p->att);
            }),
            payload,
            +[](gpointer ud, GClosure*) {
                delete static_cast<ReadAttClickCtx*>(ud);
            },
            static_cast<GConnectFlags>(0)
        );
        gtk_box_append(GTK_BOX(read_att_box_), btn);
    }
    gtk_widget_set_visible(read_att_scroll_, TRUE);
}

void GnomeWindow::DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att) {
    if (!client_ || !has_current_msg_) return;
    struct SaveCtx {
        GnomeWindow* self;
        std::shared_ptr<std::atomic<bool>> alive;
        MessageItem msg;
        BurnMail::UiCommon::AttachmentItem att;
    };
    auto* ctx = new SaveCtx{ this, alive_, current_msg_, att };
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Save Attachment As");
    std::string suggested = BurnMail::UiCommon::SanitizeAttachmentFilename(att.filename);
    gtk_file_dialog_set_initial_name(dlg, suggested.c_str());
    gtk_file_dialog_save(
        dlg, GTK_WINDOW(window_), nullptr,
        +[](GObject* src, GAsyncResult* res, gpointer ud) {
            std::unique_ptr<SaveCtx> c(static_cast<SaveCtx*>(ud));
            GError* gerr = nullptr;
            GFile* file = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, &gerr);
            g_clear_error(&gerr);
            if (!file) return;
            char* path_c = g_file_get_path(file);
            std::string dest = path_c ? path_c : "";
            g_free(path_c);
            g_object_unref(file);
            if (dest.empty() || !c->alive->load(std::memory_order_acquire)) return;

            GnomeWindow* self = c->self;
            bm_client_t* cli = self->client_;
            if (!cli) return;
            self->ShowToast("Downloading " + c->att.filename + "...");
            auto alive = c->alive;
            MessageItem msg = std::move(c->msg);
            BurnMail::UiCommon::AttachmentItem att_item = std::move(c->att);

            std::thread([self, alive, cli, msg = std::move(msg), att_item = std::move(att_item), dest = std::move(dest)]() {
                uint8_t* bytes = nullptr;
                size_t len = 0;
                bm_error_t* err = nullptr;
                bm_status_t st = bm_fetch_attachment(cli, msg.account_id.c_str(), msg.folder_id.c_str(),
                                                     msg.uid.c_str(), att_item.part_id.c_str(), nullptr, &bytes, &len, &err);
                std::string err_msg;
                bool ok = false;
                if (st == BM_OK) {
                    ok = BurnMail::UiCommon::WriteBytesToFile(dest, bytes, len, err_msg);
                } else {
                    err_msg = (err && err->message) ? err->message : "Failed to download attachment.";
                }
                bm_bytes_free(bytes);
                bm_error_free(err);
                if (!alive->load(std::memory_order_acquire)) return;
                self->PostUi([self, ok, filename = att_item.filename, err_msg]() {
                    if (ok) self->ShowToast("Saved attachment: " + filename);
                    else    self->ShowToast("Download failed: " + err_msg);
                });
            }).detach();
        },
        ctx
    );
    g_object_unref(dlg);
}

void GnomeWindow::PickComposeAttachments() {
    struct PickCtx {
        GnomeWindow* self;
        std::shared_ptr<std::atomic<bool>> alive;
    };
    auto* ctx = new PickCtx{ this, alive_ };
    GtkFileDialog* dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "Attach Files");
    gtk_file_dialog_open_multiple(
        dlg, GTK_WINDOW(window_), nullptr,
        +[](GObject* src, GAsyncResult* res, gpointer ud) {
            std::unique_ptr<PickCtx> c(static_cast<PickCtx*>(ud));
            GError* gerr = nullptr;
            GListModel* files = gtk_file_dialog_open_multiple_finish(GTK_FILE_DIALOG(src), res, &gerr);
            g_clear_error(&gerr);
            if (!files) return;
            if (!c->alive->load(std::memory_order_acquire)) {
                g_object_unref(files);
                return;
            }
            guint n = g_list_model_get_n_items(files);
            std::string last_err;
            int added = 0;
            for (guint i = 0; i < n; ++i) {
                GFile* f = G_FILE(g_list_model_get_item(files, i));
                if (!f) continue;
                char* path_c = g_file_get_path(f);
                if (path_c) {
                    BurnMail::UiCommon::DraftAttachment da;
                    if (BurnMail::UiCommon::ReadFileToDraftAttachment(path_c, da, last_err)) {
                        c->self->compose_attachments_.push_back(std::move(da));
                        ++added;
                    }
                    g_free(path_c);
                }
                g_object_unref(f);
            }
            g_object_unref(files);
            if (added > 0) c->self->RebuildComposeAttachmentsUi();
            if (!last_err.empty()) c->self->ShowToast("Attachment warning: " + last_err);
        },
        ctx
    );
    g_object_unref(dlg);
}

void GnomeWindow::RebuildComposeAttachmentsUi() {
    if (!compose_att_scroll_ || !compose_att_box_) return;
    while (GtkWidget* ch = gtk_widget_get_first_child(compose_att_box_)) {
        gtk_box_remove(GTK_BOX(compose_att_box_), ch);
    }
    if (compose_attach_btn_) {
        std::string lbl = compose_attachments_.empty()
            ? "Attach"
            : ("Attach (" + std::to_string(compose_attachments_.size()) + ")");
        gtk_button_set_label(GTK_BUTTON(compose_attach_btn_), lbl.c_str());
    }
    if (compose_attachments_.empty()) {
        gtk_widget_set_visible(compose_att_scroll_, FALSE);
        return;
    }
    for (size_t i = 0; i < compose_attachments_.size(); ++i) {
        const auto& att = compose_attachments_[i];
        std::string lbl = att.filename + " (" + BurnMail::UiCommon::FormatByteSize(att.bytes.size()) + ")  ×";
        GtkWidget* btn = gtk_button_new_with_label(lbl.c_str());
        gtk_widget_add_css_class(btn, "pill");
        gtk_widget_set_tooltip_text(btn, "Click to remove attachment");
        struct CompAttClickCtx {
            GnomeWindow* self;
            size_t idx;
        };
        auto* payload = new CompAttClickCtx{ this, i };
        g_signal_connect_data(
            btn, "clicked",
            G_CALLBACK(+[](GtkButton*, gpointer ud) {
                auto* p = static_cast<CompAttClickCtx*>(ud);
                if (p->idx < p->self->compose_attachments_.size()) {
                    p->self->compose_attachments_.erase(
                        p->self->compose_attachments_.begin() + static_cast<ptrdiff_t>(p->idx));
                    p->self->RebuildComposeAttachmentsUi();
                }
            }),
            payload,
            +[](gpointer ud, GClosure*) {
                delete static_cast<CompAttClickCtx*>(ud);
            },
            static_cast<GConnectFlags>(0)
        );
        gtk_box_append(GTK_BOX(compose_att_box_), btn);
    }
    gtk_widget_set_visible(compose_att_scroll_, TRUE);
}

void GnomeWindow::RenderComposePreview() {
    std::string src = GetTextViewString(compose_text_view_);
    bool dark = IsDarkActive();

    int w = gtk_widget_get_width(compose_preview_scroll_);
    float vw = w > 240 ? static_cast<float>(w - 20) : 640.0f;

    if (compose_format_ == ComposeFormat::Plain) {
        compose_preview_canvas_->ClearInlineAssets();
        compose_preview_canvas_->SetDarkBackground(dark);
        compose_preview_canvas_->LoadHtml(WrapPlainTextAsHtml(src, dark), vw);
        return;
    }

    bm_compiled_markdown_t* res = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = BM_ERR_INTERNAL;

    if (compose_format_ == ComposeFormat::Typst) {
        bm_typst_options_t topts{};
        topts.struct_size = sizeof(topts);
        topts.flags       = BM_TYPST_DEFAULT | (dark ? BM_TYPST_DARK_THEME : 0);
        st = bm_typst_compile(src.c_str(), src.size(), &topts, &res, &err);
    } else {
        MathRenderConfig math_cfg{ dark, 15.0f };
        bm_markdown_options_t opts{};
        opts.struct_size    = sizeof(opts);
        opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS | (dark ? BM_MD_DARK_THEME : 0);
        opts.math_renderer  = &RenderLatexToPng;
        opts.math_user_data = &math_cfg;
        st = bm_markdown_compile(src.c_str(), src.size(), &opts, &res, &err);
    }

    if (st == BM_OK && res && res->html) {
        std::unordered_map<std::string, std::vector<uint8_t>> assets;
        for (size_t i = 0; i < res->inline_asset_count; ++i) {
            const auto& a = res->inline_assets[i];
            if (a.content_id && a.data && a.data_len > 0) {
                assets[a.content_id] = std::vector<uint8_t>(a.data, a.data + a.data_len);
            }
        }
        compose_preview_canvas_->SetInlineAssets(std::move(assets));
        compose_preview_canvas_->SetDarkBackground(dark);
        compose_preview_canvas_->LoadHtml(res->html, vw);
        bm_compiled_markdown_free(res);
    } else {
        std::string fallback = (err && err->message) ? std::string(err->message) : src;
        compose_preview_canvas_->ClearInlineAssets();
        compose_preview_canvas_->SetDarkBackground(dark);
        compose_preview_canvas_->LoadHtml(WrapPlainTextAsHtml(fallback, dark), vw);
    }
    bm_error_free(err);
}

void GnomeWindow::ScheduleComposeLspSync() {
    if (compose_format_ == ComposeFormat::Plain) {
        if (compose_lsp_status_) gtk_label_set_text(GTK_LABEL(compose_lsp_status_), "Plain text mode · Ctrl+Enter send");
        return;
    }
    if (lsp_debounce_id_ != 0) {
        g_source_remove(lsp_debounce_id_);
        lsp_debounce_id_ = 0;
    }
    lsp_debounce_id_ = g_timeout_add(300, [](gpointer ud) -> gboolean {
        auto* self = static_cast<GnomeWindow*>(ud);
        self->lsp_debounce_id_ = 0;
        std::string lang = (self->compose_format_ == ComposeFormat::Typst) ? "typst" : "markdown";
        std::string text = GetTextViewString(self->compose_text_view_);
        uint64_t seq = self->lsp_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;
        auto alive = self->alive_;
        std::thread([self, alive, lang, text, seq]() {
            if (!alive->load(std::memory_order_acquire)) return;
            auto snap = self->lsp_.SyncAndDiagnose(lang, text);
            self->PostUi([self, seq, snap = std::move(snap)]() {
                if (self->lsp_seq_.load(std::memory_order_acquire) != seq) return;
                if (self->compose_lsp_status_) {
                    auto line = BurnMail::UiCommon::EditorLspController::FormatStatusLine(snap);
                    gtk_label_set_text(GTK_LABEL(self->compose_lsp_status_), line.c_str());
                }
                GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->compose_text_view_));
                GtkTextIter s, e;
                gtk_text_buffer_get_bounds(buf, &s, &e);
                gtk_text_buffer_remove_tag_by_name(buf, "lsp-error", &s, &e);
                gtk_text_buffer_remove_tag_by_name(buf, "lsp-warn",  &s, &e);
                for (const auto& d : snap.diagnostics) {
                    GtkTextIter ds, de;
                    if (!gtk_text_buffer_get_iter_at_line_offset(buf, &ds, std::max(0, d.start_line), std::max(0, d.start_col))) continue;
                    if (!gtk_text_buffer_get_iter_at_line_offset(buf, &de, std::max(0, d.end_line), std::max(0, d.end_col))) {
                        de = ds;
                        gtk_text_iter_forward_to_line_end(&de);
                    }
                    if (gtk_text_iter_equal(&ds, &de)) gtk_text_iter_forward_char(&de);
                    gtk_text_buffer_apply_tag_by_name(buf, d.severity == 1 ? "lsp-error" : "lsp-warn", &ds, &de);
                }
            });
        }).detach();
        return G_SOURCE_REMOVE;
    }, this);
}

void GnomeWindow::TriggerComposeCompletion() {
    if (compose_format_ == ComposeFormat::Plain) return;
    GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(compose_text_view_));
    GtkTextMark* ins_mark = gtk_text_buffer_get_insert(buf);
    GtkTextIter cur_it, start_it;
    gtk_text_buffer_get_iter_at_mark(buf, &cur_it, ins_mark);
    gtk_text_buffer_get_start_iter(buf, &start_it);
    char* before_c = gtk_text_buffer_get_text(buf, &start_it, &cur_it, FALSE);
    size_t cursor_bytes = before_c ? strlen(before_c) : 0;
    g_free(before_c);

    std::string full = GetTextViewString(compose_text_view_);
    std::string lang = (compose_format_ == ComposeFormat::Typst) ? "typst" : "markdown";
    auto alive = alive_;

    std::thread([this, alive, lang, full, cursor_bytes]() {
        if (!alive->load(std::memory_order_acquire)) return;
        auto items = lsp_.Complete(lang, full, cursor_bytes);
        if (items.empty()) return;
        PostUi([this, items = std::move(items)]() {
            GtkWidget* pop = gtk_popover_new();
            gtk_widget_set_parent(pop, compose_text_view_);
            GtkWidget* list = gtk_list_box_new();
            gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_SINGLE);

            for (size_t i = 0; i < std::min<size_t>(items.size(), 10); ++i) {
                const auto& ci = items[i];
                GtkWidget* row = gtk_list_box_row_new();
                GtkWidget* hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
                gtk_widget_set_margin_start(hbox, 8); gtk_widget_set_margin_end(hbox, 8);
                gtk_widget_set_margin_top(hbox, 4);   gtk_widget_set_margin_bottom(hbox, 4);
                GtkWidget* lbl = gtk_label_new(ci.label.c_str());
                gtk_widget_add_css_class(lbl, "heading");
                gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
                gtk_box_append(GTK_BOX(hbox), lbl);
                if (!ci.detail.empty()) {
                    GtkWidget* det = gtk_label_new(ci.detail.c_str());
                    gtk_widget_add_css_class(det, "dim-label");
                    gtk_widget_add_css_class(det, "caption");
                    gtk_box_append(GTK_BOX(hbox), det);
                }
                gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), hbox);
                auto* ins_copy = new std::string(ci.insert_text);
                g_object_set_data_full(G_OBJECT(row), "ins-text", ins_copy,
                                       [](gpointer p) { delete static_cast<std::string*>(p); });
                gtk_list_box_append(GTK_LIST_BOX(list), row);
            }

            g_object_set_data(G_OBJECT(list), "pop", pop);
            auto on_row_activated = +[](GtkListBox* lb, GtkListBoxRow* row, gpointer ud) {
                auto* self = static_cast<GnomeWindow*>(ud);
                auto* ins = static_cast<std::string*>(g_object_get_data(G_OBJECT(row), "ins-text"));
                auto* p = static_cast<GtkWidget*>(g_object_get_data(G_OBJECT(lb), "pop"));
                if (ins) {
                    GtkTextBuffer* b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(self->compose_text_view_));
                    GtkTextIter ci, si;
                    gtk_text_buffer_get_iter_at_mark(b, &ci, gtk_text_buffer_get_insert(b));
                    gtk_text_buffer_get_start_iter(b, &si);
                    char* pre = gtk_text_buffer_get_text(b, &si, &ci, FALSE);
                    std::string pre_s = pre ? pre : "";
                    g_free(pre);
                    size_t tok_start = pre_s.size();
                    BurnMail::UiCommon::ExtractTokenPrefix(pre_s, pre_s.size(), &tok_start);
                    size_t back_chars = static_cast<size_t>(g_utf8_strlen(pre_s.c_str() + tok_start, static_cast<gssize>(pre_s.size() - tok_start)));
                    GtkTextIter del_s = ci;
                    gtk_text_iter_backward_chars(&del_s, static_cast<gint>(back_chars));
                    gtk_text_buffer_delete(b, &del_s, &ci);
                    gtk_text_buffer_insert(b, &ci, ins->c_str(), static_cast<gint>(ins->size()));
                }
                if (p) gtk_popover_popdown(GTK_POPOVER(p));
            };
            g_signal_connect(list, "row-activated", G_CALLBACK(on_row_activated), this);

            GtkWidget* sc = gtk_scrolled_window_new();
            gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sc), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
            gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(sc), 240);
            gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(sc), TRUE);
            gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sc), list);
            gtk_popover_set_child(GTK_POPOVER(pop), sc);

            GtkTextBuffer* b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(compose_text_view_));
            GtkTextIter ci;
            gtk_text_buffer_get_iter_at_mark(b, &ci, gtk_text_buffer_get_insert(b));
            GdkRectangle loc{};
            gtk_text_view_get_iter_location(GTK_TEXT_VIEW(compose_text_view_), &ci, &loc);
            int wx = 0, wy = 0;
            gtk_text_view_buffer_to_window_coords(GTK_TEXT_VIEW(compose_text_view_), GTK_TEXT_WINDOW_WIDGET, loc.x, loc.y + loc.height, &wx, &wy);
            GdkRectangle rect{ wx, wy, 1, 1 };
            gtk_popover_set_pointing_to(GTK_POPOVER(pop), &rect);
            g_signal_connect(pop, "closed", G_CALLBACK(+[](GtkPopover* p, gpointer) {
                gtk_widget_unparent(GTK_WIDGET(p));
            }), nullptr);
            gtk_popover_popup(GTK_POPOVER(pop));
        });
    }).detach();
}

void GnomeWindow::UpdateActionStates() {
    const char* page = gtk_stack_get_visible_child_name(GTK_STACK(detail_stack_));
    bool on_read = has_current_msg_ && page && std::string(page) == "read";

    gtk_widget_set_sensitive(reply_btn_, on_read);
    gtk_widget_set_sensitive(read_btn_, on_read);
    gtk_widget_set_sensitive(flag_btn_, on_read);

    if (on_read) {
        bool seen = (current_msg_.flags & BM_FLAG_SEEN) != 0;
        bool flagged = (current_msg_.flags & BM_FLAG_FLAGGED) != 0;
        gtk_button_set_icon_name(GTK_BUTTON(read_btn_), seen ? "mail-mark-unread-symbolic" : "mail-mark-read-symbolic");
        gtk_widget_set_tooltip_text(read_btn_, seen ? "Mark as Unread" : "Mark as Read");
        gtk_button_set_icon_name(GTK_BUTTON(flag_btn_), flagged ? "starred-symbolic" : "non-starred-symbolic");
        if (flagged) gtk_widget_add_css_class(flag_btn_, "bm-star-active");
        else gtk_widget_remove_css_class(flag_btn_, "bm-star-active");
    }
}

void GnomeWindow::UpdateThemeButtonIcon() {
    bool dark = IsDarkActive();
    gtk_button_set_icon_name(GTK_BUTTON(theme_btn_),
                             dark ? "weather-clear-symbolic" : "weather-clear-night-symbolic");
}

void GnomeWindow::SetSyncBusy(bool busy, const std::string& subtitle) {
    sync_busy_ = busy;
    gtk_widget_set_sensitive(sync_btn_, !busy);
    gtk_widget_set_visible(sync_progress_, busy);
    if (busy) {
        if (!subtitle.empty()) adw_window_title_set_subtitle(list_title_, subtitle.c_str());
        if (pulse_timer_id_ == 0) {
            pulse_timer_id_ = g_timeout_add(90, [](gpointer ud) -> gboolean {
                auto* self = static_cast<GnomeWindow*>(ud);
                if (!self->sync_busy_) {
                    self->pulse_timer_id_ = 0;
                    return G_SOURCE_REMOVE;
                }
                gtk_progress_bar_pulse(GTK_PROGRESS_BAR(self->sync_progress_));
                return G_SOURCE_CONTINUE;
            }, this);
        }
    } else {
        if (pulse_timer_id_ != 0) {
            g_source_remove(pulse_timer_id_);
            pulse_timer_id_ = 0;
        }
        std::string sub = std::to_string(filtered_messages_.size()) +
                          (filtered_messages_.size() == 1 ? " message" : " messages");
        adw_window_title_set_subtitle(list_title_, sub.c_str());
    }
}

void GnomeWindow::ShowToast(const std::string& text) {
    AdwToast* toast = adw_toast_new(text.c_str());
    adw_toast_set_timeout(toast, 3);
    adw_toast_overlay_add_toast(toast_overlay_, toast);
}

void GnomeWindow::OpenCompose(const std::string& to, const std::string& subject, const std::string& in_reply_to) {
    active_draft_id_.clear();
    compose_in_reply_to_ = in_reply_to;

    std::vector<const char*> items;
    for (const auto& a : accounts_) items.push_back(a.email.c_str());
    if (items.empty()) items.push_back("(No account configured)");
    items.push_back(nullptr);
    GtkStringList* sl = gtk_string_list_new(items.data());
    gtk_drop_down_set_model(GTK_DROP_DOWN(compose_from_dropdown_), G_LIST_MODEL(sl));
    g_object_unref(sl);

    gtk_editable_set_text(GTK_EDITABLE(compose_to_entry_), to.c_str());
    gtk_editable_set_text(GTK_EDITABLE(compose_subject_entry_), subject.c_str());
    GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(compose_text_view_));
    gtk_text_buffer_set_text(buf, "", 0);
    compose_attachments_.clear();
    RebuildComposeAttachmentsUi();
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(compose_write_btn_), TRUE);
    gtk_stack_set_visible_child_name(GTK_STACK(compose_stack_), "write");
    gtk_stack_set_visible_child_name(GTK_STACK(detail_stack_), "compose");
    UpdateActionStates();
    gtk_widget_grab_focus(to.empty() ? compose_to_entry_ : compose_text_view_);
}

void GnomeWindow::SaveCurrentDraft() {
    if (demo_mode_ || !client_) {
        ShowToast("Offline drafts require local storage");
        return;
    }
    const char* to_c  = gtk_editable_get_text(GTK_EDITABLE(compose_to_entry_));
    const char* sub_c = gtk_editable_get_text(GTK_EDITABLE(compose_subject_entry_));
    BurnMail::UiCommon::LocalDraft d;
    d.draft_id    = active_draft_id_;
    if (!accounts_.empty()) {
        guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(compose_from_dropdown_));
        if (sel >= accounts_.size()) sel = 0;
        d.account_id = accounts_[sel].account_id;
    }
    d.to          = to_c ? to_c : "";
    d.subject     = sub_c ? sub_c : "";
    d.body        = GetTextViewString(compose_text_view_);
    d.format      = (compose_format_ == ComposeFormat::Typst) ? "typst"
                  : (compose_format_ == ComposeFormat::Plain) ? "plain" : "markdown";
    d.in_reply_to = compose_in_reply_to_;
    d.attachments = compose_attachments_;
    if (d.to.empty() && d.subject.empty() && d.body.empty() && d.attachments.empty()) {
        ShowToast("Draft is empty");
        return;
    }
    std::string err;
    std::string id = BurnMail::UiCommon::SaveLocalDraft(client_, d, &err);
    if (!id.empty()) {
        active_draft_id_ = id;
        if (!selected_unified_ && selected_folder_id_ == "__LOCAL_DRAFTS__") QueryCurrentFolder();
        ShowToast("Draft saved offline");
    } else {
        ShowToast("Save failed: " + err);
    }
}

void GnomeWindow::OpenLocalDraftInCompose(const std::string& draft_id) {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    if (!BurnMail::UiCommon::LoadLocalDraft(client_, draft_id, d)) {
        ShowToast("Could not load draft");
        return;
    }
    OpenCompose(d.to, d.subject, d.in_reply_to);
    active_draft_id_ = d.draft_id;
    GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(compose_text_view_));
    gtk_text_buffer_set_text(buf, d.body.c_str(), static_cast<int>(d.body.size()));
    compose_format_ = (d.format == "typst") ? ComposeFormat::Typst
                    : (d.format == "plain") ? ComposeFormat::Plain : ComposeFormat::Markdown;
    if (compose_md_toggle_) {
        const char* lbl = (compose_format_ == ComposeFormat::Typst) ? "Format: Typst"
                        : (compose_format_ == ComposeFormat::Plain) ? "Format: Plain" : "Format: Markdown";
        gtk_button_set_label(GTK_BUTTON(compose_md_toggle_), lbl);
    }
    compose_attachments_ = std::move(d.attachments);
    RebuildComposeAttachmentsUi();
}

void GnomeWindow::TriggerSync() {
    if (demo_mode_) {
        ShowToast("Demo inbox is up to date");
        return;
    }
    if (accounts_.empty()) {
        OpenPreferences();
        return;
    }
    SyncCurrentScope();
}

void GnomeWindow::ToggleSearch() {
    bool active = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(search_toggle_)) != FALSE;
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(search_toggle_), !active);
    if (!active) gtk_widget_grab_focus(search_entry_);
}

void GnomeWindow::ToggleQuickReply() {
    if (!has_current_msg_) return;
    bool open = gtk_revealer_get_reveal_child(GTK_REVEALER(quick_reply_revealer_)) != FALSE;
    gtk_revealer_set_reveal_child(GTK_REVEALER(quick_reply_revealer_), !open);
    if (!open) gtk_widget_grab_focus(quick_reply_view_);
}

void GnomeWindow::ToggleReadFlag() {
    if (!has_current_msg_) return;
    bool seen = (current_msg_.flags & BM_FLAG_SEEN) != 0;
    uint32_t add = seen ? 0u : BM_FLAG_SEEN;
    uint32_t rem = seen ? BM_FLAG_SEEN : 0u;
    current_msg_.flags = (current_msg_.flags | add) & ~rem;

    for (auto& m : messages_) {
        if (m.uid == current_msg_.uid && m.account_id == current_msg_.account_id) m.flags = current_msg_.flags;
    }
    RebuildMessageList();
    UpdateActionStates();

    if (demo_mode_ || !client_) return;
    auto acc = current_msg_.account_id;
    auto folder = current_msg_.folder_id;
    auto uid = current_msg_.uid;
    bm_client_t* cli = client_;
    std::thread([cli, acc, folder, uid, add, rem]() {
        const char* uids[] = { uid.c_str() };
        bm_error_t* err = nullptr;
        bm_set_message_flags(cli, acc.c_str(), folder.c_str(), uids, 1, add, rem, nullptr, &err);
        bm_error_free(err);
    }).detach();
}

void GnomeWindow::ToggleStarFlag() {
    if (!has_current_msg_) return;
    bool flagged = (current_msg_.flags & BM_FLAG_FLAGGED) != 0;
    uint32_t add = flagged ? 0u : BM_FLAG_FLAGGED;
    uint32_t rem = flagged ? BM_FLAG_FLAGGED : 0u;
    current_msg_.flags = (current_msg_.flags | add) & ~rem;

    for (auto& m : messages_) {
        if (m.uid == current_msg_.uid && m.account_id == current_msg_.account_id) m.flags = current_msg_.flags;
    }
    RebuildMessageList();
    UpdateActionStates();

    if (demo_mode_ || !client_) return;
    auto acc = current_msg_.account_id;
    auto folder = current_msg_.folder_id;
    auto uid = current_msg_.uid;
    bm_client_t* cli = client_;
    std::thread([cli, acc, folder, uid, add, rem]() {
        const char* uids[] = { uid.c_str() };
        bm_error_t* err = nullptr;
        bm_set_message_flags(cli, acc.c_str(), folder.c_str(), uids, 1, add, rem, nullptr, &err);
        bm_error_free(err);
    }).detach();
}

void GnomeWindow::ToggleDarkTheme() {
    AdwStyleManager* sm = adw_style_manager_get_default();
    adw_style_manager_set_color_scheme(
        sm, IsDarkActive() ? ADW_COLOR_SCHEME_FORCE_LIGHT : ADW_COLOR_SCHEME_FORCE_DARK);
}

void GnomeWindow::ConnectAndSyncAccount(const SavedAccount& acc, bool show_toast) {
    if (!client_) return;
    SetSyncBusy(true, "Syncing " + acc.email + "...");

    bm_client_t* cli = client_;
    std::thread([this, cli, acc, show_toast]() {
        bm_error_t* err = nullptr;
        bm_status_t st = BurnMail::UiCommon::UpsertAccountToClient(cli, acc, &err);
        std::string err_msg;
        if (st != BM_OK && err && err->message) err_msg = err->message;
        bm_error_free(err); err = nullptr;

        std::vector<FolderItem> fetched_folders;
        if (st == BM_OK) {
            bm_folder_list_t* fl = nullptr;
            if (bm_list_folders(cli, acc.account_id.c_str(), true, nullptr, &fl, &err) == BM_OK && fl) {
                for (size_t i = 0; i < fl->count; ++i) {
                    FolderItem fi;
                    fi.account_id = acc.account_id;
                    fi.folder_id = fl->items[i].folder_id ? fl->items[i].folder_id : "";
                    fi.display_name = fl->items[i].display_name ? fl->items[i].display_name : fi.folder_id;
                    fi.role = fl->items[i].role;
                    fi.unread_count = fl->items[i].unread_count;
                    fetched_folders.push_back(std::move(fi));
                }
                bm_folder_list_free(fl);
            }
            bm_error_free(err); err = nullptr;

            if (bm_sync_folder(cli, acc.account_id.c_str(), "INBOX", 50, nullptr, nullptr, nullptr, &err) != BM_OK) {
                if (err && err->message) err_msg = err->message;
            }
            bm_error_free(err);
        }

        PostUi([this, acc, fetched_folders = std::move(fetched_folders), err_msg, show_toast]() {
            if (!fetched_folders.empty()) {
                folders_.erase(std::remove_if(folders_.begin(), folders_.end(), [&](const FolderItem& f) {
                    return !f.is_unified && f.account_id == acc.account_id;
                }), folders_.end());
                for (const auto& f : fetched_folders) folders_.push_back(f);
                RebuildSidebar();
            }
            SetSyncBusy(false);
            QueryCurrentFolder();
            if (!err_msg.empty()) ShowToast("Sync error: " + err_msg);
            else if (show_toast) ShowToast("Connected " + acc.email);
        });
    }).detach();
}

void GnomeWindow::SyncCurrentScope() {
    if (!client_) return;
    if (selected_unified_) {
        for (const auto& a : accounts_) ConnectAndSyncAccount(a, false);
        return;
    }
    SetSyncBusy(true, "Syncing " + selected_folder_name_ + "...");
    bm_client_t* cli = client_;
    auto acc = selected_account_id_;
    auto folder = selected_folder_id_;
    std::thread([this, cli, acc, folder]() {
        bm_error_t* err = nullptr;
        std::string err_msg;
        if (bm_sync_folder(cli, acc.c_str(), folder.c_str(), 50, nullptr, nullptr, nullptr, &err) != BM_OK) {
            if (err && err->message) err_msg = err->message;
        }
        bm_error_free(err);
        PostUi([this, err_msg]() {
            SetSyncBusy(false);
            QueryCurrentFolder();
            if (!err_msg.empty()) ShowToast("Sync error: " + err_msg);
            else ShowToast("Folder synced");
        });
    }).detach();
}

void GnomeWindow::SendQuickReply() {
    if (!has_current_msg_) return;
    std::string body = GetTextViewString(quick_reply_view_);
    if (body.empty()) return;

    if (demo_mode_) {
        GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(quick_reply_view_));
        gtk_text_buffer_set_text(buf, "", 0);
        gtk_revealer_set_reveal_child(GTK_REVEALER(quick_reply_revealer_), FALSE);
        ShowToast("Demo reply sent!");
        return;
    }

    if (!client_) return;
    std::string acc_id = current_msg_.account_id;
    std::string to_email = current_msg_.from_email;
    std::string subject = current_msg_.subject;
    if (subject.rfind("Re:", 0) != 0 && subject.rfind("RE:", 0) != 0) subject = "Re: " + subject;
    std::string reply_to_id = current_msg_.message_id;

    bm_client_t* cli = client_;
    std::thread([this, cli, acc_id, to_email, subject, reply_to_id, body]() {
        MathRenderConfig math_cfg{ false, 15.0f }; // Light ink PNG for outgoing emails
        bm_markdown_options_t md_opts{};
        md_opts.struct_size    = sizeof(md_opts);
        md_opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
        md_opts.math_renderer  = &RenderLatexToPng;
        md_opts.math_user_data = &math_cfg;
        bm_compiled_markdown_t* md_res = nullptr;
        bm_error_t* err = nullptr;
        bm_markdown_compile(body.c_str(), body.size(), &md_opts, &md_res, &err);
        bm_error_free(err); err = nullptr;

        std::vector<bm_attachment_input_t> inline_atts;
        if (md_res) {
            for (size_t i = 0; i < md_res->inline_asset_count; ++i) {
                const auto& a = md_res->inline_assets[i];
                bm_attachment_input_t att{};
                att.filename   = a.filename;
                att.mime_type  = a.mime_type;
                att.data       = a.data;
                att.data_len   = a.data_len;
                att.content_id = a.content_id;
                att.is_inline  = true;
                inline_atts.push_back(att);
            }
        }

        bm_address_t to_addr{ nullptr, to_email.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to = &to_addr;
        draft.to_count = 1;
        draft.subject = subject.c_str();
        draft.body_plain = body.c_str();
        draft.body_html = (md_res && md_res->html) ? md_res->html : nullptr;
        draft.in_reply_to = reply_to_id.empty() ? nullptr : reply_to_id.c_str();
        draft.references = draft.in_reply_to;
        draft.attachments = inline_atts.empty() ? nullptr : inline_atts.data();
        draft.attachment_count = inline_atts.size();

        std::string err_msg;
        if (bm_send_message(cli, acc_id.c_str(), &draft, nullptr, &err) != BM_OK) {
            if (err && err->message) err_msg = err->message;
        }
        bm_error_free(err);
        if (md_res) bm_compiled_markdown_free(md_res);

        PostUi([this, err_msg]() {
            if (err_msg.empty()) {
                GtkTextBuffer* buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(quick_reply_view_));
                gtk_text_buffer_set_text(buf, "", 0);
                gtk_revealer_set_reveal_child(GTK_REVEALER(quick_reply_revealer_), FALSE);
                ShowToast("Reply sent");
            } else {
                ShowToast("Send failed: " + err_msg);
            }
        });
    }).detach();
}

void GnomeWindow::SendComposedMail() {
    const char* to_c = gtk_editable_get_text(GTK_EDITABLE(compose_to_entry_));
    const char* sub_c = gtk_editable_get_text(GTK_EDITABLE(compose_subject_entry_));
    std::string to = to_c ? to_c : "";
    std::string subject = sub_c ? sub_c : "";
    std::string body = GetTextViewString(compose_text_view_);
    ComposeFormat fmt = compose_format_;

    if (to.empty()) {
        ShowToast("Please enter a recipient address");
        return;
    }
    if (demo_mode_) {
        gtk_stack_set_visible_child_name(GTK_STACK(detail_stack_), has_current_msg_ ? "read" : "empty");
        UpdateActionStates();
        ShowToast("Demo message sent to " + to);
        return;
    }
    if (!client_ || accounts_.empty()) {
        ShowToast("Please add an account first");
        return;
    }

    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(compose_from_dropdown_));
    if (sel >= accounts_.size()) sel = 0;
    std::string acc_id = accounts_[sel].account_id;
    std::string reply_id = compose_in_reply_to_;

    bm_client_t* cli = client_;
    auto user_atts = compose_attachments_;
    std::thread([this, cli, acc_id, to, subject, body, fmt, reply_id, user_atts = std::move(user_atts)]() {
        MathRenderConfig math_cfg{ false, 15.0f };
        bm_compiled_markdown_t* md_res = nullptr;
        bm_error_t* err = nullptr;
        if (fmt == ComposeFormat::Typst) {
            bm_typst_options_t topts{};
            topts.struct_size = sizeof(topts);
            topts.flags       = BM_TYPST_DEFAULT;
            bm_typst_compile(body.c_str(), body.size(), &topts, &md_res, &err);
            bm_error_free(err); err = nullptr;
        } else if (fmt == ComposeFormat::Markdown) {
            bm_markdown_options_t md_opts{};
            md_opts.struct_size    = sizeof(md_opts);
            md_opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
            md_opts.math_renderer  = &RenderLatexToPng;
            md_opts.math_user_data = &math_cfg;
            bm_markdown_compile(body.c_str(), body.size(), &md_opts, &md_res, &err);
            bm_error_free(err); err = nullptr;
        }

        std::vector<bm_attachment_input_t> all_atts;
        if (md_res) {
            for (size_t i = 0; i < md_res->inline_asset_count; ++i) {
                const auto& a = md_res->inline_assets[i];
                bm_attachment_input_t att{};
                att.filename   = a.filename;
                att.mime_type  = a.mime_type;
                att.data       = a.data;
                att.data_len   = a.data_len;
                att.content_id = a.content_id;
                att.is_inline  = true;
                all_atts.push_back(att);
            }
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

        bm_address_t to_addr{ nullptr, to.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to = &to_addr;
        draft.to_count = 1;
        draft.subject = subject.c_str();
        draft.body_plain = body.c_str();
        draft.body_html = (md_res && md_res->html) ? md_res->html : nullptr;
        draft.in_reply_to = reply_id.empty() ? nullptr : reply_id.c_str();
        draft.references = draft.in_reply_to;
        draft.attachments = all_atts.empty() ? nullptr : all_atts.data();
        draft.attachment_count = all_atts.size();

        std::string err_msg;
        if (bm_send_message(cli, acc_id.c_str(), &draft, nullptr, &err) != BM_OK) {
            if (err && err->message) err_msg = err->message;
        }
        bm_error_free(err);
        if (md_res) bm_compiled_markdown_free(md_res);

        PostUi([this, err_msg]() {
            if (err_msg.empty()) {
                if (!active_draft_id_.empty() && client_) {
                    BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
                    active_draft_id_.clear();
                    if (!selected_unified_ && selected_folder_id_ == "__LOCAL_DRAFTS__") QueryCurrentFolder();
                }
                compose_attachments_.clear();
                RebuildComposeAttachmentsUi();
                gtk_stack_set_visible_child_name(GTK_STACK(detail_stack_), has_current_msg_ ? "read" : "empty");
                UpdateActionStates();
                ShowToast("Message sent");
            } else {
                ShowToast("Send failed: " + err_msg);
            }
        });
    }).detach();
}

void GnomeWindow::OpenPreferences() {
    AdwPreferencesDialog* dlg = ADW_PREFERENCES_DIALOG(adw_preferences_dialog_new());
    adw_dialog_set_title(ADW_DIALOG(dlg), "BurnMail Preferences");

    // ---- Page 1: Accounts ----
    AdwPreferencesPage* acc_page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
    adw_preferences_page_set_title(acc_page, "Accounts");
    adw_preferences_page_set_icon_name(acc_page, "avatar-default-symbolic");

    AdwPreferencesGroup* existing_grp = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(existing_grp, "Connected Accounts");
    adw_preferences_group_set_description(existing_grp, "Shared with BurnMail Linux vault (~/.config/burnmail/accounts.tsv)");

    if (accounts_.empty()) {
        AdwActionRow* none = ADW_ACTION_ROW(adw_action_row_new());
        adw_preferences_row_set_title(ADW_PREFERENCES_ROW(none), "No accounts connected yet");
        adw_action_row_set_subtitle(none, "Fill in IMAP / SMTP credentials below to get started.");
        adw_preferences_group_add(existing_grp, GTK_WIDGET(none));
    } else {
        for (const auto& a : accounts_) {
            AdwActionRow* row = ADW_ACTION_ROW(adw_action_row_new());
            adw_preferences_row_set_title(ADW_PREFERENCES_ROW(row), a.email.c_str());
            std::string sub = a.imap_host + ":" + std::to_string(a.imap_port) +
                              "  ·  " + a.smtp_host + ":" + std::to_string(a.smtp_port);
            if (a.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) sub += "  ·  OAuth 2.0";
            adw_action_row_set_subtitle(row, sub.c_str());

            GtkWidget* del_btn = gtk_button_new_from_icon_name("user-trash-symbolic");
            gtk_widget_set_valign(del_btn, GTK_ALIGN_CENTER);
            gtk_widget_add_css_class(del_btn, "flat");
            gtk_widget_add_css_class(del_btn, "destructive-action");
            gtk_widget_set_tooltip_text(del_btn, "Remove Account");

            auto* id_copy = new std::string(a.account_id);
            g_object_set_data_full(G_OBJECT(del_btn), "acc-id", id_copy,
                                   [](gpointer p) { delete static_cast<std::string*>(p); });
            g_object_set_data(G_OBJECT(del_btn), "dlg", dlg);
            g_signal_connect(del_btn, "clicked", G_CALLBACK(+[](GtkButton* btn, gpointer ud) {
                auto* self = static_cast<GnomeWindow*>(ud);
                auto* id = static_cast<std::string*>(g_object_get_data(G_OBJECT(btn), "acc-id"));
                auto* d  = static_cast<AdwDialog*>(g_object_get_data(G_OBJECT(btn), "dlg"));
                if (id) {
                    RemoveAccountFromVault(*id);
                    if (self->client_) {
                        bm_error_t* err = nullptr;
                        bm_account_remove(self->client_, id->c_str(), &err);
                        bm_error_free(err);
                    }
                    self->LoadSavedAccounts();
                    self->ShowToast("Account removed");
                }
                if (d) adw_dialog_close(d);
            }), this);

            adw_action_row_add_suffix(row, del_btn);
            adw_preferences_group_add(existing_grp, GTK_WIDGET(row));
        }
    }
    adw_preferences_page_add(acc_page, existing_grp);

    // Quick Outlook OAuth 2.0 Sign-In Group
    AdwPreferencesGroup* oauth_grp = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(oauth_grp, "Microsoft Outlook (OAuth 2.0)");
    AdwActionRow* ms_row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ms_row), "Sign in with Microsoft");
    adw_action_row_set_subtitle(ms_row, "Local PKCE loopback authentication (no password stored)");
    GtkWidget* ms_btn = gtk_button_new_with_label("Sign In");
    gtk_widget_set_valign(ms_btn, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(ms_btn, "suggested-action");
    g_object_set_data(G_OBJECT(ms_btn), "dlg", dlg);
    g_signal_connect(ms_btn, "clicked", G_CALLBACK(+[](GtkButton* btn, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        auto* d = static_cast<AdwDialog*>(g_object_get_data(G_OBJECT(btn), "dlg"));
        if (d) adw_dialog_close(d);
        self->StartOutlookOAuthFlow(false, {});
    }), this);
    adw_action_row_add_suffix(ms_row, ms_btn);
    adw_preferences_group_add(oauth_grp, GTK_WIDGET(ms_row));
    adw_preferences_page_add(acc_page, oauth_grp);

    // Add account form
    AdwPreferencesGroup* add_grp = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(add_grp, "Add IMAP / SMTP Account");

    GtkWidget* email_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(email_row), "Email Address");
    GtkWidget* name_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(name_row), "Display Name (Optional)");
    GtkWidget* pass_row = adw_password_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(pass_row), "Password / App Password");
    GtkWidget* imap_host_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(imap_host_row), "IMAP Host (e.g. imap.feishu.cn)");
    GtkWidget* imap_port_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(imap_port_row), "IMAP Port (TLS)");
    gtk_editable_set_text(GTK_EDITABLE(imap_port_row), "993");
    GtkWidget* smtp_host_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(smtp_host_row), "SMTP Host (e.g. smtp.feishu.cn)");
    GtkWidget* smtp_port_row = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(smtp_port_row), "SMTP Port (TLS)");
    gtk_editable_set_text(GTK_EDITABLE(smtp_port_row), "465");
    GtkWidget* direct_row = adw_switch_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(direct_row), "Direct Connection");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(direct_row), "Bypass system and environment HTTP/SOCKS proxies");

    adw_preferences_group_add(add_grp, email_row);
    adw_preferences_group_add(add_grp, name_row);
    adw_preferences_group_add(add_grp, pass_row);
    adw_preferences_group_add(add_grp, imap_host_row);
    adw_preferences_group_add(add_grp, imap_port_row);
    adw_preferences_group_add(add_grp, smtp_host_row);
    adw_preferences_group_add(add_grp, smtp_port_row);
    adw_preferences_group_add(add_grp, direct_row);

    struct FormRefs {
        GnomeWindow* self;
        AdwDialog* dlg;
        GtkWidget* email;
        GtkWidget* name;
        GtkWidget* pass;
        GtkWidget* imap_host;
        GtkWidget* imap_port;
        GtkWidget* smtp_host;
        GtkWidget* smtp_port;
        GtkWidget* direct;
    };
    auto* refs = new FormRefs{ this, ADW_DIALOG(dlg), email_row, name_row, pass_row,
                               imap_host_row, imap_port_row, smtp_host_row, smtp_port_row, direct_row };

    GtkWidget* connect_btn = gtk_button_new_with_label("Add & Connect");
    gtk_widget_add_css_class(connect_btn, "suggested-action");
    gtk_widget_add_css_class(connect_btn, "pill");
    gtk_widget_set_halign(connect_btn, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(connect_btn, 12);
    g_object_set_data_full(G_OBJECT(connect_btn), "refs", refs,
                           [](gpointer p) { delete static_cast<FormRefs*>(p); });
    g_signal_connect(connect_btn, "clicked", G_CALLBACK(+[](GtkButton* btn, gpointer) {
        auto* r = static_cast<FormRefs*>(g_object_get_data(G_OBJECT(btn), "refs"));
        SavedAccount acc;
        acc.email        = gtk_editable_get_text(GTK_EDITABLE(r->email));
        acc.display_name = gtk_editable_get_text(GTK_EDITABLE(r->name));
        acc.password     = gtk_editable_get_text(GTK_EDITABLE(r->pass));
        acc.imap_host    = gtk_editable_get_text(GTK_EDITABLE(r->imap_host));
        acc.smtp_host    = gtk_editable_get_text(GTK_EDITABLE(r->smtp_host));
        acc.direct_proxy = adw_switch_row_get_active(ADW_SWITCH_ROW(r->direct)) != FALSE;
        try { acc.imap_port = static_cast<uint16_t>(std::stoi(gtk_editable_get_text(GTK_EDITABLE(r->imap_port)))); } catch (...) { acc.imap_port = 993; }
        try { acc.smtp_port = static_cast<uint16_t>(std::stoi(gtk_editable_get_text(GTK_EDITABLE(r->smtp_port)))); } catch (...) { acc.smtp_port = 465; }
        if (acc.email.empty() || acc.imap_host.empty()) {
            r->self->ShowToast("Email and IMAP Host are required");
            return;
        }
        acc.account_id = "acc-" + acc.email;
        SaveAccountToVault(acc);
        adw_dialog_close(r->dlg);
        r->self->accounts_ = LoadAccountsFromVault();
        r->self->ConnectAndSyncAccount(acc, true);
    }), nullptr);

    adw_preferences_group_add(add_grp, connect_btn);
    adw_preferences_page_add(acc_page, add_grp);
    adw_preferences_dialog_add(dlg, acc_page);

    // ---- Page 2: Appearance ----
    AdwPreferencesPage* app_page = ADW_PREFERENCES_PAGE(adw_preferences_page_new());
    adw_preferences_page_set_title(app_page, "Appearance");
    adw_preferences_page_set_icon_name(app_page, "preferences-desktop-appearance-symbolic");

    AdwPreferencesGroup* theme_grp = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(theme_grp, "Theme");

    AdwComboRow* scheme_row = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(scheme_row), "Color Scheme");
    const char* schemes[] = { "Follow System", "Light", "Dark", nullptr };
    GtkStringList* scheme_model = gtk_string_list_new(schemes);
    adw_combo_row_set_model(scheme_row, G_LIST_MODEL(scheme_model));
    g_object_unref(scheme_model);

    AdwStyleManager* sm = adw_style_manager_get_default();
    AdwColorScheme cur = adw_style_manager_get_color_scheme(sm);
    adw_combo_row_set_selected(scheme_row,
        cur == ADW_COLOR_SCHEME_FORCE_LIGHT ? 1 : (cur == ADW_COLOR_SCHEME_FORCE_DARK ? 2 : 0));
    g_signal_connect(scheme_row, "notify::selected", G_CALLBACK(+[](GObject* obj, GParamSpec*, gpointer) {
        guint idx = adw_combo_row_get_selected(ADW_COMBO_ROW(obj));
        AdwStyleManager* m = adw_style_manager_get_default();
        if (idx == 1) adw_style_manager_set_color_scheme(m, ADW_COLOR_SCHEME_FORCE_LIGHT);
        else if (idx == 2) adw_style_manager_set_color_scheme(m, ADW_COLOR_SCHEME_FORCE_DARK);
        else adw_style_manager_set_color_scheme(m, ADW_COLOR_SCHEME_DEFAULT);
    }), nullptr);

    adw_preferences_group_add(theme_grp, GTK_WIDGET(scheme_row));
    adw_preferences_page_add(app_page, theme_grp);

    // Interface Style Switcher (spawns native BurnMail launcher and exits cleanly)
    AdwPreferencesGroup* ui_grp = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(ui_grp, "Interface Style");
    AdwComboRow* ui_row = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(ui_row), "Frontend (Via Launcher & Exit)");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(ui_row), "Saved to ~/.config/burnmail/launcher.conf");
    const char* ui_labels[] = {
        BurnMail::Linux::UiEraDisplayName(BurnMail::Linux::UiEra::Auto),
        BurnMail::Linux::UiEraDisplayName(BurnMail::Linux::UiEra::Gnome),
        BurnMail::Linux::UiEraDisplayName(BurnMail::Linux::UiEra::Kde),
        BurnMail::Linux::UiEraDisplayName(BurnMail::Linux::UiEra::Cmp),
        nullptr
    };
    GtkStringList* ui_model = gtk_string_list_new(ui_labels);
    adw_combo_row_set_model(ui_row, G_LIST_MODEL(ui_model));
    g_object_unref(ui_model);
    adw_combo_row_set_selected(ui_row, static_cast<guint>(BurnMail::Linux::LoadPreferredEra()));
    GtkWidget* ui_switch_btn = gtk_button_new_with_label("Switch");
    gtk_widget_set_valign(ui_switch_btn, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(ui_switch_btn, "suggested-action");
    g_object_set_data(G_OBJECT(ui_switch_btn), "ui-row", ui_row);
    g_object_set_data(G_OBJECT(ui_switch_btn), "dlg", dlg);
    g_signal_connect(ui_switch_btn, "clicked", G_CALLBACK(+[](GtkButton* btn, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        auto* row  = ADW_COMBO_ROW(g_object_get_data(G_OBJECT(btn), "ui-row"));
        auto* d    = ADW_DIALOG(g_object_get_data(G_OBJECT(btn), "dlg"));
        guint idx  = adw_combo_row_get_selected(row);
        auto era   = static_cast<BurnMail::Linux::UiEra>(idx);
        bool should_exit = false;
        if (!BurnMail::Linux::SwitchUiAndRestart(era, BurnMail::Linux::UiEra::Gnome, &should_exit)) {
            self->ShowToast("That UI binary is not bundled in this package");
        } else if (should_exit) {
            if (d) adw_dialog_close(d);
            self->QuitApplication();
        } else {
            self->ShowToast(std::string("Preference saved: ") + BurnMail::Linux::UiEraDisplayName(era));
        }
    }), this);
    adw_action_row_add_suffix(ADW_ACTION_ROW(ui_row), ui_switch_btn);
    adw_preferences_group_add(ui_grp, GTK_WIDGET(ui_row));
    adw_preferences_page_add(app_page, ui_grp);

    AdwPreferencesGroup* sync_grp = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    adw_preferences_group_set_title(sync_grp, "Synchronization");
    AdwComboRow* refresh_row = ADW_COMBO_ROW(adw_combo_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(refresh_row), "Auto-Refresh Inbox");
    adw_action_row_set_subtitle(ADW_ACTION_ROW(refresh_row), "Periodically check all connected accounts for new mail");
    const char* intervals[] = { "Off", "5 min", "15 min", "30 min", "60 min", nullptr };
    GtkStringList* interval_model = gtk_string_list_new(intervals);
    adw_combo_row_set_model(refresh_row, G_LIST_MODEL(interval_model));
    g_object_unref(interval_model);
    adw_combo_row_set_selected(refresh_row, static_cast<guint>(BurnMail::UiCommon::AutoRefreshPresetIndex(auto_refresh_minutes_)));
    g_signal_connect(refresh_row, "notify::selected", G_CALLBACK(+[](GObject* obj, GParamSpec*, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        guint idx = adw_combo_row_get_selected(ADW_COMBO_ROW(obj));
        if (idx < BurnMail::UiCommon::kAutoRefreshPresets.size()) {
            int mins = BurnMail::UiCommon::kAutoRefreshPresets[idx];
            self->ConfigureAutoRefreshTimer(mins, true);
            self->ShowToast("Auto-Refresh: " + BurnMail::UiCommon::FormatAutoRefreshLabel(mins));
        }
    }), this);
    adw_preferences_group_add(sync_grp, GTK_WIDGET(refresh_row));

    // Export Config QR (LAN AES-256-GCM One-Time Pairing & Offline Multi-Part PIN QR)
    AdwActionRow* qr_row = ADW_ACTION_ROW(adw_action_row_new());
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(qr_row), "Config Sync QR (burnmail://)");
    adw_action_row_set_subtitle(qr_row, "LAN one-time AES-256-GCM pairing or offline PIN multi-part QR");
    GtkWidget* qr_btn = gtk_button_new_with_label("Export QR");
    gtk_widget_set_valign(qr_btn, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(qr_btn, "suggested-action");
    g_signal_connect(qr_btn, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
        auto* self = static_cast<GnomeWindow*>(ud);
        bool is_dark = adw_style_manager_get_dark(adw_style_manager_get_default()) == TRUE;
        auto payload = BurnMail::Uri::BuildConfigPayloadFromAccounts(
            self->accounts_, self->auto_refresh_minutes_, is_dark ? "Dark" : "Light");

        struct GtkQrState {
            BurnMail::Uri::ConfigPayload payload;
            bool lan_mode      = true;
            bool include_creds = false;
            bool use_pin       = true;
            std::string pin    = std::to_string(100000 + (std::rand() % 900000));
            bm_transfer_lan_t* lan = nullptr;
            std::string lan_uri;
            bool delivered = false;
            std::vector<std::string> frames;
            size_t idx = 0;
            BurnMail::Qr::QrMatrix matrix;
            std::string fallback_msg;
            guint timer_id = 0;

            GtkWidget* draw_area  = nullptr;
            GtkWidget* lbl_status = nullptr;
            GtkWidget* lbl_sub    = nullptr;
            GtkWidget* chk_pin    = nullptr;
            GtkWidget* btn_prev   = nullptr;
            GtkWidget* btn_next   = nullptr;

            void StopLan() {
                if (lan) { bm_transfer_lan_stop(lan); lan = nullptr; }
                lan_uri.clear();
            }
            void UpdateOffline() {
                if (frames.empty()) { matrix = {}; gtk_widget_queue_draw(draw_area); return; }
                if (idx >= frames.size()) idx = 0;
                delivered = false;
                matrix = BurnMail::Qr::Encode(frames[idx], BurnMail::Qr::EccLevel::Low);
                std::string st = "Offline QR | Frame " + std::to_string(idx + 1) + " / " +
                                 std::to_string(frames.size()) + " (V" + std::to_string(matrix.version) + ")";
                gtk_label_set_text(GTK_LABEL(lbl_status), st.c_str());
                std::string sub = use_pin
                    ? ("PBKDF2 + AES-256-GCM Encrypted | PIN: " + pin)
                    : "SHA-256 checksummed offline QR (short-lived access tokens stripped)";
                gtk_label_set_text(GTK_LABEL(lbl_sub), sub.c_str());
                gtk_widget_queue_draw(draw_area);
            }
            void Rebuild() {
                StopLan();
                frames.clear();
                idx = 0;
                delivered = false;
                gtk_widget_set_sensitive(chk_pin, !lan_mode);
                std::string json = BurnMail::Uri::EncodePayloadJson(payload, include_creds);
                if (lan_mode) {
                    gtk_widget_set_sensitive(btn_prev, FALSE);
                    gtk_widget_set_sensitive(btn_next, FALSE);
                    char* uri_c = nullptr;
                    bm_error_t* err = nullptr;
                    bm_status_t rc = bm_transfer_lan_start(json.c_str(), json.size(), 120, &lan, &uri_c, &err);
                    if (rc == BM_OK && lan && uri_c) {
                        lan_uri = uri_c;
                        bm_string_free(uri_c);
                        matrix = BurnMail::Qr::Encode(lan_uri, BurnMail::Qr::EccLevel::Low);
                        gtk_label_set_text(GTK_LABEL(lbl_status), "LAN AES-256-GCM One-Time Pairing (120s left)");
                        gtk_label_set_text(GTK_LABEL(lbl_sub), "Scan with phone camera -> burnmail://pair (zero secrets in QR; burns after 1 scan)");
                    } else {
                        std::string em = (err && err->message) ? err->message : "LAN pairing failed";
                        bm_error_free(err);
                        matrix = {};
                        fallback_msg = em;
                        gtk_label_set_text(GTK_LABEL(lbl_status), "LAN Pairing Error");
                        gtk_label_set_text(GTK_LABEL(lbl_sub), em.c_str());
                    }
                    gtk_widget_queue_draw(draw_area);
                } else {
                    char* frames_c = nullptr;
                    bm_error_t* err = nullptr;
                    bm_status_t rc = bm_transfer_offline_encode(
                        json.c_str(), json.size(),
                        use_pin ? pin.c_str() : nullptr,
                        420, &frames_c, &err);
                    if (rc == BM_OK && frames_c) {
                        std::istringstream iss(frames_c);
                        std::string ln;
                        while (std::getline(iss, ln)) if (!ln.empty()) frames.push_back(ln);
                        bm_string_free(frames_c);
                        gboolean multi = frames.size() > 1 ? TRUE : FALSE;
                        gtk_widget_set_sensitive(btn_prev, multi);
                        gtk_widget_set_sensitive(btn_next, multi);
                        UpdateOffline();
                    } else {
                        std::string em = (err && err->message) ? err->message : "Offline encode failed";
                        bm_error_free(err);
                        matrix = {};
                        fallback_msg = em;
                        gtk_label_set_text(GTK_LABEL(lbl_status), "Offline QR Error");
                        gtk_label_set_text(GTK_LABEL(lbl_sub), em.c_str());
                        gtk_widget_queue_draw(draw_area);
                    }
                }
            }
            ~GtkQrState() {
                if (timer_id) g_source_remove(timer_id);
                StopLan();
            }
        };

        auto* st = new GtkQrState();
        st->payload = std::move(payload);

        GtkWidget* win = adw_window_new();
        gtk_window_set_title(GTK_WINDOW(win), "Export Config QR (burnmail://)");
        gtk_window_set_default_size(GTK_WINDOW(win), 430, 520);
        gtk_window_set_transient_for(GTK_WINDOW(win), GTK_WINDOW(self->window_));
        gtk_window_set_modal(GTK_WINDOW(win), TRUE);

        GtkWidget* tv = adw_toolbar_view_new();
        adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(tv), adw_header_bar_new());
        GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
        gtk_widget_set_margin_top(box, 12);
        gtk_widget_set_margin_bottom(box, 16);
        gtk_widget_set_margin_start(box, 18);
        gtk_widget_set_margin_end(box, 18);

        GtkWidget* mode_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
        gtk_widget_set_halign(mode_box, GTK_ALIGN_CENTER);
        GtkWidget* btn_lan = gtk_toggle_button_new_with_label("LAN Encrypted");
        GtkWidget* btn_off = gtk_toggle_button_new_with_label("Offline QR");
        gtk_toggle_button_set_group(GTK_TOGGLE_BUTTON(btn_off), GTK_TOGGLE_BUTTON(btn_lan));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(btn_lan), TRUE);
        gtk_box_append(GTK_BOX(mode_box), btn_lan);
        gtk_box_append(GTK_BOX(mode_box), btn_off);
        gtk_box_append(GTK_BOX(box), mode_box);

        st->draw_area = gtk_drawing_area_new();
        gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(st->draw_area), 268);
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(st->draw_area), 268);
        gtk_widget_set_halign(st->draw_area, GTK_ALIGN_CENTER);
        gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(st->draw_area),
            +[](GtkDrawingArea*, cairo_t* cr, int w, int h, gpointer ud) {
                auto* s = static_cast<GtkQrState*>(ud);
                cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
                cairo_rectangle(cr, 0, 0, w, h);
                cairo_fill(cr);
                cairo_set_source_rgb(cr, 0.82, 0.85, 0.88);
                cairo_set_line_width(cr, 1.0);
                cairo_rectangle(cr, 0.5, 0.5, w - 1.0, h - 1.0);
                cairo_stroke(cr);
                if (!s->matrix.Valid()) return;
                const int qz = 4;
                const int total = s->matrix.size + qz * 2;
                const double inner = std::min(w, h) - 16.0;
                const double cell = inner / static_cast<double>(total);
                const double ox = (w - cell * total) * 0.5;
                const double oy = (h - cell * total) * 0.5;
                cairo_set_source_rgb(cr, 0.0, 0.0, 0.0);
                for (int y = 0; y < s->matrix.size; ++y) {
                    for (int x = 0; x < s->matrix.size; ++x) {
                        if (s->matrix.Get(x, y)) {
                            double l = std::floor(ox + (x + qz) * cell);
                            double t = std::floor(oy + (y + qz) * cell);
                            double r = std::ceil(ox + (x + qz + 1) * cell);
                            double b = std::ceil(oy + (y + qz + 1) * cell);
                            cairo_rectangle(cr, l, t, r - l, b - t);
                        }
                    }
                }
                cairo_fill(cr);
            }, st, nullptr);
        gtk_box_append(GTK_BOX(box), st->draw_area);

        st->lbl_status = gtk_label_new("");
        gtk_label_set_wrap(GTK_LABEL(st->lbl_status), TRUE);
        gtk_widget_add_css_class(st->lbl_status, "heading");
        gtk_box_append(GTK_BOX(box), st->lbl_status);

        st->lbl_sub = gtk_label_new("");
        gtk_label_set_wrap(GTK_LABEL(st->lbl_sub), TRUE);
        gtk_widget_add_css_class(st->lbl_sub, "dim-label");
        gtk_box_append(GTK_BOX(box), st->lbl_sub);

        GtkWidget* chk_creds = gtk_check_button_new_with_label("Include passwords & OAuth refresh tokens");
        st->chk_pin = gtk_check_button_new_with_label("Encrypt Offline QR with 6-digit PIN (PBKDF2 + AES-256-GCM)");
        gtk_check_button_set_active(GTK_CHECK_BUTTON(st->chk_pin), TRUE);
        gtk_box_append(GTK_BOX(box), chk_creds);
        gtk_box_append(GTK_BOX(box), st->chk_pin);

        GtkWidget* actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_halign(actions, GTK_ALIGN_CENTER);
        st->btn_prev = gtk_button_new_with_label("< Prev");
        st->btn_next = gtk_button_new_with_label("Next >");
        GtkWidget* btn_regen = gtk_button_new_with_label("Regenerate");
        GtkWidget* btn_copy  = gtk_button_new_with_label("Copy Link");
        gtk_box_append(GTK_BOX(actions), st->btn_prev);
        gtk_box_append(GTK_BOX(actions), st->btn_next);
        gtk_box_append(GTK_BOX(actions), btn_regen);
        gtk_box_append(GTK_BOX(actions), btn_copy);
        gtk_box_append(GTK_BOX(box), actions);

        g_signal_connect(btn_lan, "toggled", G_CALLBACK(+[](GtkToggleButton* b, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            s->lan_mode = gtk_toggle_button_get_active(b) == TRUE;
            s->Rebuild();
        }), st);
        g_signal_connect(chk_creds, "toggled", G_CALLBACK(+[](GtkCheckButton* b, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            s->include_creds = gtk_check_button_get_active(b) == TRUE;
            s->Rebuild();
        }), st);
        g_signal_connect(st->chk_pin, "toggled", G_CALLBACK(+[](GtkCheckButton* b, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            s->use_pin = gtk_check_button_get_active(b) == TRUE;
            s->Rebuild();
        }), st);
        g_signal_connect(st->btn_prev, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            if (!s->frames.empty()) { s->idx = (s->idx + s->frames.size() - 1) % s->frames.size(); s->UpdateOffline(); }
        }), st);
        g_signal_connect(st->btn_next, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            if (!s->frames.empty()) { s->idx = (s->idx + 1) % s->frames.size(); s->UpdateOffline(); }
        }), st);
        g_signal_connect(btn_regen, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            if (!s->lan_mode) s->pin = std::to_string(100000 + (std::rand() % 900000));
            s->Rebuild();
        }), st);
        g_signal_connect(btn_copy, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
            auto* s = static_cast<GtkQrState*>(ud);
            std::string txt;
            if (s->lan_mode) txt = s->lan_uri;
            else {
                for (size_t i = 0; i < s->frames.size(); ++i) {
                    if (i > 0) txt += "\n";
                    txt += s->frames[i];
                }
            }
            if (!txt.empty()) {
                if (GdkDisplay* disp = gdk_display_get_default()) {
                    gdk_clipboard_set_text(gdk_display_get_clipboard(disp), txt.c_str());
                    gtk_label_set_text(GTK_LABEL(s->lbl_sub), "Copied burnmail:// link to clipboard!");
                }
            }
        }), st);

        st->timer_id = g_timeout_add(500, +[](gpointer ud) -> gboolean {
            auto* s = static_cast<GtkQrState*>(ud);
            if (!s->lan_mode || !s->lan) return G_SOURCE_CONTINUE;
            uint32_t rem = 0;
            auto state = bm_transfer_lan_status(s->lan, &rem);
            if (state == BM_TRANSFER_LAN_WAITING) {
                std::string t = "LAN AES-256-GCM One-Time Pairing (" + std::to_string(rem) + "s left)";
                gtk_label_set_text(GTK_LABEL(s->lbl_status), t.c_str());
            } else if (state == BM_TRANSFER_LAN_DELIVERED) {
                s->matrix = {};
                s->delivered = true;
                gtk_label_set_text(GTK_LABEL(s->lbl_status), "Delivered & Burned!");
                gtk_label_set_text(GTK_LABEL(s->lbl_sub), "Encrypted config received once; temporary key wiped from memory.");
                s->StopLan();
                gtk_widget_queue_draw(s->draw_area);
            } else if (state == BM_TRANSFER_LAN_EXPIRED) {
                s->matrix = {};
                gtk_label_set_text(GTK_LABEL(s->lbl_status), "One-Time Pairing Expired");
                gtk_label_set_text(GTK_LABEL(s->lbl_sub), "Click Regenerate for a fresh 120s encrypted pairing session.");
                s->StopLan();
                gtk_widget_queue_draw(s->draw_area);
            }
            return G_SOURCE_CONTINUE;
        }, st);

        g_object_set_data_full(G_OBJECT(win), "qr-state", st, +[](gpointer p) {
            delete static_cast<GtkQrState*>(p);
        });

        adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(tv), box);
        adw_window_set_content(ADW_WINDOW(win), tv);
        st->Rebuild();
        gtk_window_present(GTK_WINDOW(win));
    }), this);
    adw_action_row_add_suffix(qr_row, qr_btn);
    adw_preferences_group_add(sync_grp, GTK_WIDGET(qr_row));

    adw_preferences_page_add(app_page, sync_grp);
    adw_preferences_dialog_add(dlg, app_page);

    adw_dialog_present(ADW_DIALOG(dlg), window_);
}

void GnomeWindow::CaptureSnapshotAndQuit() {
    GdkPaintable* paintable = gtk_widget_paintable_new(window_);
    int w = gdk_paintable_get_intrinsic_width(paintable);
    int h = gdk_paintable_get_intrinsic_height(paintable);
    if (w > 0 && h > 0) {
        GtkSnapshot* snap = gtk_snapshot_new();
        gdk_paintable_snapshot(paintable, snap, static_cast<double>(w), static_cast<double>(h));
        GskRenderNode* node = gtk_snapshot_free_to_node(snap);
        if (node) {
            GskRenderer* renderer = gtk_native_get_renderer(GTK_NATIVE(window_));
            if (renderer) {
                graphene_rect_t vp = GRAPHENE_RECT_INIT(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
                GdkTexture* tex = gsk_renderer_render_texture(renderer, node, &vp);
                if (tex) {
                    gdk_texture_save_to_png(tex, snapshot_path_.c_str());
                    g_object_unref(tex);
                }
            }
            gsk_render_node_unref(node);
        }
    }
    g_object_unref(paintable);
    gtk_window_close(GTK_WINDOW(window_));
}

} // namespace BurnMail::Gnome
