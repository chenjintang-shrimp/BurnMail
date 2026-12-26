#include "BreezeWindow.h"
#include "BreezeIcons.h"
#include "QtMathPngRenderer.h"
#include "../../Common/BurnMailUriHelper.h"
#include "../../Common/QrCodeHelper.h"
#if defined(Q_OS_WIN)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include "../../Windows/Common/UiSwitcher.h"
#elif defined(Q_OS_LINUX)
#  include "../Common/LinuxUiSwitcher.h"
#endif

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCloseEvent>
#include <QDateTime>
#include <QDesktopServices>
#if defined(Q_OS_LINUX)
#include <QDBusConnection>
#include <QDBusMessage>
#endif
#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QRadioButton>
#include <QSettings>
#include <QShortcut>
#include <QStatusBar>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <thread>

namespace BurnMail::QtBreeze {
namespace {

constexpr int kRoleSender  = Qt::UserRole + 1;
constexpr int kRoleSubject = Qt::UserRole + 2;
constexpr int kRoleSnippet = Qt::UserRole + 3;
constexpr int kRoleDate    = Qt::UserRole + 4;
constexpr int kRoleUnread  = Qt::UserRole + 5;
constexpr int kRoleFlagged = Qt::UserRole + 6;
constexpr int kRoleBadge   = Qt::UserRole + 7;

std::string EscapeHtml(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 32);
    for (char c : s) {
        switch (c) {
            case '&':  out += "&amp;"; break;
            case '<':  out += "&lt;"; break;
            case '>':  out += "&gt;"; break;
            case '\n': out += "<br/>"; break;
            case '\r': break;
            default:   out.push_back(c); break;
        }
    }
    return out;
}

QString FormatDateShort(int64_t ms) {
    if (ms <= 0) return {};
    return QDateTime::fromMSecsSinceEpoch(ms).toLocalTime().toString(QStringLiteral("MM/dd HH:mm"));
}

QString FormatDateFull(int64_t ms) {
    if (ms <= 0) return {};
    return QDateTime::fromMSecsSinceEpoch(ms).toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString InitialFor(const std::string& name) {
    QString q = QString::fromUtf8(name.c_str()).trimmed();
    for (QChar ch : q) {
        if (ch != '<' && ch != '"' && !ch.isSpace()) return QString(ch.toUpper());
    }
    return QStringLiteral("B");
}

QString SvgForFolderRole(bm_folder_role_t role) {
    switch (role) {
        case BM_FOLDER_ALL:     return BreezeSvg::AllMail;
        case BM_FOLDER_INBOX:   return BreezeSvg::Inbox;
        case BM_FOLDER_SENT:    return BreezeSvg::Sent;
        case BM_FOLDER_DRAFTS:  return BreezeSvg::Compose;
        case BM_FOLDER_TRASH:   return BreezeSvg::Trash;
        case BM_FOLDER_ARCHIVE: return BreezeSvg::Archive;
        case BM_FOLDER_JUNK:    return BreezeSvg::Junk;
        default:                return BreezeSvg::Folder;
    }
}

// Custom KDE Breeze message row painter (4px hover/selection frame, 3px Plasma Blue unread bar, star badge)
class BreezeMessageDelegate : public QStyledItemDelegate {
public:
    BreezeMessageDelegate(bool* dark, int* accent_idx, QObject* parent = nullptr)
        : QStyledItemDelegate(parent), dark_(dark), accent_idx_(accent_idx) {}

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& idx) const override {
        bool has_badge = !idx.data(kRoleBadge).toString().isEmpty();
        return QSize(240, has_badge ? 84 : 74);
    }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& idx) const override {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);

        const auto c = MakeBreezeColors(*dark_, *accent_idx_);
        bool selected = (opt.state & QStyle::State_Selected) != 0;
        bool hovered  = (opt.state & QStyle::State_MouseOver) != 0;
        bool unread   = idx.data(kRoleUnread).toBool();
        bool flagged  = idx.data(kRoleFlagged).toBool();

        QRectF r = opt.rect.adjusted(4, 2, -4, -2);
        if (selected) {
            p->setPen(QPen(c.accent, 1.0));
            p->setBrush(c.selected_tint);
            p->drawRoundedRect(r, 4.0, 4.0);
        } else if (hovered) {
            p->setPen(QPen(c.accent, 1.0));
            p->setBrush(c.hover_tint);
            p->drawRoundedRect(r, 4.0, 4.0);
        } else {
            p->fillRect(opt.rect, c.view_bg);
        }

        // Bottom hairline divider
        if (!selected && !hovered) {
            QColor div = c.border;
            div.setAlpha(c.dark ? 90 : 110);
            p->setPen(div);
            p->drawLine(opt.rect.left() + 12, opt.rect.bottom(), opt.rect.right() - 12, opt.rect.bottom());
        }

        // 3px KDE Breeze Accent unread indicator pill
        if (unread) {
            p->setPen(Qt::NoPen);
            p->setBrush(c.accent);
            p->drawRoundedRect(QRectF(r.left() + 3, r.top() + 8, 3.0, r.height() - 16), 1.5, 1.5);
        }

        QString sender  = idx.data(kRoleSender).toString();
        QString subject = idx.data(kRoleSubject).toString();
        QString snippet = idx.data(kRoleSnippet).toString();
        QString date_s  = idx.data(kRoleDate).toString();
        QString badge   = idx.data(kRoleBadge).toString();

        qreal lx = r.left() + 14.0;
        qreal rx = r.right() - 10.0;

        QFont f_date = opt.font;
        f_date.setPointSizeF(8.5);
        QFontMetrics fm_date(f_date);
        int date_w = fm_date.horizontalAdvance(date_s);

        QFont f_sender = opt.font;
        f_sender.setPointSizeF(9.8);
        f_sender.setBold(unread);
        p->setFont(f_sender);
        p->setPen(c.text);
        int sender_right = static_cast<int>(rx - date_w - (flagged ? 22 : 8));
        QString sender_el = QFontMetrics(f_sender).elidedText(sender, Qt::ElideRight, std::max(40, sender_right - static_cast<int>(lx)));
        p->drawText(QRectF(lx, r.top() + 6, sender_right - lx, 20), Qt::AlignVCenter | Qt::AlignLeft, sender_el);

        if (flagged) {
            QIcon star = MakeBreezeSvgIcon(BreezeSvg::StarOn, c.accent, 14);
            star.paint(p, QRect(static_cast<int>(rx - date_w - 19), static_cast<int>(r.top() + 9), 14, 14));
        }

        p->setFont(f_date);
        p->setPen(c.muted);
        p->drawText(QRectF(rx - date_w - 2, r.top() + 7, date_w + 2, 18), Qt::AlignVCenter | Qt::AlignRight, date_s);

        QFont f_subj = opt.font;
        f_subj.setPointSizeF(9.3);
        f_subj.setBold(unread);
        p->setFont(f_subj);
        p->setPen(unread ? c.accent : c.text);
        QString subj_el = QFontMetrics(f_subj).elidedText(subject, Qt::ElideRight, std::max(40, static_cast<int>(rx - lx)));
        p->drawText(QRectF(lx, r.top() + 26, rx - lx, 19), Qt::AlignVCenter | Qt::AlignLeft, subj_el);

        QFont f_snip = opt.font;
        f_snip.setPointSizeF(8.8);
        p->setFont(f_snip);
        p->setPen(c.muted);
        QString snip_el = QFontMetrics(f_snip).elidedText(snippet, Qt::ElideRight, std::max(40, static_cast<int>(rx - lx)));
        p->drawText(QRectF(lx, r.top() + 46, rx - lx, 18), Qt::AlignVCenter | Qt::AlignLeft, snip_el);

        if (!badge.isEmpty()) {
            QFont f_b = opt.font;
            f_b.setPointSizeF(8.0);
            p->setFont(f_b);
            p->setPen(c.accent);
            p->drawText(QRectF(lx, r.top() + 63, rx - lx, 15), Qt::AlignVCenter | Qt::AlignLeft, badge);
        }

        p->restore();
    }

private:
    bool* dark_;
    int*  accent_idx_;
};

} // namespace

BreezeWindow::BreezeWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("BurnMail — KDE Breeze"));
    setWindowIcon(MakeBurnMailLogoIcon(32));
    resize(1280, 820);

    LoadSettings();
    BuildUi();
    WireShortcuts();
    ApplyTheme();
    SetupSystemTray();

    accounts_ = LoadAccountsFromVault();
    bool direct = !accounts_.empty() && accounts_.front().direct_proxy;
    EnsureClientOpen(direct);
    for (const auto& acc : accounts_) RegisterAccountInCore(acc);
    RebuildNavTree();
    UpdateActionState();
    UpdateStatusBar();

    auto_refresh_timer_ = new QTimer(this);
    connect(auto_refresh_timer_, &QTimer::timeout, this, [this]() {
        if (!syncing_ && client_ && !accounts_.empty()) {
            SyncCurrentViewAsync();
        }
    });
    ConfigureAutoRefreshTimer(BurnMail::UiCommon::LoadAutoRefreshMinutes(), false);

    if (!accounts_.empty()) {
        status_text_ = QStringLiteral("Connecting...");
        UpdateStatusBar();
        for (const auto& acc : accounts_) {
            RefreshAccountFoldersAsync(acc.account_id, false);
            RefreshAccountFoldersAsync(acc.account_id, true);
        }
        RefreshMessageList();
        if (messages_.empty()) SyncCurrentViewAsync();
    } else {
        ShowToast(QStringLiteral("Welcome to BurnMail Breeze"),
                  QStringLiteral("Click Configure in the top-right to connect your mail account."));
    }
}

BreezeWindow::~BreezeWindow() {
    if (tray_icon_) {
        tray_icon_->hide();
    }
    idle_watch_.StopAll();
    if (client_) {
        bm_client_destroy(client_);
        client_ = nullptr;
    }
}

void BreezeWindow::BuildUi() {
    auto* central = new QWidget(this);
    auto* root_vl = new QVBoxLayout(central);
    root_vl->setContentsMargins(0, 0, 0, 0);
    root_vl->setSpacing(0);

    // 1. KDE Plasma 6 Header Area (Toolbar)
    header_bar_ = new QWidget(central);
    header_bar_->setObjectName(QStringLiteral("BreezeHeaderBar"));
    header_bar_->setFixedHeight(46);
    auto* hdr_hl = new QHBoxLayout(header_bar_);
    hdr_hl->setContentsMargins(10, 6, 10, 6);
    hdr_hl->setSpacing(4);

    auto* logo_lbl = new QLabel(header_bar_);
    logo_lbl->setPixmap(MakeBurnMailLogoIcon(22).pixmap(22, 22));
    logo_lbl->setContentsMargins(2, 0, 6, 0);
    hdr_hl->addWidget(logo_lbl);

    btn_new_mail_ = new QPushButton(QStringLiteral("New Mail"), header_bar_);
    btn_new_mail_->setProperty("breezePrimary", true);
    btn_new_mail_->setCursor(Qt::PointingHandCursor);
    connect(btn_new_mail_, &QPushButton::clicked, this, [this]() { OpenCompose(true); });
    hdr_hl->addWidget(btn_new_mail_);

    auto make_tb = [&](const QString& text) {
        auto* b = new QToolButton(header_bar_);
        b->setText(text);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize(QSize(16, 16));
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };

    btn_sync_  = make_tb(QStringLiteral("Sync"));
    btn_reply_ = make_tb(QStringLiteral("Reply"));
    btn_read_  = make_tb(QStringLiteral("Read"));
    btn_flag_  = make_tb(QStringLiteral("Flag"));

    connect(btn_sync_,  &QToolButton::clicked, this, [this]() { SyncCurrentViewAsync(); });
    connect(btn_reply_, &QToolButton::clicked, this, [this]() { OpenInlineReply(!inline_reply_open_); });
    connect(btn_read_,  &QToolButton::clicked, this, [this]() { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); });
    connect(btn_flag_,  &QToolButton::clicked, this, [this]() { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_FLAGGED); });

    hdr_hl->addWidget(btn_sync_);
    auto* sep = new QFrame(header_bar_);
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedHeight(22);
    hdr_hl->addWidget(sep);
    hdr_hl->addWidget(btn_reply_);
    hdr_hl->addWidget(btn_read_);
    hdr_hl->addWidget(btn_flag_);
    hdr_hl->addStretch(1);

    le_search_ = new QLineEdit(header_bar_);
    le_search_->setPlaceholderText(QStringLiteral("Search messages (Ctrl+F)"));
    le_search_->setClearButtonEnabled(true);
    le_search_->setFixedWidth(240);
    connect(le_search_, &QLineEdit::textChanged, this, [this]() { RefreshMessageList(); });
    hdr_hl->addWidget(le_search_);

    btn_theme_    = make_tb(QStringLiteral("Dark"));
    btn_settings_ = make_tb(QStringLiteral("Configure"));
    connect(btn_theme_, &QToolButton::clicked, this, [this]() {
        dark_mode_ = !dark_mode_;
        ApplyTheme();
        SaveSettings();
    });
    connect(btn_settings_, &QToolButton::clicked, this, [this]() { OpenSettingsDialog(); });
    hdr_hl->addWidget(btn_theme_);
    hdr_hl->addWidget(btn_settings_);

    root_vl->addWidget(header_bar_);

    // 2. Main 3-Pane KDE Breeze Splitter
    splitter_ = new QSplitter(Qt::Horizontal, central);
    splitter_->setHandleWidth(1);
    splitter_->setChildrenCollapsible(false);

    // Pane 1: Folder Navigation Tree
    nav_tree_ = new QTreeWidget(splitter_);
    nav_tree_->setObjectName(QStringLiteral("BreezeNavTree"));
    nav_tree_->setHeaderHidden(true);
    nav_tree_->setRootIsDecorated(false);
    nav_tree_->setItemsExpandable(false);
    nav_tree_->setIndentation(0);
    nav_tree_->setIconSize(QSize(16, 16));
    nav_tree_->setMinimumWidth(180);
    connect(nav_tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem* cur, QTreeWidgetItem*) {
        if (updating_ui_ || !cur) return;
        bool is_acc = cur->data(0, Qt::UserRole + 10).toBool();
        if (is_acc) return;
        active_nav_.is_unified = cur->data(0, Qt::UserRole + 11).toBool();
        active_nav_.account_id = cur->data(0, Qt::UserRole + 12).toString().toStdString();
        active_nav_.folder_id  = cur->data(0, Qt::UserRole + 13).toString().toStdString();
        active_nav_.label      = cur->text(0);
        lbl_folder_title_->setText(active_nav_.label);
        RefreshMessageList();
        UpdateStatusBar();
    });

    // Pane 2: Message List Pane
    auto* list_pane = new QWidget(splitter_);
    list_pane->setMinimumWidth(260);
    auto* list_vl = new QVBoxLayout(list_pane);
    list_vl->setContentsMargins(0, 0, 0, 0);
    list_vl->setSpacing(0);

    auto* list_hdr = new QWidget(list_pane);
    auto* list_hdr_vl = new QVBoxLayout(list_hdr);
    list_hdr_vl->setContentsMargins(12, 10, 12, 8);
    list_hdr_vl->setSpacing(6);

    lbl_folder_title_ = new QLabel(QStringLiteral("All Inboxes"), list_hdr);
    QFont ft = lbl_folder_title_->font();
    ft.setPointSize(13);
    ft.setWeight(QFont::DemiBold);
    lbl_folder_title_->setFont(ft);
    list_hdr_vl->addWidget(lbl_folder_title_);

    auto* filter_hl = new QHBoxLayout();
    filter_hl->setSpacing(4);
    btn_filter_all_    = new QPushButton(QStringLiteral("All"), list_hdr);
    btn_filter_unread_ = new QPushButton(QStringLiteral("Unread"), list_hdr);
    btn_filter_flag_   = new QPushButton(QStringLiteral("Flagged"), list_hdr);
    for (auto* fb : {btn_filter_all_, btn_filter_unread_, btn_filter_flag_}) {
        fb->setCursor(Qt::PointingHandCursor);
        filter_hl->addWidget(fb);
    }
    filter_hl->addStretch(1);
    list_hdr_vl->addLayout(filter_hl);

    auto set_filter = [this](FilterKind fk) {
        filter_ = fk;
        btn_filter_all_->setProperty("breezeChecked", fk == FilterKind::All);
        btn_filter_unread_->setProperty("breezeChecked", fk == FilterKind::Unread);
        btn_filter_flag_->setProperty("breezeChecked", fk == FilterKind::Starred);
        for (auto* fb : {btn_filter_all_, btn_filter_unread_, btn_filter_flag_}) {
            fb->style()->unpolish(fb);
            fb->style()->polish(fb);
        }
        RefreshMessageList();
    };
    connect(btn_filter_all_,    &QPushButton::clicked, this, [set_filter]() { set_filter(FilterKind::All); });
    connect(btn_filter_unread_, &QPushButton::clicked, this, [set_filter]() { set_filter(FilterKind::Unread); });
    connect(btn_filter_flag_,   &QPushButton::clicked, this, [set_filter]() { set_filter(FilterKind::Starred); });
    btn_filter_all_->setProperty("breezeChecked", true);

    list_vl->addWidget(list_hdr);

    sync_progress_ = new QProgressBar(list_pane);
    sync_progress_->setRange(0, 0);
    sync_progress_->setTextVisible(false);
    sync_progress_->setVisible(false);
    list_vl->addWidget(sync_progress_);

    msg_list_ = new QListWidget(list_pane);
    msg_list_->setObjectName(QStringLiteral("BreezeMsgList"));
    msg_list_->setMouseTracking(true);
    msg_list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    msg_list_->setItemDelegate(new BreezeMessageDelegate(&dark_mode_, &accent_idx_, msg_list_));
    connect(msg_list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (updating_ui_ || row < 0) return;
        if (active_nav_.folder_id == "__LOCAL_DRAFTS__") {
            if (static_cast<size_t>(row) < local_drafts_.size()) {
                OpenLocalDraftInCompose(local_drafts_[static_cast<size_t>(row)].draft_id);
            }
            return;
        }
        if (static_cast<size_t>(row) >= messages_.size()) return;
        if (compose_open_) OpenCompose(false);
        OpenInlineReply(false);
        LoadAndShowMessage(messages_[static_cast<size_t>(row)]);
    });
    list_vl->addWidget(msg_list_, 1);

    lbl_empty_list_ = new QLabel(QStringLiteral("No messages in this folder"), list_pane);
    lbl_empty_list_->setAlignment(Qt::AlignCenter);
    lbl_empty_list_->setVisible(false);
    lbl_empty_list_->setContentsMargins(16, 24, 16, 24);
    list_vl->addWidget(lbl_empty_list_, 1);

    // Pane 3: Reading / Compose Stacked Pane
    right_stack_ = new QStackedWidget(splitter_);
    right_stack_->setMinimumWidth(360);

    // Page 0: Empty State
    auto* empty_page = new QWidget(right_stack_);
    auto* empty_vl = new QVBoxLayout(empty_page);
    empty_vl->addStretch(1);
    lbl_empty_icon_ = new QLabel(empty_page);
    lbl_empty_icon_->setAlignment(Qt::AlignCenter);
    auto* empty_title = new QLabel(QStringLiteral("Select a message to read"), empty_page);
    empty_title->setAlignment(Qt::AlignCenter);
    QFont ef = empty_title->font();
    ef.setPointSize(15);
    empty_title->setFont(ef);
    auto* empty_sub = new QLabel(QStringLiteral("Press Ctrl+N to compose  ·  F5 to sync  ·  Configure for KDE Breeze theme"), empty_page);
    empty_sub->setAlignment(Qt::AlignCenter);
    empty_sub->setWordWrap(true);
    empty_sub->setContentsMargins(24, 0, 24, 0);
    empty_vl->addWidget(lbl_empty_icon_);
    empty_vl->addSpacing(8);
    empty_vl->addWidget(empty_title);
    empty_vl->addSpacing(4);
    empty_vl->addWidget(empty_sub);
    empty_vl->addStretch(1);
    right_stack_->addWidget(empty_page);

    // Page 1: Active Message Reading View
    auto* read_page = new QWidget(right_stack_);
    auto* read_vl = new QVBoxLayout(read_page);
    read_vl->setContentsMargins(16, 14, 16, 14);
    read_vl->setSpacing(10);

    read_header_card_ = new QFrame(read_page);
    read_header_card_->setFrameShape(QFrame::StyledPanel);
    auto* rh_vl = new QVBoxLayout(read_header_card_);
    rh_vl->setContentsMargins(14, 12, 14, 12);
    rh_vl->setSpacing(8);

    lbl_read_subject_ = new QLabel(read_header_card_);
    QFont sf = lbl_read_subject_->font();
    sf.setPointSize(15);
    sf.setWeight(QFont::DemiBold);
    lbl_read_subject_->setFont(sf);
    lbl_read_subject_->setWordWrap(true);
    rh_vl->addWidget(lbl_read_subject_);

    auto* meta_hl = new QHBoxLayout();
    meta_hl->setSpacing(10);
    lbl_read_avatar_ = new QLabel(QStringLiteral("B"), read_header_card_);
    lbl_read_avatar_->setFixedSize(36, 36);
    lbl_read_avatar_->setAlignment(Qt::AlignCenter);
    meta_hl->addWidget(lbl_read_avatar_);

    auto* sender_vl = new QVBoxLayout();
    sender_vl->setSpacing(1);
    lbl_read_sender_ = new QLabel(read_header_card_);
    QFont sbf = lbl_read_sender_->font();
    sbf.setBold(true);
    lbl_read_sender_->setFont(sbf);
    lbl_read_email_ = new QLabel(read_header_card_);
    sender_vl->addWidget(lbl_read_sender_);
    sender_vl->addWidget(lbl_read_email_);
    meta_hl->addLayout(sender_vl, 1);

    lbl_read_date_ = new QLabel(read_header_card_);
    meta_hl->addWidget(lbl_read_date_, 0, Qt::AlignTop);
    rh_vl->addLayout(meta_hl);
    read_vl->addWidget(read_header_card_);

    // Received Attachments Chip Bar
    read_att_bar_ = new QScrollArea(read_page);
    read_att_bar_->setWidgetResizable(true);
    read_att_bar_->setFrameShape(QFrame::NoFrame);
    read_att_bar_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    read_att_bar_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    read_att_bar_->setFixedHeight(38);
    read_att_bar_->setVisible(false);
    auto* read_att_inner = new QWidget(read_att_bar_);
    read_att_layout_ = new QHBoxLayout(read_att_inner);
    read_att_layout_->setContentsMargins(0, 2, 0, 2);
    read_att_layout_->setSpacing(6);
    read_att_layout_->addStretch(1);
    read_att_bar_->setWidget(read_att_inner);
    read_vl->addWidget(read_att_bar_);

    // Inline Quick Reply Card
    inline_reply_card_ = new QFrame(read_page);
    inline_reply_card_->setVisible(false);
    auto* ir_vl = new QVBoxLayout(inline_reply_card_);
    ir_vl->setContentsMargins(12, 10, 12, 10);
    ir_vl->setSpacing(6);
    auto* ir_top = new QHBoxLayout();
    lbl_inline_reply_ = new QLabel(QStringLiteral("Quick reply (Markdown enabled · Ctrl+Enter to send)"), inline_reply_card_);
    btn_inline_send_  = new QPushButton(QStringLiteral("Send"), inline_reply_card_);
    btn_inline_send_->setProperty("breezePrimary", true);
    auto* btn_ir_disc = new QPushButton(QStringLiteral("Discard"), inline_reply_card_);
    btn_ir_disc->setProperty("breezeFlat", false);
    connect(btn_ir_disc, &QPushButton::clicked, this, [this]() { OpenInlineReply(false); });
    connect(btn_inline_send_, &QPushButton::clicked, this, [this]() {
        if (sending_ || !has_active_msg_) return;
        std::string subj = active_msg_.subject;
        if (subj.rfind("Re:", 0) != 0 && subj.rfind("RE:", 0) != 0) subj = "Re: " + subj;
        SendMailAsync(active_msg_.account_id, active_msg_.from_email, subj,
                      te_inline_reply_->toPlainText().toStdString(), active_msg_.message_id, true, true);
    });
    ir_top->addWidget(lbl_inline_reply_, 1);
    ir_top->addWidget(btn_inline_send_);
    ir_top->addWidget(btn_ir_disc);
    ir_vl->addLayout(ir_top);

    te_inline_reply_ = new QPlainTextEdit(inline_reply_card_);
    te_inline_reply_->setFixedHeight(88);
    te_inline_reply_->setPlaceholderText(QStringLiteral("Write your reply in Markdown..."));
    ir_vl->addWidget(te_inline_reply_);
    read_vl->addWidget(inline_reply_card_);

    // Direct QPainter litehtml body viewer
    body_scroll_ = new QScrollArea(read_page);
    body_scroll_->setWidgetResizable(false);
    body_scroll_->setFrameShape(QFrame::StyledPanel);
    html_view_ = new QtHtmlWidget(body_scroll_);
    connect(html_view_, &QtHtmlWidget::linkActivated, this, [this](const QString& url) {
        QDesktopServices::openUrl(QUrl(url));
        ShowToast(QStringLiteral("Opened Link"), url);
    });
    body_scroll_->setWidget(html_view_);
    read_vl->addWidget(body_scroll_, 1);
    right_stack_->addWidget(read_page);

    // Page 2: Full Compose View
    auto* comp_page = new QWidget(right_stack_);
    auto* comp_vl = new QVBoxLayout(comp_page);
    comp_vl->setContentsMargins(16, 12, 16, 14);
    comp_vl->setSpacing(8);

    auto* comp_bar = new QHBoxLayout();
    comp_bar->setSpacing(6);
    btn_comp_send_    = new QPushButton(QStringLiteral("Send"), comp_page);
    btn_comp_send_->setProperty("breezePrimary", true);
    auto* btn_comp_save_draft = new QPushButton(QStringLiteral("Save Draft"), comp_page);
    btn_comp_save_draft->setProperty("breezeFlat", false);
    auto* btn_comp_disc = new QPushButton(QStringLiteral("Discard"), comp_page);
    btn_comp_disc->setProperty("breezeFlat", false);
    btn_comp_attach_  = new QPushButton(QStringLiteral("Attach"), comp_page);
    btn_comp_attach_->setProperty("breezeFlat", false);
    btn_comp_md_      = new QPushButton(QStringLiteral("Markdown: On"), comp_page);
    btn_comp_md_->setProperty("breezeChecked", true);
    btn_comp_write_   = new QPushButton(QStringLiteral("Write"), comp_page);
    btn_comp_write_->setProperty("breezeChecked", true);
    btn_comp_preview_ = new QPushButton(QStringLiteral("Preview"), comp_page);
    btn_comp_preview_->setProperty("breezeFlat", false);

    connect(btn_comp_save_draft, &QPushButton::clicked, this, [this]() { SaveCurrentDraft(); });
    connect(btn_comp_disc,   &QPushButton::clicked, this, [this]() {
        if (!active_draft_id_.empty() && client_) {
            BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
            active_draft_id_.clear();
            RebuildNavTree();
            if (active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
        }
        OpenCompose(false);
    });
    connect(btn_comp_attach_, &QPushButton::clicked, this, [this]() { PickComposeAttachments(); });
    connect(btn_comp_md_, &QPushButton::clicked, this, [this]() {
        compose_markdown_ = !compose_markdown_;
        btn_comp_md_->setText(compose_markdown_ ? QStringLiteral("Markdown: On") : QStringLiteral("Markdown: Off"));
        btn_comp_md_->setProperty("breezeChecked", compose_markdown_);
        btn_comp_md_->style()->unpolish(btn_comp_md_);
        btn_comp_md_->style()->polish(btn_comp_md_);
        if (compose_preview_) UpdateComposePreview();
    });
    connect(btn_comp_write_, &QPushButton::clicked, this, [this]() {
        compose_preview_ = false;
        comp_body_stack_->setCurrentIndex(0);
        btn_comp_write_->setProperty("breezeChecked", true);
        btn_comp_preview_->setProperty("breezeChecked", false);
        for (auto* b : {btn_comp_write_, btn_comp_preview_}) { b->style()->unpolish(b); b->style()->polish(b); }
    });
    connect(btn_comp_preview_, &QPushButton::clicked, this, [this]() {
        compose_preview_ = true;
        comp_body_stack_->setCurrentIndex(1);
        btn_comp_write_->setProperty("breezeChecked", false);
        btn_comp_preview_->setProperty("breezeChecked", true);
        for (auto* b : {btn_comp_write_, btn_comp_preview_}) { b->style()->unpolish(b); b->style()->polish(b); }
        UpdateComposePreview();
    });
    connect(btn_comp_send_, &QPushButton::clicked, this, [this]() {
        if (sending_ || accounts_.empty()) return;
        int fi = std::max(0, cb_comp_from_->currentIndex());
        const auto& from = accounts_[static_cast<size_t>(fi % static_cast<int>(accounts_.size()))];
        SendMailAsync(from.account_id, le_comp_to_->text().toStdString(),
                      le_comp_subj_->text().toStdString(), te_comp_body_->toPlainText().toStdString(),
                      "", false, compose_markdown_);
    });

    comp_bar->addWidget(btn_comp_send_);
    comp_bar->addWidget(btn_comp_save_draft);
    comp_bar->addWidget(btn_comp_disc);
    comp_bar->addWidget(btn_comp_attach_);
    comp_bar->addSpacing(8);
    comp_bar->addWidget(btn_comp_md_);
    comp_bar->addWidget(btn_comp_write_);
    comp_bar->addWidget(btn_comp_preview_);
    comp_bar->addStretch(1);
    comp_vl->addLayout(comp_bar);

    auto* comp_form = new QFormLayout();
    comp_form->setSpacing(6);
    cb_comp_from_ = new QComboBox(comp_page);
    le_comp_to_   = new QLineEdit(comp_page);
    le_comp_to_->setPlaceholderText(QStringLiteral("recipient@example.com"));
    le_comp_subj_ = new QLineEdit(comp_page);
    le_comp_subj_->setPlaceholderText(QStringLiteral("Add a subject"));
    comp_form->addRow(QStringLiteral("From:"), cb_comp_from_);
    comp_form->addRow(QStringLiteral("To:"), le_comp_to_);
    comp_form->addRow(QStringLiteral("Subject:"), le_comp_subj_);
    comp_vl->addLayout(comp_form);

    // Compose Attachments Chip Bar
    comp_att_bar_ = new QScrollArea(comp_page);
    comp_att_bar_->setWidgetResizable(true);
    comp_att_bar_->setFrameShape(QFrame::NoFrame);
    comp_att_bar_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    comp_att_bar_->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    comp_att_bar_->setFixedHeight(38);
    comp_att_bar_->setVisible(false);
    auto* comp_att_inner = new QWidget(comp_att_bar_);
    comp_att_layout_ = new QHBoxLayout(comp_att_inner);
    comp_att_layout_->setContentsMargins(0, 2, 0, 2);
    comp_att_layout_->setSpacing(6);
    comp_att_layout_->addStretch(1);
    comp_att_bar_->setWidget(comp_att_inner);
    comp_vl->addWidget(comp_att_bar_);

    comp_body_stack_ = new QStackedWidget(comp_page);
    te_comp_body_ = new QPlainTextEdit(comp_body_stack_);
    te_comp_body_->setPlaceholderText(QStringLiteral("Write in GFM Markdown, LaTeX, or Typst (#import/#set)... (Ctrl+Space LSP, Ctrl+Enter send)"));
    lsp_debounce_ = new QTimer(this);
    lsp_debounce_->setSingleShot(true);
    lsp_debounce_->setInterval(300);
    connect(lsp_debounce_, &QTimer::timeout, this, &BreezeWindow::ScheduleComposeLspSync);
    connect(te_comp_body_, &QPlainTextEdit::textChanged, this, [this]() {
        if (compose_open_ && compose_markdown_) lsp_debounce_->start();
    });
    auto* sc_lsp = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Space), te_comp_body_);
    sc_lsp->setContext(Qt::WidgetShortcut);
    connect(sc_lsp, &QShortcut::activated, this, &BreezeWindow::TriggerComposeCompletion);

    preview_scroll_ = new QScrollArea(comp_body_stack_);
    preview_scroll_->setWidgetResizable(false);
    preview_view_ = new QtHtmlWidget(preview_scroll_);
    preview_scroll_->setWidget(preview_view_);
    comp_body_stack_->addWidget(te_comp_body_);
    comp_body_stack_->addWidget(preview_scroll_);
    comp_vl->addWidget(comp_body_stack_, 1);

    lbl_comp_lsp_ = new QLabel(QStringLiteral("LSP (ready) · Ctrl+Space complete · Ctrl+Enter send"), comp_page);
    lbl_comp_lsp_->setStyleSheet(QStringLiteral("font-size: 11px; opacity: 0.75;"));
    comp_vl->addWidget(lbl_comp_lsp_);
    right_stack_->addWidget(comp_page);

    splitter_->addWidget(nav_tree_);
    splitter_->addWidget(list_pane);
    splitter_->addWidget(right_stack_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 0);
    splitter_->setStretchFactor(2, 1);

    QSettings st(QStringLiteral("BurnMail"), QStringLiteral("QtBreeze"));
    QList<int> sizes = {
        st.value(QStringLiteral("navWidth"), 232).toInt(),
        st.value(QStringLiteral("listWidth"), 340).toInt(),
        708
    };
    splitter_->setSizes(sizes);
    connect(splitter_, &QSplitter::splitterMoved, this, [this](int, int) {
        RelayoutActiveHtml();
    });

    root_vl->addWidget(splitter_, 1);
    setCentralWidget(central);

    // 3. KDE Breeze Status Bar
    lbl_status_left_  = new QLabel(QStringLiteral("Ready"), this);
    lbl_status_right_ = new QLabel(this);
    statusBar()->addWidget(lbl_status_left_, 1);
    statusBar()->addPermanentWidget(lbl_status_right_);

    // 4. Floating Kirigami-style Passive Notification Toast
    toast_frame_ = new QFrame(this);
    toast_frame_->setVisible(false);
    toast_frame_->setFixedWidth(320);
    auto* toast_vl = new QVBoxLayout(toast_frame_);
    toast_vl->setContentsMargins(14, 10, 14, 10);
    toast_vl->setSpacing(2);
    lbl_toast_title_ = new QLabel(toast_frame_);
    QFont ttf = lbl_toast_title_->font();
    ttf.setBold(true);
    lbl_toast_title_->setFont(ttf);
    lbl_toast_body_ = new QLabel(toast_frame_);
    lbl_toast_body_->setWordWrap(true);
    toast_vl->addWidget(lbl_toast_title_);
    toast_vl->addWidget(lbl_toast_body_);

    toast_timer_ = new QTimer(this);
    toast_timer_->setSingleShot(true);
    toast_timer_->setInterval(3200);
    connect(toast_timer_, &QTimer::timeout, toast_frame_, &QWidget::hide);
}

void BreezeWindow::WireShortcuts() {
    auto add_sc = [&](const QKeySequence& seq, auto fn) {
        auto* sc = new QShortcut(seq, this);
        connect(sc, &QShortcut::activated, this, fn);
    };
    add_sc(QKeySequence(Qt::CTRL | Qt::Key_N), [this]() { OpenCompose(true); });
    add_sc(QKeySequence(Qt::CTRL | Qt::Key_F), [this]() { le_search_->setFocus(); le_search_->selectAll(); });
    add_sc(QKeySequence(Qt::CTRL | Qt::Key_R), [this]() { if (has_active_msg_) OpenInlineReply(true); });
    add_sc(QKeySequence(Qt::CTRL | Qt::Key_Q), [this]() { if (has_active_msg_) ToggleMessageFlag(active_msg_, BM_FLAG_SEEN); });
    add_sc(QKeySequence(Qt::Key_F5),           [this]() { SyncCurrentViewAsync(); });
    add_sc(QKeySequence(Qt::Key_Escape), [this]() {
        if (inline_reply_open_) OpenInlineReply(false);
        else if (compose_open_) OpenCompose(false);
    });
    add_sc(QKeySequence(Qt::CTRL | Qt::Key_Return), [this]() {
        if (sending_) return;
        if (compose_open_) btn_comp_send_->click();
        else if (inline_reply_open_) btn_inline_send_->click();
    });
}

void BreezeWindow::ApplyTheme() {
    ApplyKdeBreezeStyle(*qApp, dark_mode_, accent_idx_);
    const auto c = MakeBreezeColors(dark_mode_, accent_idx_);

    read_header_card_->setStyleSheet(QStringLiteral(
        "QFrame { background-color: %1; border: 1px solid %2; border-radius: 4px; }"
    ).arg(c.view_bg.name(), c.border.name()));

    inline_reply_card_->setStyleSheet(QStringLiteral(
        "QFrame { background-color: %1; border: 1px solid %2; border-radius: 4px; }"
    ).arg(c.alt_bg.name(), c.accent.name()));

    lbl_read_avatar_->setStyleSheet(QStringLiteral(
        "QLabel { background-color: %1; color: #FFFFFF; border-radius: 18px; font-weight: 700; font-size: 14px; border: none; }"
    ).arg(c.accent.name()));

    lbl_read_email_->setStyleSheet(QStringLiteral("QLabel { color: %1; border: none; }").arg(c.muted.name()));
    lbl_read_date_->setStyleSheet(QStringLiteral("QLabel { color: %1; border: none; }").arg(c.muted.name()));
    lbl_read_subject_->setStyleSheet(QStringLiteral("QLabel { border: none; }"));
    lbl_read_sender_->setStyleSheet(QStringLiteral("QLabel { border: none; }"));

    toast_frame_->setStyleSheet(QStringLiteral(
        "QFrame { background-color: %1; border: 1px solid %2; border-left: 4px solid %3; border-radius: 4px; }"
        "QLabel { border: none; }"
    ).arg(c.view_bg.name(), c.border.name(), c.accent.name()));

    btn_theme_->setText(dark_mode_ ? QStringLiteral("Light") : QStringLiteral("Dark"));
    RefreshIcons();
    RebuildNavTree();
    msg_list_->viewport()->update();
    UpdateStatusBar();
}

void BreezeWindow::RefreshIcons() {
    const auto c = MakeBreezeColors(dark_mode_, accent_idx_);
    btn_new_mail_->setIcon(MakeBreezeSvgIcon(BreezeSvg::Compose, QColor("#FFFFFF"), 16));
    btn_sync_->setIcon(MakeBreezeSvgIcon(BreezeSvg::Sync, c.text, 16));
    btn_reply_->setIcon(MakeBreezeSvgIcon(BreezeSvg::Reply, has_active_msg_ ? c.text : c.muted, 16));

    bool seen    = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;
    btn_read_->setIcon(MakeBreezeSvgIcon(seen ? BreezeSvg::MailClose : BreezeSvg::MailOpen, has_active_msg_ ? c.text : c.muted, 16));
    btn_flag_->setIcon(MakeBreezeSvgIcon(starred ? BreezeSvg::StarOn : BreezeSvg::StarOff, has_active_msg_ ? c.text : c.muted, 16));

    btn_theme_->setIcon(MakeBreezeSvgIcon(dark_mode_ ? BreezeSvg::Sun : BreezeSvg::Moon, c.text, 16));
    btn_settings_->setIcon(MakeBreezeSvgIcon(BreezeSvg::Settings, c.text, 16));
    lbl_empty_icon_->setPixmap(MakeBreezeSvgIcon(BreezeSvg::MailClose, c.muted, 44).pixmap(44, 44));
}

void BreezeWindow::UpdateStatusBar() {
    lbl_status_left_->setText(QStringLiteral("%1  |  %2 (%3)")
        .arg(status_text_, active_nav_.label)
        .arg(messages_.size()));
    const auto& ac = kBreezeAccents[std::clamp(accent_idx_, 0, kBreezeAccentCount - 1)];
    lbl_status_right_->setText(QStringLiteral("KDE Breeze %1 (%2)  |  %3 %4")
        .arg(dark_mode_ ? QStringLiteral("Dark") : QStringLiteral("Light"))
        .arg(QString::fromUtf8(ac.name))
        .arg(accounts_.size())
        .arg(accounts_.size() == 1 ? QStringLiteral("Account") : QStringLiteral("Accounts")));
}

void BreezeWindow::ShowToast(const QString& title, const QString& body) {
    lbl_toast_title_->setText(title);
    lbl_toast_body_->setText(body);
    toast_frame_->adjustSize();
    PositionToast();
    toast_frame_->show();
    toast_frame_->raise();
    toast_timer_->start();
}

void BreezeWindow::PositionToast() {
    if (!toast_frame_) return;
    int x = width() - toast_frame_->width() - 18;
    int y = height() - toast_frame_->height() - statusBar()->height() - 16;
    toast_frame_->move(std::max(12, x), std::max(54, y));
}

void BreezeWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    PositionToast();
    RelayoutActiveHtml();
}

void BreezeWindow::SetupSystemTray() {
    if (!QSystemTrayIcon::isSystemTrayAvailable()) return;
    qApp->setQuitOnLastWindowClosed(false);

    tray_icon_ = new QSystemTrayIcon(MakeBurnMailLogoIcon(32), this);
    tray_icon_->setToolTip(QStringLiteral("BurnMail — KDE Breeze (IMAP IDLE Active)"));

    auto* menu = new QMenu(this);
    auto* act_open = menu->addAction(QStringLiteral("Open BurnMail"));
    auto* act_sync = menu->addAction(QStringLiteral("Sync Now"));
    menu->addSeparator();
    auto* act_quit = menu->addAction(QStringLiteral("Quit BurnMail"));

    connect(act_open, &QAction::triggered, this, [this]() {
        showNormal();
        raise();
        activateWindow();
    });
    connect(act_sync, &QAction::triggered, this, [this]() {
        SyncCurrentViewAsync();
    });
    connect(act_quit, &QAction::triggered, this, [this]() {
        really_quit_ = true;
        if (tray_icon_) tray_icon_->hide();
        SaveSettings();
        qApp->quit();
    });
    connect(tray_icon_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            if (isVisible() && !isMinimized()) {
                hide();
            } else {
                showNormal();
                raise();
                activateWindow();
            }
        }
    });

    tray_icon_->setContextMenu(menu);
    tray_icon_->show();
}

void BreezeWindow::SendSystemNotification(const QString& title, const QString& body) {
#if defined(Q_OS_LINUX)
    auto bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        QDBusMessage msg = QDBusMessage::createMethodCall(
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("/org/freedesktop/Notifications"),
            QStringLiteral("org.freedesktop.Notifications"),
            QStringLiteral("Notify"));
        QVariantMap hints;
        hints.insert(QStringLiteral("category"), QStringLiteral("email.arrived"));
        hints.insert(QStringLiteral("desktop-entry"), QStringLiteral("top.lincube.BurnMail.Breeze"));
        hints.insert(QStringLiteral("urgency"), static_cast<uchar>(1));
        msg << QStringLiteral("BurnMail")
            << static_cast<quint32>(0)
            << QStringLiteral("mail-unread")
            << title
            << body
            << QStringList()
            << hints
            << static_cast<qint32>(5000);
        if (bus.send(msg)) return;
    }
#endif
    if (tray_icon_ && tray_icon_->isVisible()) {
        tray_icon_->showMessage(title, body, MakeBurnMailLogoIcon(48), 5000);
    }
}

void BreezeWindow::closeEvent(QCloseEvent* event) {
    SaveSettings();
    if (!really_quit_ && tray_icon_ && tray_icon_->isVisible()) {
        event->ignore();
        hide();
        if (!shown_tray_hint_) {
            shown_tray_hint_ = true;
            SendSystemNotification(
                QStringLiteral("BurnMail is running in the background"),
                QStringLiteral("IMAP IDLE stays connected for instant mail. Click the tray icon to reopen."));
        }
        return;
    }
    QMainWindow::closeEvent(event);
}

void BreezeWindow::LoadSettings() {
    QSettings st(QStringLiteral("BurnMail"), QStringLiteral("QtBreeze"));
    dark_mode_  = st.value(QStringLiteral("darkMode"), false).toBool();
    accent_idx_ = std::clamp(st.value(QStringLiteral("accentIdx"), 0).toInt(), 0, kBreezeAccentCount - 1);
}

void BreezeWindow::SaveSettings() const {
    QSettings st(QStringLiteral("BurnMail"), QStringLiteral("QtBreeze"));
    st.setValue(QStringLiteral("darkMode"), dark_mode_);
    st.setValue(QStringLiteral("accentIdx"), accent_idx_);
    if (splitter_ && splitter_->sizes().size() >= 2) {
        st.setValue(QStringLiteral("navWidth"), splitter_->sizes()[0]);
        st.setValue(QStringLiteral("listWidth"), splitter_->sizes()[1]);
    }
}

void BURNMAIL_CALL BreezeWindow::OnTokenRefreshedStatic(const char* account_id, const bm_oauth_tokens_t* new_tokens, void* user_data) {
    BurnMail::UiCommon::PersistRefreshedTokensToVault<SavedAccount>(account_id, new_tokens);
    auto* self = static_cast<BreezeWindow*>(user_data);
    if (!self || !account_id || !new_tokens) return;
    std::string aid = account_id;
    std::string at = (new_tokens->access_token) ? new_tokens->access_token : "";
    std::string rt = (new_tokens->refresh_token) ? new_tokens->refresh_token : "";
    int64_t exp = new_tokens->expires_at_ms;
    QMetaObject::invokeMethod(self, [self, aid, at, rt, exp]() {
        for (auto& a : self->accounts_) {
            if (a.account_id == aid) {
                if (!at.empty()) a.access_token = at;
                if (!rt.empty()) a.refresh_token = rt;
                if (exp > 0) a.token_expires_at_ms = exp;
                break;
            }
        }
    }, Qt::QueuedConnection);
}

void BreezeWindow::ConfigureAutoRefreshTimer(int minutes, bool persist) {
    auto_refresh_minutes_ = BurnMail::UiCommon::NormalizeAutoRefreshMinutes(minutes);
    if (persist) {
        BurnMail::UiCommon::SaveAutoRefreshMinutes(auto_refresh_minutes_);
    }
    if (!auto_refresh_timer_) return;
    auto_refresh_timer_->stop();
    if (auto_refresh_minutes_ > 0) {
        auto_refresh_timer_->setInterval(auto_refresh_minutes_ * 60 * 1000);
        auto_refresh_timer_->start();
    }
}

void BreezeWindow::StartOutlookOAuthFlow(bool direct_proxy, const std::string& hint_email) {
    if (oauth_in_progress_) {
        ShowToast(QStringLiteral("Microsoft Sign-In"), QStringLiteral("Sign-in is already waiting in your browser."));
        return;
    }
    oauth_in_progress_ = true;
    status_text_ = QStringLiteral("Waiting for Microsoft sign-in...");
    UpdateStatusBar();
    ShowToast(QStringLiteral("Sign in with Microsoft"), QStringLiteral("Complete sign-in in your browser to connect Outlook."));

    std::thread([this, direct_proxy, hint_email]() {
        auto res = BurnMail::UiCommon::RunOutlookOAuthSignIn<SavedAccount>(direct_proxy, hint_email);
        QMetaObject::invokeMethod(this, [this, res = std::move(res)]() mutable {
            oauth_in_progress_ = false;
            if (!res.ok) {
                status_text_ = QStringLiteral("Sign-in failed");
                UpdateStatusBar();
                ShowToast(QStringLiteral("Microsoft Sign-In Failed"), QString::fromUtf8(res.error.c_str()));
                return;
            }
            if (!EnsureClientOpen(res.account.direct_proxy)) return;
            for (const auto& ex : accounts_) RegisterAccountInCore(ex);
            if (!RegisterAccountInCore(res.account)) return;

            SaveAccountToVault(res.account);
            bool found = false;
            for (auto& ex : accounts_) {
                if (ex.account_id == res.account.account_id) { ex = res.account; found = true; break; }
            }
            if (!found) accounts_.push_back(res.account);

            RebuildNavTree();
            RefreshAccountFoldersAsync(res.account.account_id, true);
            SyncCurrentViewAsync();
            ShowToast(QStringLiteral("Outlook Connected"), QString::fromUtf8(res.account.email.c_str()));
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::SyncIdleWatchers() {
    idle_watch_.SetCallback([this](const std::string& account_id, const std::string& folder_id, bm_watch_event_kind_t kind) {
        if (kind == BM_WATCH_NEW_MAIL || kind == BM_WATCH_FLAGS_CHANGED) {
            QMetaObject::invokeMethod(this, [this, account_id, folder_id, kind]() {
                if (kind == BM_WATCH_NEW_MAIL) {
                    QString who = QString::fromUtf8(EmailForAccountId(account_id).c_str());
                    QString fld = QString::fromUtf8(folder_id.c_str());
                    SendSystemNotification(
                        QStringLiteral("New Mail in BurnMail"),
                        QStringLiteral("%1 (%2)").arg(who, fld));
                }
                if (!syncing_ && client_ && !accounts_.empty()) {
                    SyncCurrentViewAsync();
                }
            }, Qt::QueuedConnection);
        }
    });
    std::vector<std::string> ids;
    ids.reserve(accounts_.size());
    for (const auto& a : accounts_) ids.push_back(a.account_id);
    idle_watch_.SyncAccounts(client_, ids);
}

bool BreezeWindow::EnsureClientOpen(bool direct_proxy) {
    if (client_ && current_direct_proxy_ == direct_proxy) return true;
    idle_watch_.StopAll();
    if (client_) { bm_client_destroy(client_); client_ = nullptr; }

    bm_client_options_t opts{};
    opts.struct_size        = sizeof(opts);
    opts.db_path            = "burnmail_breeze.db";
    opts.proxy.mode         = direct_proxy ? BM_PROXY_DIRECT : BM_PROXY_SYSTEM;
    opts.on_token_refreshed = &BreezeWindow::OnTokenRefreshedStatic;
    opts.user_data          = this;
    bm_error_t* err         = nullptr;
    if (bm_client_create(&opts, &client_, &err) != BM_OK) {
        ShowToast(QStringLiteral("Core Error"), QString::fromUtf8(err ? err->message : "Failed to initialize core"));
        bm_error_free(err);
        return false;
    }
    current_direct_proxy_ = direct_proxy;
    if (html_view_) html_view_->SetDirectProxy(direct_proxy);
    if (preview_view_) preview_view_->SetDirectProxy(direct_proxy);
    return true;
}

bool BreezeWindow::RegisterAccountInCore(const SavedAccount& acc) {
    if (!client_) return false;
    bm_error_t* err = nullptr;
    if (BurnMail::UiCommon::UpsertAccountToClient(client_, acc, &err) != BM_OK) {
        ShowToast(QStringLiteral("Account Error"), QString::fromUtf8(err ? err->message : "Account upsert failed"));
        bm_error_free(err);
        return false;
    }
    return true;
}

std::string BreezeWindow::EmailForAccountId(const std::string& id) const {
    for (const auto& a : accounts_) if (a.account_id == id) return a.email;
    return id;
}

void BreezeWindow::RebuildNavTree() {
    updating_ui_ = true;
    nav_tree_->clear();
    cb_comp_from_->clear();

    const auto c = MakeBreezeColors(dark_mode_, accent_idx_);
    QTreeWidgetItem* to_select = nullptr;

    SyncIdleWatchers();
    local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
    {
        QString d_lbl = local_drafts_.empty()
            ? QStringLiteral("Local Drafts")
            : QStringLiteral("Local Drafts (%1)").arg(local_drafts_.size());
        auto* local_d = new QTreeWidgetItem(nav_tree_, {d_lbl});
        local_d->setIcon(0, MakeBreezeSvgIcon(BreezeSvg::Compose, c.text, 16));
        local_d->setData(0, Qt::UserRole + 10, false);
        local_d->setData(0, Qt::UserRole + 11, false);
        local_d->setData(0, Qt::UserRole + 12, QString());
        local_d->setData(0, Qt::UserRole + 13, QStringLiteral("__LOCAL_DRAFTS__"));
        if (!active_nav_.is_unified && active_nav_.folder_id == "__LOCAL_DRAFTS__") to_select = local_d;
    }
    if (!accounts_.empty()) {
        auto* unified = new QTreeWidgetItem(nav_tree_, {QStringLiteral("All Inboxes")});
        unified->setIcon(0, MakeBreezeSvgIcon(BreezeSvg::AllMail, c.accent, 16));
        unified->setData(0, Qt::UserRole + 10, false);
        unified->setData(0, Qt::UserRole + 11, true);
        unified->setData(0, Qt::UserRole + 12, QString());
        unified->setData(0, Qt::UserRole + 13, QStringLiteral("INBOX"));
        if (active_nav_.is_unified) to_select = unified;

        for (const auto& acc : accounts_) {
            cb_comp_from_->addItem(QString::fromUtf8(acc.email.c_str()));

            auto* acc_item = new QTreeWidgetItem(nav_tree_, {QString::fromUtf8(acc.email.c_str())});
            acc_item->setData(0, Qt::UserRole + 10, true);
            acc_item->setFlags(Qt::NoItemFlags);
            QFont af = acc_item->font(0);
            af.setBold(true);
            af.setPointSizeF(8.6);
            acc_item->setFont(0, af);
            acc_item->setForeground(0, c.muted);

            auto add_folder = [&](const std::string& fid, const std::string& name, bm_folder_role_t role) {
                auto* fi = new QTreeWidgetItem(nav_tree_, {QString::fromUtf8(name.c_str())});
                fi->setIcon(0, MakeBreezeSvgIcon(SvgForFolderRole(role), c.text, 16));
                fi->setData(0, Qt::UserRole + 10, false);
                fi->setData(0, Qt::UserRole + 11, false);
                fi->setData(0, Qt::UserRole + 12, QString::fromUtf8(acc.account_id.c_str()));
                fi->setData(0, Qt::UserRole + 13, QString::fromUtf8(fid.c_str()));
                if (!active_nav_.is_unified && active_nav_.account_id == acc.account_id && active_nav_.folder_id == fid) {
                    to_select = fi;
                }
            };

            auto it = folders_by_account_.find(acc.account_id);
            if (it != folders_by_account_.end() && !it->second.empty()) {
                for (const auto& f : it->second) add_folder(f.folder_id, f.display_name, f.role);
            } else {
                add_folder("INBOX", "INBOX", BM_FOLDER_INBOX);
            }
        }
    }

    if (to_select) nav_tree_->setCurrentItem(to_select);
    updating_ui_ = false;
}

void BreezeWindow::RefreshAccountFoldersAsync(const std::string& account_id, bool refresh_remote) {
    if (!client_ || account_id.empty()) return;
    std::thread([this, account_id, refresh_remote]() {
        bm_folder_list_t* folders = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_list_folders(client_, account_id.c_str(), refresh_remote, nullptr, &folders, &err);
        std::vector<FolderEntry> entries;
        if (st == BM_OK && folders) {
            for (size_t i = 0; i < folders->count; ++i) {
                FolderEntry fe;
                fe.folder_id    = folders->items[i].folder_id ? folders->items[i].folder_id : "";
                fe.display_name = folders->items[i].display_name ? folders->items[i].display_name : fe.folder_id;
                fe.role         = folders->items[i].role;
                entries.push_back(std::move(fe));
            }
            bm_folder_list_free(folders);
        }
        bm_error_free(err);
        QMetaObject::invokeMethod(this, [this, account_id, st, refresh_remote, entries = std::move(entries)]() mutable {
            if (st != BM_OK || (entries.empty() && !refresh_remote)) return;
            folders_by_account_[account_id] = std::move(entries);
            RebuildNavTree();
            status_text_ = QStringLiteral("Connected");
            UpdateStatusBar();
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::RefreshMessageList() {
    messages_.clear();
    updating_ui_ = true;
    msg_list_->clear();

    if (active_nav_.folder_id == "__LOCAL_DRAFTS__") {
        local_drafts_ = BurnMail::UiCommon::ListLocalDrafts(client_);
        for (const auto& d : local_drafts_) {
            auto* it = new QListWidgetItem(msg_list_);
            it->setData(kRoleSender, d.to.empty() ? QStringLiteral("(No recipient)") : QStringLiteral("To: %1").arg(QString::fromUtf8(d.to.c_str())));
            it->setData(kRoleSubject, d.subject.empty() ? QStringLiteral("(No Subject)") : QString::fromUtf8(d.subject.c_str()));
            QString snip = QString::fromUtf8(d.body.c_str()).replace('\n', ' ').left(100);
            it->setData(kRoleSnippet, snip);
            it->setData(kRoleDate, FormatDateShort(d.updated_ms));
            it->setData(kRoleUnread, false);
            it->setData(kRoleFlagged, false);
            QString badge = QStringLiteral("OFFLINE · %1").arg(QString::fromStdString(d.format).toUpper());
            if (d.attachment_count > 0) badge += QStringLiteral(" · %1 att").arg(d.attachment_count);
            it->setData(kRoleBadge, badge);
        }
        bool empty = local_drafts_.empty();
        msg_list_->setVisible(!empty);
        lbl_empty_list_->setText(QStringLiteral("No offline drafts saved"));
        lbl_empty_list_->setVisible(empty);
        updating_ui_ = false;
        UpdateStatusBar();
        return;
    }
    lbl_empty_list_->setText(QStringLiteral("No messages in this folder"));

    if (client_ && !accounts_.empty()) {
        std::string q = le_search_->text().toStdString();
        bm_message_summary_list_t* list = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = active_nav_.is_unified
            ? bm_query_unified_messages(client_, BM_FOLDER_INBOX, q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err)
            : bm_query_messages(client_, active_nav_.account_id.c_str(), active_nav_.folder_id.c_str(), q.empty() ? nullptr : q.c_str(), 0, 100, &list, &err);
        bm_error_free(err);
        if (st == BM_OK && list) {
            for (size_t i = 0; i < list->count; ++i) {
                const auto& m = list->items[i];
                bool unread  = (m.flags & BM_FLAG_SEEN) == 0;
                bool starred = (m.flags & BM_FLAG_FLAGGED) != 0;
                if (filter_ == FilterKind::Unread  && !unread) continue;
                if (filter_ == FilterKind::Starred && !starred) continue;

                MsgEntry e;
                e.account_id = (m.account_id && m.account_id[0]) ? m.account_id : active_nav_.account_id;
                e.folder_id  = (m.folder_id && m.folder_id[0]) ? m.folder_id : active_nav_.folder_id;
                e.uid        = m.message_uid ? m.message_uid : "";
                e.from_email = m.from.email ? m.from.email : "";
                e.from_name  = (m.from.display_name && m.from.display_name[0]) ? m.from.display_name : e.from_email;
                e.subject    = (m.subject && m.subject[0]) ? m.subject : "(no subject)";
                e.snippet    = m.snippet ? m.snippet : "";
                e.message_id = m.message_id ? m.message_id : "";
                e.date_ms    = m.date_ms;
                e.flags      = m.flags;
                if (has_active_msg_ && active_msg_.account_id == e.account_id
                    && active_msg_.folder_id == e.folder_id && active_msg_.uid == e.uid) {
                    active_msg_.flags = e.flags;
                }
                messages_.push_back(std::move(e));
            }
            bm_message_summary_list_free(list);
        }
    }

    bool show_badge = active_nav_.is_unified && accounts_.size() > 1;
    int selected_row = -1;
    for (size_t i = 0; i < messages_.size(); ++i) {
        const auto& m = messages_[i];
        auto* item = new QListWidgetItem(msg_list_);
        item->setData(kRoleSender,  QString::fromUtf8(m.from_name.c_str()));
        item->setData(kRoleSubject, QString::fromUtf8(m.subject.c_str()));
        item->setData(kRoleSnippet, QString::fromUtf8(m.snippet.c_str()));
        item->setData(kRoleDate,    FormatDateShort(m.date_ms));
        item->setData(kRoleUnread,  (m.flags & BM_FLAG_SEEN) == 0);
        item->setData(kRoleFlagged, (m.flags & BM_FLAG_FLAGGED) != 0);
        item->setData(kRoleBadge,   show_badge ? QString::fromUtf8(EmailForAccountId(m.account_id).c_str()) : QString());
        if (has_active_msg_ && active_msg_.account_id == m.account_id
            && active_msg_.folder_id == m.folder_id && active_msg_.uid == m.uid) {
            selected_row = static_cast<int>(i);
        }
    }

    bool empty = messages_.empty();
    msg_list_->setVisible(!empty);
    lbl_empty_list_->setVisible(empty);
    lbl_empty_list_->setText(accounts_.empty() ? QStringLiteral("No account connected yet") : QStringLiteral("No messages in this folder"));

    if (selected_row >= 0) msg_list_->setCurrentRow(selected_row);
    updating_ui_ = false;
    UpdateActionState();
    UpdateStatusBar();
}

void BreezeWindow::SyncCurrentViewAsync() {
    if (!client_ || accounts_.empty() || syncing_) return;
    syncing_ = true;
    sync_progress_->setVisible(true);
    status_text_ = active_nav_.is_unified ? QStringLiteral("Syncing all inboxes...") : QStringLiteral("Syncing...");
    UpdateStatusBar();

    bool unified = active_nav_.is_unified;
    std::string target_folder = active_nav_.folder_id;
    std::vector<std::string> aids;
    if (unified) for (const auto& a : accounts_) aids.push_back(a.account_id);
    else aids.push_back(active_nav_.account_id);

    std::thread([this, unified, target_folder, aids = std::move(aids)]() {
        QString first_err;
        for (const auto& aid : aids) {
            bm_error_t* err = nullptr;
            bm_status_t st = bm_sync_folder(client_, aid.c_str(), unified ? "INBOX" : target_folder.c_str(), 25, nullptr, nullptr, nullptr, &err);
            if (st != BM_OK && first_err.isEmpty()) first_err = QString::fromUtf8(err ? err->message : "Sync failed");
            bm_error_free(err);
        }
        QMetaObject::invokeMethod(this, [this, first_err]() {
            syncing_ = false;
            sync_progress_->setVisible(false);
            RefreshMessageList();
            if (!first_err.isEmpty()) {
                status_text_ = QStringLiteral("Sync issue");
                ShowToast(QStringLiteral("Sync Warning"), first_err);
            } else {
                status_text_ = QStringLiteral("Up to date");
            }
            UpdateStatusBar();
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::LoadAndShowMessage(const MsgEntry& msg) {
    if (!client_) return;
    bm_message_detail_t* detail = nullptr;
    bm_error_t* err = nullptr;
    if (bm_fetch_message(client_, msg.account_id.c_str(), msg.folder_id.c_str(), msg.uid.c_str(), nullptr, &detail, &err) != BM_OK || !detail) {
        ShowToast(QStringLiteral("Load Failed"), QString::fromUtf8(err ? err->message : "Could not read message"));
        bm_error_free(err);
        return;
    }

    active_msg_ = msg;
    active_msg_.flags = detail->summary.flags;
    if (detail->summary.message_id) active_msg_.message_id = detail->summary.message_id;
    has_active_msg_ = true;

    if (detail->body_html && detail->body_html[0]) {
        active_is_plain_ = false;
        active_html_ = detail->body_html;
        active_plain_.clear();
    } else {
        active_is_plain_ = true;
        active_plain_ = (detail->body_plain && detail->body_plain[0]) ? detail->body_plain : "(empty message)";
        active_html_.clear();
    }
    html_view_->ClearInlineAssets();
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
        bm_client_t* cli = client_;
        QPointer<BreezeWindow> guard(this);
        std::thread([guard, cli, msg, seq, inline_parts = std::move(inline_parts)]() {
            auto assets = BurnMail::UiCommon::FetchInlineCidAttachments(cli, msg.account_id, msg.folder_id, msg.uid, inline_parts);
            if (!assets.empty() && guard) {
                QMetaObject::invokeMethod(guard, [guard, seq, assets = std::move(assets)]() mutable {
                    if (!guard || guard->msg_load_seq_.load(std::memory_order_acquire) != seq) return;
                    guard->html_view_->SetInlineAssets(std::move(assets));
                    guard->RelayoutActiveHtml();
                }, Qt::QueuedConnection);
            }
        }).detach();
    }

    QString fname = QString::fromUtf8(active_msg_.from_name.empty() ? active_msg_.from_email.c_str() : active_msg_.from_name.c_str());
    lbl_read_subject_->setText(QString::fromUtf8(active_msg_.subject.c_str()));
    lbl_read_avatar_->setText(InitialFor(active_msg_.from_name.empty() ? active_msg_.from_email : active_msg_.from_name));
    lbl_read_sender_->setText(fname);
    lbl_read_email_->setText(QString::fromUtf8(active_msg_.from_email.c_str()));
    lbl_read_date_->setText(FormatDateFull(active_msg_.date_ms));
    lbl_inline_reply_->setText(QStringLiteral("Replying to %1 (Markdown enabled · Ctrl+Enter to send)").arg(fname));

    right_stack_->setCurrentIndex(1);

    std::string html = active_html_;
    if (active_is_plain_) {
        html = "<html><body style='background:#ffffff;color:#232629;font-family:Noto Sans,Segoe UI;font-size:14px;line-height:1.65;margin:0'>"
             + EscapeHtml(active_plain_) + "</body></html>";
    }
    float vp_w = static_cast<float>(std::max(300, body_scroll_->viewport()->width()));
    html_view_->LoadHtml(html, vp_w);
    UpdateActionState();
}

void BreezeWindow::RelayoutActiveHtml() {
    if (has_active_msg_ && !compose_open_ && html_view_->HasDocument()) {
        html_view_->Relayout(static_cast<float>(std::max(300, body_scroll_->viewport()->width())));
    } else if (compose_open_ && compose_preview_ && preview_view_->HasDocument()) {
        preview_view_->Relayout(static_cast<float>(std::max(300, preview_scroll_->viewport()->width())));
    }
}

void BreezeWindow::UpdateActionState() {
    btn_reply_->setEnabled(has_active_msg_);
    btn_read_->setEnabled(has_active_msg_);
    btn_flag_->setEnabled(has_active_msg_);

    bool seen    = has_active_msg_ && (active_msg_.flags & BM_FLAG_SEEN) != 0;
    bool starred = has_active_msg_ && (active_msg_.flags & BM_FLAG_FLAGGED) != 0;
    btn_read_->setText(seen ? QStringLiteral("Unread") : QStringLiteral("Read"));
    btn_flag_->setText(starred ? QStringLiteral("Flagged") : QStringLiteral("Flag"));
    RefreshIcons();
}

void BreezeWindow::ToggleMessageFlag(const MsgEntry& msg, uint32_t flag) {
    if (!client_) return;
    bool has_it = (msg.flags & flag) != 0;
    status_text_ = QStringLiteral("Updating...");
    UpdateStatusBar();
    std::thread([this, msg, add_f = has_it ? 0u : flag, rem_f = has_it ? flag : 0u]() {
        const char* uid_ptr = msg.uid.c_str();
        bm_error_t* err = nullptr;
        bm_status_t st = bm_set_message_flags(client_, msg.account_id.c_str(), msg.folder_id.c_str(),
                                              &uid_ptr, 1, add_f, rem_f, nullptr, &err);
        QString em = (st != BM_OK && err) ? QString::fromUtf8(err->message) : QString();
        bm_error_free(err);
        QMetaObject::invokeMethod(this, [this, st, em]() {
            if (st == BM_OK) { status_text_ = QStringLiteral("Updated"); RefreshMessageList(); }
            else { status_text_ = QStringLiteral("Update failed"); ShowToast(QStringLiteral("Flag Error"), em); }
            UpdateStatusBar();
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::OpenCompose(bool open) {
    if (open && accounts_.empty()) {
        ShowToast(QStringLiteral("No Account"), QStringLiteral("Add an account in Configure first."));
        OpenSettingsDialog();
        return;
    }
    compose_open_    = open;
    compose_preview_ = false;
    if (open) {
        active_draft_id_.clear();
        OpenInlineReply(false);
        le_comp_to_->clear();
        le_comp_subj_->clear();
        te_comp_body_->clear();
        compose_attachments_.clear();
        RebuildComposeAttachmentsUi();
        comp_body_stack_->setCurrentIndex(0);
        right_stack_->setCurrentIndex(2);
        le_comp_to_->setFocus();
    } else {
        right_stack_->setCurrentIndex(has_active_msg_ ? 1 : 0);
    }
}

void BreezeWindow::SaveCurrentDraft() {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    d.draft_id    = active_draft_id_;
    if (!accounts_.empty()) {
        int fi = std::max(0, cb_comp_from_->currentIndex());
        d.account_id = accounts_[static_cast<size_t>(fi % static_cast<int>(accounts_.size()))].account_id;
    }
    d.to          = le_comp_to_->text().toStdString();
    d.subject     = le_comp_subj_->text().toStdString();
    d.body        = te_comp_body_->toPlainText().toStdString();
    d.format      = compose_markdown_ ? "markdown" : "plain";
    d.attachments = compose_attachments_;
    if (d.to.empty() && d.subject.empty() && d.body.empty() && d.attachments.empty()) {
        ShowToast(QStringLiteral("Empty Draft"), QStringLiteral("Write something before saving."));
        return;
    }
    std::string err;
    std::string id = BurnMail::UiCommon::SaveLocalDraft(client_, d, &err);
    if (!id.empty()) {
        active_draft_id_ = id;
        RebuildNavTree();
        if (active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
        ShowToast(QStringLiteral("Draft Saved Offline"), QStringLiteral("Stored locally in SQLite."));
    } else {
        ShowToast(QStringLiteral("Save Failed"), QString::fromUtf8(err.c_str()));
    }
}

void BreezeWindow::OpenLocalDraftInCompose(const std::string& draft_id) {
    if (!client_) return;
    BurnMail::UiCommon::LocalDraft d;
    if (!BurnMail::UiCommon::LoadLocalDraft(client_, draft_id, d)) {
        ShowToast(QStringLiteral("Draft Missing"), QStringLiteral("Could not load offline draft."));
        return;
    }
    active_draft_id_ = d.draft_id;
    compose_open_    = true;
    compose_preview_ = false;
    OpenInlineReply(false);
    le_comp_to_->setText(QString::fromUtf8(d.to.c_str()));
    le_comp_subj_->setText(QString::fromUtf8(d.subject.c_str()));
    te_comp_body_->setPlainText(QString::fromUtf8(d.body.c_str()));
    compose_markdown_ = (d.format != "plain");
    btn_comp_md_->setText(compose_markdown_ ? QStringLiteral("Markdown: On") : QStringLiteral("Markdown: Off"));
    compose_attachments_ = std::move(d.attachments);
    RebuildComposeAttachmentsUi();
    comp_body_stack_->setCurrentIndex(0);
    right_stack_->setCurrentIndex(2);
    te_comp_body_->setFocus();
}

void BreezeWindow::RebuildReadAttachmentsUi() {
    if (!read_att_bar_ || !read_att_layout_) return;
    while (QLayoutItem* item = read_att_layout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    if (active_attachments_.empty()) {
        read_att_layout_->addStretch(1);
        read_att_bar_->setVisible(false);
        return;
    }
    for (const auto& att : active_attachments_) {
        QString lbl = QStringLiteral("%1 (%2)")
            .arg(QString::fromUtf8(att.filename.c_str()))
            .arg(QString::fromStdString(BurnMail::UiCommon::FormatByteSize(att.size_bytes)));
        auto* chip = new QPushButton(lbl, read_att_bar_->widget());
        chip->setCursor(Qt::PointingHandCursor);
        chip->setToolTip(QStringLiteral("Click to download & save attachment"));
        connect(chip, &QPushButton::clicked, this, [this, att]() {
            DownloadAndSaveAttachment(att);
        });
        read_att_layout_->addWidget(chip);
    }
    read_att_layout_->addStretch(1);
    read_att_bar_->setVisible(true);
}

void BreezeWindow::DownloadAndSaveAttachment(const BurnMail::UiCommon::AttachmentItem& att) {
    if (!client_ || !has_active_msg_) return;
    QString suggested = QString::fromUtf8(BurnMail::UiCommon::SanitizeAttachmentFilename(att.filename).c_str());
    QString dest = QFileDialog::getSaveFileName(this, QStringLiteral("Save Attachment As"), suggested);
    if (dest.isEmpty()) return;

    status_text_ = QStringLiteral("Downloading attachment...");
    UpdateStatusBar();
    MsgEntry msg = active_msg_;
    bm_client_t* cli = client_;
    QPointer<BreezeWindow> guard(this);
    std::string dest_utf8 = dest.toUtf8().toStdString();

    std::thread([guard, cli, msg, att, dest_utf8]() {
        uint8_t* bytes = nullptr;
        size_t len = 0;
        bm_error_t* err = nullptr;
        bm_status_t st = bm_fetch_attachment(cli, msg.account_id.c_str(), msg.folder_id.c_str(),
                                             msg.uid.c_str(), att.part_id.c_str(), nullptr, &bytes, &len, &err);
        std::string err_msg;
        bool ok = false;
        if (st == BM_OK) {
            ok = BurnMail::UiCommon::WriteBytesToFile(dest_utf8, bytes, len, err_msg);
        } else {
            err_msg = (err && err->message) ? err->message : "Failed to download attachment.";
        }
        bm_bytes_free(bytes);
        bm_error_free(err);
        if (!guard) return;
        QMetaObject::invokeMethod(guard, [guard, ok, filename = att.filename, err_msg]() {
            if (!guard) return;
            if (ok) {
                guard->status_text_ = QStringLiteral("Attachment saved");
                guard->ShowToast(QStringLiteral("Attachment Saved"), QString::fromUtf8(filename.c_str()));
            } else {
                guard->status_text_ = QStringLiteral("Download failed");
                guard->ShowToast(QStringLiteral("Download Failed"), QString::fromUtf8(err_msg.c_str()));
            }
            guard->UpdateStatusBar();
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::PickComposeAttachments() {
    QStringList files = QFileDialog::getOpenFileNames(this, QStringLiteral("Attach Files"));
    if (files.isEmpty()) return;
    std::string last_err;
    int added = 0;
    for (const QString& f : files) {
        BurnMail::UiCommon::DraftAttachment da;
        if (BurnMail::UiCommon::ReadFileToDraftAttachment(f.toUtf8().toStdString(), da, last_err)) {
            compose_attachments_.push_back(std::move(da));
            ++added;
        }
    }
    if (added > 0) RebuildComposeAttachmentsUi();
    if (!last_err.empty()) {
        ShowToast(QStringLiteral("Attachment Warning"), QString::fromUtf8(last_err.c_str()));
    }
}

void BreezeWindow::RebuildComposeAttachmentsUi() {
    if (!comp_att_bar_ || !comp_att_layout_) return;
    while (QLayoutItem* item = comp_att_layout_->takeAt(0)) {
        if (QWidget* w = item->widget()) w->deleteLater();
        delete item;
    }
    if (btn_comp_attach_) {
        btn_comp_attach_->setText(compose_attachments_.empty()
            ? QStringLiteral("Attach")
            : QStringLiteral("Attach (%1)").arg(compose_attachments_.size()));
    }
    if (compose_attachments_.empty()) {
        comp_att_layout_->addStretch(1);
        comp_att_bar_->setVisible(false);
        return;
    }
    for (size_t i = 0; i < compose_attachments_.size(); ++i) {
        const auto& att = compose_attachments_[i];
        QString lbl = QStringLiteral("%1 (%2)  ×")
            .arg(QString::fromUtf8(att.filename.c_str()))
            .arg(QString::fromStdString(BurnMail::UiCommon::FormatByteSize(att.bytes.size())));
        auto* chip = new QPushButton(lbl, comp_att_bar_->widget());
        chip->setCursor(Qt::PointingHandCursor);
        chip->setToolTip(QStringLiteral("Click to remove attachment"));
        connect(chip, &QPushButton::clicked, this, [this, idx = i]() {
            if (idx < compose_attachments_.size()) {
                compose_attachments_.erase(compose_attachments_.begin() + static_cast<ptrdiff_t>(idx));
                RebuildComposeAttachmentsUi();
            }
        });
        comp_att_layout_->addWidget(chip);
    }
    comp_att_layout_->addStretch(1);
    comp_att_bar_->setVisible(true);
}

void BreezeWindow::OpenInlineReply(bool open) {
    inline_reply_open_ = open;
    inline_reply_card_->setVisible(open);
    if (open) {
        te_inline_reply_->clear();
        te_inline_reply_->setFocus();
    }
}

void BreezeWindow::UpdateComposePreview() {
    std::string body = te_comp_body_->toPlainText().toStdString();
    if (body.empty()) body = "*Nothing to preview yet...*";
    std::string html;
    std::unordered_map<std::string, std::vector<uint8_t>> assets;

    auto looks_typst = [](const std::string& s) {
        return s.rfind("#import", 0) == 0 || s.rfind("#include", 0) == 0 ||
               s.rfind("#set ", 0) == 0 || s.rfind("#show ", 0) == 0 || s.rfind("// typst", 0) == 0;
    };

    if (compose_markdown_) {
        bm_compiled_markdown_t* res = nullptr;
        bm_error_t* err = nullptr;
        bm_status_t st = BM_ERR_INTERNAL;
        if (looks_typst(body)) {
            bm_typst_options_t topts{};
            topts.struct_size = sizeof(topts);
            topts.flags       = BM_TYPST_DEFAULT | (dark_mode_ ? BM_TYPST_DARK_THEME : 0);
            st = bm_typst_compile(body.data(), body.size(), &topts, &res, &err);
        } else {
            QtMathRenderConfig math_cfg{ dark_mode_, 15.0f };
            bm_markdown_options_t opts{};
            opts.struct_size    = sizeof(opts);
            opts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS | (dark_mode_ ? BM_MD_DARK_THEME : 0);
            opts.math_renderer  = &RenderLatexToPngQt;
            opts.math_user_data = &math_cfg;
            st = bm_markdown_compile(body.data(), body.size(), &opts, &res, &err);
        }
        if (st == BM_OK && res && res->html) {
            html = res->html;
            for (size_t i = 0; i < res->inline_asset_count; ++i) {
                const auto& a = res->inline_assets[i];
                if (a.content_id && a.data && a.data_len > 0) {
                    assets[a.content_id] = std::vector<uint8_t>(a.data, a.data + a.data_len);
                }
            }
        } else if (err && err->message) {
            html = "<html><body style='font-family:Noto Sans;color:#c01c28;padding:12px'>" + EscapeHtml(err->message) + "</body></html>";
        }
        bm_error_free(err);
        bm_compiled_markdown_free(res);
    } else {
        html = "<html><body style='background:#ffffff;color:#232629;font-family:Noto Sans,Segoe UI;font-size:14px;line-height:1.65;margin:0'>"
             + EscapeHtml(body) + "</body></html>";
    }
    preview_view_->SetDarkBackground(compose_markdown_ && dark_mode_);
    preview_view_->SetInlineAssets(std::move(assets));
    preview_view_->LoadHtml(html, static_cast<float>(std::max(300, preview_scroll_->viewport()->width())));
}

void BreezeWindow::ScheduleComposeLspSync() {
    if (!compose_open_ || !compose_markdown_) return;
    std::string text = te_comp_body_->toPlainText().toStdString();
    bool is_typst = (text.rfind("#import", 0) == 0 || text.rfind("#include", 0) == 0 ||
                     text.rfind("#set ", 0) == 0 || text.rfind("#show ", 0) == 0 || text.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";
    uint64_t seq = lsp_seq_.fetch_add(1, std::memory_order_acq_rel) + 1;

    std::thread([this, lang, text, seq]() {
        auto snap = lsp_.SyncAndDiagnose(lang, text);
        QMetaObject::invokeMethod(this, [this, seq, snap = std::move(snap)]() {
            if (lsp_seq_.load(std::memory_order_acquire) != seq) return;
            if (lbl_comp_lsp_) {
                lbl_comp_lsp_->setText(QString::fromStdString(BurnMail::UiCommon::EditorLspController::FormatStatusLine(snap)));
            }
            QList<QTextEdit::ExtraSelection> sels;
            QTextDocument* doc = te_comp_body_->document();
            for (const auto& d : snap.diagnostics) {
                QTextBlock blk = doc->findBlockByNumber(std::max(0, d.start_line));
                if (!blk.isValid()) continue;
                QTextCursor cur(blk);
                int c0 = std::min(std::max(0, d.start_col), std::max(0, blk.length() - 1));
                cur.setPosition(blk.position() + c0);
                QTextBlock eblk = doc->findBlockByNumber(std::max(d.start_line, d.end_line));
                if (eblk.isValid()) {
                    int c1 = std::min(std::max(0, d.end_col), std::max(0, eblk.length() - 1));
                    int end_pos = eblk.position() + c1;
                    if (end_pos <= cur.position()) end_pos = std::min(blk.position() + std::max(1, blk.length() - 1), cur.position() + 1);
                    cur.setPosition(end_pos, QTextCursor::KeepAnchor);
                }
                QTextEdit::ExtraSelection sel;
                sel.cursor = cur;
                sel.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
                sel.format.setUnderlineColor(d.severity == 1 ? QColor(0xDA, 0x44, 0x53) : QColor(0xF6, 0x74, 0x00));
                sels.push_back(sel);
            }
            te_comp_body_->setExtraSelections(sels);
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::TriggerComposeCompletion() {
    if (!compose_open_ || !compose_markdown_) return;
    QString qfull = te_comp_body_->toPlainText();
    int char_pos = te_comp_body_->textCursor().position();
    std::string pre_utf8 = qfull.left(char_pos).toUtf8().toStdString();
    std::string full_utf8 = qfull.toUtf8().toStdString();
    size_t cursor_bytes = pre_utf8.size();

    bool is_typst = (full_utf8.rfind("#import", 0) == 0 || full_utf8.rfind("#include", 0) == 0 ||
                     full_utf8.rfind("#set ", 0) == 0 || full_utf8.rfind("#show ", 0) == 0 || full_utf8.rfind("// typst", 0) == 0);
    std::string lang = is_typst ? "typst" : "markdown";

    std::thread([this, lang, full_utf8, cursor_bytes]() {
        auto items = lsp_.Complete(lang, full_utf8, cursor_bytes);
        if (items.empty()) return;
        QMetaObject::invokeMethod(this, [this, items = std::move(items)]() {
            QMenu menu(te_comp_body_);
            for (size_t i = 0; i < std::min<size_t>(items.size(), 12); ++i) {
                const auto& ci = items[i];
                QString label = QString::fromStdString(ci.detail.empty() ? ci.label : (ci.label + "   — " + ci.detail));
                QAction* act = menu.addAction(label);
                std::string ins = ci.insert_text;
                connect(act, &QAction::triggered, this, [this, ins]() {
                    QTextCursor cur = te_comp_body_->textCursor();
                    std::string pre = te_comp_body_->toPlainText().left(cur.position()).toUtf8().toStdString();
                    size_t tok_start = pre.size();
                    BurnMail::UiCommon::ExtractTokenPrefix(pre, pre.size(), &tok_start);
                    int back_chars = QString::fromUtf8(pre.c_str() + tok_start, static_cast<int>(pre.size() - tok_start)).size();
                    cur.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, back_chars);
                    cur.insertText(QString::fromStdString(ins));
                    te_comp_body_->setTextCursor(cur);
                });
            }
            QPoint pt = te_comp_body_->viewport()->mapToGlobal(te_comp_body_->cursorRect().bottomLeft());
            menu.exec(pt);
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::SendMailAsync(
    const std::string& from_account_id,
    const std::string& to,
    const std::string& subject,
    const std::string& body,
    const std::string& in_reply_to,
    bool is_inline,
    bool compile_markdown
) {
    if (!client_ || from_account_id.empty()) return;
    if (to.empty()) {
        ShowToast(QStringLiteral("Missing Recipient"), QStringLiteral("Enter a recipient email address."));
        return;
    }
    sending_ = true;
    status_text_ = QStringLiteral("Sending...");
    btn_comp_send_->setText(QStringLiteral("Sending..."));
    UpdateStatusBar();

    auto user_atts = is_inline ? std::vector<BurnMail::UiCommon::DraftAttachment>{} : compose_attachments_;
    std::thread([this, from_account_id, to, subject, body, in_reply_to, is_inline, compile_markdown, user_atts = std::move(user_atts)]() {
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
                QtMathRenderConfig math_cfg{ false, 15.0f };
                bm_markdown_options_t mopts{};
                mopts.struct_size    = sizeof(mopts);
                mopts.flags          = BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS;
                mopts.math_renderer  = &RenderLatexToPngQt;
                mopts.math_user_data = &math_cfg;
                cst = bm_markdown_compile(body.data(), body.size(), &mopts, &compiled, &merr);
            }
            if (cst == BM_OK && compiled) {
                for (size_t i = 0; i < compiled->inline_asset_count; ++i) {
                    const auto& a = compiled->inline_assets[i];
                    all_atts.push_back({ a.filename, a.mime_type, a.data, a.data_len, a.content_id, true });
                }
            }
            bm_error_free(merr);
        }
        for (const auto& ua : user_atts) {
            all_atts.push_back({
                ua.filename.c_str(),
                ua.mime_type.c_str(),
                ua.bytes.empty() ? nullptr : ua.bytes.data(),
                ua.bytes.size(),
                nullptr,
                false
            });
        }

        bm_address_t to_addr{ nullptr, to.c_str() };
        bm_draft_t draft{};
        draft.struct_size = sizeof(draft);
        draft.to          = &to_addr;
        draft.to_count    = 1;
        draft.subject     = subject.c_str();
        draft.body_plain  = (compiled && compiled->plain_text) ? compiled->plain_text : body.c_str();
        if (compiled && compiled->html) draft.body_html = compiled->html;
        if (!all_atts.empty()) { draft.attachments = all_atts.data(); draft.attachment_count = all_atts.size(); }
        if (!in_reply_to.empty()) { draft.in_reply_to = in_reply_to.c_str(); draft.references = in_reply_to.c_str(); }

        bm_error_t* err = nullptr;
        bm_status_t st = bm_send_message(client_, from_account_id.c_str(), &draft, nullptr, &err);
        QString em = (st != BM_OK && err) ? QString::fromUtf8(err->message) : QString();
        bm_error_free(err);
        bm_compiled_markdown_free(compiled);

        QMetaObject::invokeMethod(this, [this, st, em, is_inline]() {
            sending_ = false;
            btn_comp_send_->setText(QStringLiteral("Send"));
            if (st == BM_OK) {
                status_text_ = QStringLiteral("Sent");
                if (is_inline) OpenInlineReply(false);
                else {
                    if (!active_draft_id_.empty() && client_) {
                        BurnMail::UiCommon::DeleteLocalDraft(client_, active_draft_id_);
                        active_draft_id_.clear();
                        RebuildNavTree();
                        if (active_nav_.folder_id == "__LOCAL_DRAFTS__") RefreshMessageList();
                    }
                    compose_attachments_.clear();
                    RebuildComposeAttachmentsUi();
                    OpenCompose(false);
                }
                ShowToast(QStringLiteral("Message Sent"), QStringLiteral("Delivered via SMTP."));
            } else {
                status_text_ = QStringLiteral("Send failed");
                ShowToast(QStringLiteral("Send Failed"), em);
            }
            UpdateStatusBar();
        }, Qt::QueuedConnection);
    }).detach();
}

void BreezeWindow::OpenSettingsDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Configure — BurnMail (KDE Breeze)"));
    dlg.setMinimumWidth(460);

    auto* vl = new QVBoxLayout(&dlg);
    vl->setSpacing(12);
    vl->setContentsMargins(18, 16, 18, 16);

    // 1. KDE Breeze Appearance
    auto* lbl_app = new QLabel(QStringLiteral("<b>KDE Breeze Appearance</b>"), &dlg);
    vl->addWidget(lbl_app);

    auto* theme_hl = new QHBoxLayout();
    auto* rb_light = new QRadioButton(QStringLiteral("Breeze Light"), &dlg);
    auto* rb_dark  = new QRadioButton(QStringLiteral("Breeze Dark"), &dlg);
    rb_light->setChecked(!dark_mode_);
    rb_dark->setChecked(dark_mode_);
    connect(rb_light, &QRadioButton::toggled, this, [this](bool on) {
        if (!on) return;
        dark_mode_ = false; ApplyTheme(); SaveSettings();
    });
    connect(rb_dark, &QRadioButton::toggled, this, [this](bool on) {
        if (!on) return;
        dark_mode_ = true; ApplyTheme(); SaveSettings();
    });
    theme_hl->addWidget(rb_light);
    theme_hl->addWidget(rb_dark);
    theme_hl->addStretch(1);
    vl->addLayout(theme_hl);

    auto* sw_hl = new QHBoxLayout();
    sw_hl->setSpacing(8);
    for (int i = 0; i < kBreezeAccentCount; ++i) {
        auto* sw = new QPushButton(&dlg);
        sw->setFixedSize(32, 32);
        sw->setToolTip(QString::fromUtf8(kBreezeAccents[i].name));
        sw->setCursor(Qt::PointingHandCursor);
        sw->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: %1; border: 2px solid %2; border-radius: 4px; }"
        ).arg(QString::fromUtf8(kBreezeAccents[i].hex), i == accent_idx_ ? QStringLiteral("#FFFFFF") : QStringLiteral("transparent")));
        connect(sw, &QPushButton::clicked, this, [this, i, &dlg]() {
            accent_idx_ = i;
            ApplyTheme();
            SaveSettings();
            dlg.accept();
            OpenSettingsDialog();
        });
        sw_hl->addWidget(sw);
    }
    sw_hl->addStretch(1);
    vl->addLayout(sw_hl);

    auto* refresh_hl = new QHBoxLayout();
    refresh_hl->addWidget(new QLabel(QStringLiteral("Auto-Refresh Inbox:"), &dlg));
    auto* cb_refresh = new QComboBox(&dlg);
    for (int m : BurnMail::UiCommon::kAutoRefreshPresets) {
        cb_refresh->addItem(QString::fromStdString(BurnMail::UiCommon::FormatAutoRefreshLabel(m)), m);
    }
    cb_refresh->setCurrentIndex(BurnMail::UiCommon::AutoRefreshPresetIndex(auto_refresh_minutes_));
    connect(cb_refresh, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, cb_refresh](int idx) {
        int mins = cb_refresh->itemData(idx).toInt();
        ConfigureAutoRefreshTimer(mins, true);
        ShowToast(QStringLiteral("Auto-Refresh Updated"),
                  QStringLiteral("Inbox refresh interval: %1").arg(QString::fromStdString(BurnMail::UiCommon::FormatAutoRefreshLabel(mins))));
    });
    refresh_hl->addWidget(cb_refresh);
    refresh_hl->addStretch(1);
    vl->addLayout(refresh_hl);

#if defined(Q_OS_WIN)
    auto* era_hl = new QHBoxLayout();
    era_hl->addWidget(new QLabel(QStringLiteral("Interface Era:"), &dlg));
    auto* cb_era = new QComboBox(&dlg);
    for (int i = 0; i < BurnMail::Windows::kUiEraCount; ++i) {
        cb_era->addItem(QString::fromWCharArray(
            BurnMail::Windows::UiEraDisplayName(static_cast<BurnMail::Windows::UiEra>(i))), i);
    }
    cb_era->setCurrentIndex(static_cast<int>(BurnMail::Windows::LoadPreferredEra()));
    auto* btn_switch = new QPushButton(QStringLiteral("Switch"), &dlg);
    connect(btn_switch, &QPushButton::clicked, this, [this, cb_era, &dlg]() {
        auto era = static_cast<BurnMail::Windows::UiEra>(cb_era->currentData().toInt());
        bool should_exit = false;
        if (!BurnMail::Windows::SwitchUiAndRestart(era, BurnMail::Windows::UiEra::Qt, &should_exit)) {
            ShowToast(QStringLiteral("UI Not Available"), QStringLiteral("That UI binary is not bundled in this package."));
        } else if (should_exit) {
            dlg.accept();
            really_quit_ = true;
            if (tray_icon_) tray_icon_->hide();
            SaveSettings();
            qApp->quit();
        } else {
            ShowToast(QStringLiteral("Preference Saved"),
                      QString::fromWCharArray(BurnMail::Windows::UiEraDisplayName(era)));
        }
    });
    era_hl->addWidget(cb_era, 1);
    era_hl->addWidget(btn_switch);
    vl->addLayout(era_hl);
#elif defined(Q_OS_LINUX)
    auto* era_hl = new QHBoxLayout();
    era_hl->addWidget(new QLabel(QStringLiteral("Interface Style:"), &dlg));
    auto* cb_era = new QComboBox(&dlg);
    for (int i = 0; i < BurnMail::Linux::kUiEraCount; ++i) {
        cb_era->addItem(QString::fromUtf8(
            BurnMail::Linux::UiEraDisplayName(static_cast<BurnMail::Linux::UiEra>(i))), i);
    }
    cb_era->setCurrentIndex(static_cast<int>(BurnMail::Linux::LoadPreferredEra()));
    auto* btn_switch = new QPushButton(QStringLiteral("Switch"), &dlg);
    connect(btn_switch, &QPushButton::clicked, this, [this, cb_era, &dlg]() {
        auto era = static_cast<BurnMail::Linux::UiEra>(cb_era->currentData().toInt());
        bool should_exit = false;
        if (!BurnMail::Linux::SwitchUiAndRestart(era, BurnMail::Linux::UiEra::Kde, &should_exit)) {
            ShowToast(QStringLiteral("UI Not Available"), QStringLiteral("That UI binary is not bundled in this package."));
        } else if (should_exit) {
            dlg.accept();
            really_quit_ = true;
            if (tray_icon_) tray_icon_->hide();
            SaveSettings();
            qApp->quit();
        } else {
            ShowToast(QStringLiteral("Preference Saved"),
                      QString::fromUtf8(BurnMail::Linux::UiEraDisplayName(era)));
        }
    });
    era_hl->addWidget(cb_era, 1);
    era_hl->addWidget(btn_switch);
    vl->addLayout(era_hl);
#endif

    auto* hline = new QFrame(&dlg);
    hline->setFrameShape(QFrame::HLine);
    vl->addWidget(hline);

    // 2. Accounts Manager
    auto* lbl_acc = new QLabel(QStringLiteral("<b>Connected Accounts</b>"), &dlg);
    vl->addWidget(lbl_acc);

    auto* btn_ms_oauth = new QPushButton(QStringLiteral("Sign in with Microsoft (Outlook)"), &dlg);
    btn_ms_oauth->setProperty("breezePrimary", true);
    vl->addWidget(btn_ms_oauth);

    auto* btn_export_qr = new QPushButton(QStringLiteral("Export Config QR (burnmail://)"), &dlg);
    connect(btn_export_qr, &QPushButton::clicked, this, [this, &dlg]() {
        auto payload = BurnMail::Uri::BuildConfigPayloadFromAccounts(
            accounts_, auto_refresh_minutes_, dark_mode_ ? "Dark" : "Light");

        class QrCanvasWidget : public QWidget {
        public:
            BurnMail::Qr::QrMatrix matrix;
            QString fallbackText;
            bool delivered = false;
            explicit QrCanvasWidget(QWidget* p = nullptr) : QWidget(p) {
                setFixedSize(268, 268);
            }
        protected:
            void paintEvent(QPaintEvent*) override {
                QPainter p(this);
                p.setRenderHint(QPainter::Antialiasing, true);
                p.setPen(QPen(QColor(210, 216, 224), 1));
                p.setBrush(Qt::white);
                p.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 12, 12);
                if (!matrix.Valid()) {
                    p.setPen(delivered ? QColor(20, 130, 72) : QColor(110, 118, 130));
                    p.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, fallbackText);
                    return;
                }
                p.setRenderHint(QPainter::Antialiasing, false);
                const int qz = 4;
                const int total = matrix.size + qz * 2;
                const double inner = 248.0;
                const double cell = inner / static_cast<double>(total);
                const double ox = 10.0;
                const double oy = 10.0;
                p.setPen(Qt::NoPen);
                p.setBrush(Qt::black);
                for (int y = 0; y < matrix.size; ++y) {
                    for (int x = 0; x < matrix.size; ++x) {
                        if (matrix.Get(x, y)) {
                            int l = static_cast<int>(std::floor(ox + (x + qz) * cell));
                            int t = static_cast<int>(std::floor(oy + (y + qz) * cell));
                            int r = static_cast<int>(std::ceil(ox + (x + qz + 1) * cell));
                            int b = static_cast<int>(std::ceil(oy + (y + qz + 1) * cell));
                            p.drawRect(l, t, r - l, b - t);
                        }
                    }
                }
            }
        };

        QDialog qdlg(&dlg);
        qdlg.setWindowTitle(QStringLiteral("BurnMail — Export Config QR"));
        qdlg.setMinimumWidth(420);
        auto* qv = new QVBoxLayout(&qdlg);
        qv->setSpacing(10);

        auto* mode_row = new QHBoxLayout();
        auto* rb_lan = new QRadioButton(QStringLiteral("LAN Encrypted (Recommended)"), &qdlg);
        auto* rb_off = new QRadioButton(QStringLiteral("Offline QR (PIN + Multi-Part)"), &qdlg);
        rb_lan->setChecked(true);
        mode_row->addWidget(rb_lan);
        mode_row->addWidget(rb_off);
        qv->addLayout(mode_row);

        auto* canvas = new QrCanvasWidget(&qdlg);
        qv->addWidget(canvas, 0, Qt::AlignHCenter);

        auto* lbl_status = new QLabel(&qdlg);
        lbl_status->setAlignment(Qt::AlignCenter);
        lbl_status->setWordWrap(true);
        QFont bf = lbl_status->font();
        bf.setBold(true);
        lbl_status->setFont(bf);
        qv->addWidget(lbl_status);

        auto* lbl_sub = new QLabel(&qdlg);
        lbl_sub->setAlignment(Qt::AlignCenter);
        lbl_sub->setWordWrap(true);
        qv->addWidget(lbl_sub);

        auto* chk_creds = new QCheckBox(QStringLiteral("Include passwords & OAuth refresh tokens (short-lived access token stripped)"), &qdlg);
        auto* chk_pin = new QCheckBox(QStringLiteral("Encrypt Offline QR with 6-digit PIN (PBKDF2 + AES-256-GCM)"), &qdlg);
        chk_pin->setChecked(true);
        chk_pin->setEnabled(false);
        qv->addWidget(chk_creds);
        qv->addWidget(chk_pin);

        auto* btn_row = new QHBoxLayout();
        auto* btn_prev = new QPushButton(QStringLiteral("< Prev"), &qdlg);
        auto* btn_next = new QPushButton(QStringLiteral("Next >"), &qdlg);
        auto* btn_regen = new QPushButton(QStringLiteral("Regenerate"), &qdlg);
        auto* btn_copy = new QPushButton(QStringLiteral("Copy Link"), &qdlg);
        auto* btn_close = new QPushButton(QStringLiteral("Close"), &qdlg);
        btn_prev->setEnabled(false);
        btn_next->setEnabled(false);
        btn_row->addWidget(btn_prev);
        btn_row->addWidget(btn_next);
        btn_row->addStretch(1);
        btn_row->addWidget(btn_regen);
        btn_row->addWidget(btn_copy);
        btn_row->addWidget(btn_close);
        qv->addLayout(btn_row);

        struct QrState {
            bm_transfer_lan_t* lan = nullptr;
            std::string lan_uri;
            std::vector<std::string> frames;
            size_t idx = 0;
            std::string pin = std::to_string(100000 + (std::rand() % 900000));
            void stop() {
                if (lan) { bm_transfer_lan_stop(lan); lan = nullptr; }
                lan_uri.clear();
            }
            ~QrState() { stop(); }
        };
        auto st = std::make_shared<QrState>();

        auto updateOfflineView = [st, canvas, lbl_status, lbl_sub, chk_pin]() {
            if (st->frames.empty()) {
                canvas->matrix = {};
                canvas->update();
                return;
            }
            if (st->idx >= st->frames.size()) st->idx = 0;
            canvas->delivered = false;
            canvas->matrix = BurnMail::Qr::Encode(st->frames[st->idx], BurnMail::Qr::EccLevel::Low);
            lbl_status->setText(QStringLiteral("Offline QR | Frame %1 / %2 (V%3)")
                .arg(st->idx + 1).arg(st->frames.size()).arg(canvas->matrix.version));
            lbl_sub->setText(chk_pin->isChecked()
                ? QStringLiteral("PBKDF2 + AES-256-GCM Encrypted | PIN: %1").arg(QString::fromStdString(st->pin))
                : QStringLiteral("SHA-256 checksummed offline QR (short-lived access tokens stripped)"));
            canvas->update();
        };

        auto rebuild = [st, payload, rb_lan, chk_creds, chk_pin, btn_prev, btn_next, canvas, lbl_status, lbl_sub, updateOfflineView]() {
            st->stop();
            st->frames.clear();
            st->idx = 0;
            canvas->delivered = false;
            chk_pin->setEnabled(!rb_lan->isChecked());

            std::string json = BurnMail::Uri::EncodePayloadJson(payload, chk_creds->isChecked());
            if (rb_lan->isChecked()) {
                btn_prev->setEnabled(false);
                btn_next->setEnabled(false);
                char* uri_c = nullptr;
                bm_error_t* err = nullptr;
                bm_status_t rc = bm_transfer_lan_start(json.c_str(), json.size(), 120, &st->lan, &uri_c, &err);
                if (rc == BM_OK && st->lan && uri_c) {
                    st->lan_uri = uri_c;
                    bm_string_free(uri_c);
                    canvas->matrix = BurnMail::Qr::Encode(st->lan_uri, BurnMail::Qr::EccLevel::Low);
                    lbl_status->setText(QStringLiteral("LAN AES-256-GCM One-Time Pairing (120s left)"));
                    lbl_sub->setText(QStringLiteral("Scan with phone camera -> burnmail://pair (zero secrets in QR; burns after 1 scan)"));
                } else {
                    std::string em = (err && err->message) ? err->message : "LAN pairing failed";
                    bm_error_free(err);
                    canvas->matrix = {};
                    canvas->fallbackText = QString::fromStdString(em);
                    lbl_status->setText(QStringLiteral("LAN Pairing Error"));
                    lbl_sub->setText(QString::fromStdString(em));
                }
                canvas->update();
            } else {
                char* frames_c = nullptr;
                bm_error_t* err = nullptr;
                bm_status_t rc = bm_transfer_offline_encode(
                    json.c_str(), json.size(),
                    chk_pin->isChecked() ? st->pin.c_str() : nullptr,
                    420, &frames_c, &err);
                if (rc == BM_OK && frames_c) {
                    std::istringstream iss(frames_c);
                    std::string ln;
                    while (std::getline(iss, ln)) if (!ln.empty()) st->frames.push_back(ln);
                    bm_string_free(frames_c);
                    bool multi = st->frames.size() > 1;
                    btn_prev->setEnabled(multi);
                    btn_next->setEnabled(multi);
                    updateOfflineView();
                } else {
                    std::string em = (err && err->message) ? err->message : "Offline encode failed";
                    bm_error_free(err);
                    canvas->matrix = {};
                    canvas->fallbackText = QString::fromStdString(em);
                    lbl_status->setText(QStringLiteral("Offline QR Error"));
                    lbl_sub->setText(QString::fromStdString(em));
                    canvas->update();
                }
            }
        };

        auto* poll = new QTimer(&qdlg);
        connect(poll, &QTimer::timeout, &qdlg, [st, rb_lan, canvas, lbl_status, lbl_sub]() {
            if (!rb_lan->isChecked() || !st->lan) return;
            uint32_t rem = 0;
            auto s = bm_transfer_lan_status(st->lan, &rem);
            if (s == BM_TRANSFER_LAN_WAITING) {
                lbl_status->setText(QStringLiteral("LAN AES-256-GCM One-Time Pairing (%1s left)").arg(rem));
            } else if (s == BM_TRANSFER_LAN_DELIVERED) {
                canvas->matrix = {};
                canvas->delivered = true;
                canvas->fallbackText = QStringLiteral("Delivered & Burned!");
                lbl_status->setText(QStringLiteral("Delivered & Burned!"));
                lbl_sub->setText(QStringLiteral("Encrypted config received once; temporary key erased from memory."));
                st->stop();
                canvas->update();
            } else if (s == BM_TRANSFER_LAN_EXPIRED) {
                canvas->matrix = {};
                canvas->delivered = false;
                canvas->fallbackText = QStringLiteral("Session Expired");
                lbl_status->setText(QStringLiteral("One-Time Pairing Expired"));
                lbl_sub->setText(QStringLiteral("Click Regenerate for a fresh 120s encrypted pairing session."));
                st->stop();
                canvas->update();
            }
        });
        poll->start(500);

        connect(rb_lan, &QRadioButton::toggled, &qdlg, [rebuild](bool) { rebuild(); });
        connect(chk_creds, &QCheckBox::toggled, &qdlg, [rebuild](bool) { rebuild(); });
        connect(chk_pin, &QCheckBox::toggled, &qdlg, [rebuild](bool) { rebuild(); });
        connect(btn_prev, &QPushButton::clicked, &qdlg, [st, updateOfflineView]() {
            if (!st->frames.empty()) {
                st->idx = (st->idx + st->frames.size() - 1) % st->frames.size();
                updateOfflineView();
            }
        });
        connect(btn_next, &QPushButton::clicked, &qdlg, [st, updateOfflineView]() {
            if (!st->frames.empty()) {
                st->idx = (st->idx + 1) % st->frames.size();
                updateOfflineView();
            }
        });
        connect(btn_regen, &QPushButton::clicked, &qdlg, [st, rb_lan, rebuild]() {
            if (!rb_lan->isChecked()) st->pin = std::to_string(100000 + (std::rand() % 900000));
            rebuild();
        });
        connect(btn_copy, &QPushButton::clicked, &qdlg, [st, rb_lan, lbl_sub]() {
            std::string txt;
            if (rb_lan->isChecked()) txt = st->lan_uri;
            else {
                for (size_t i = 0; i < st->frames.size(); ++i) {
                    if (i > 0) txt += "\n";
                    txt += st->frames[i];
                }
            }
            if (!txt.empty()) {
                if (auto* cb = QApplication::clipboard()) cb->setText(QString::fromStdString(txt));
                lbl_sub->setText(QStringLiteral("Copied burnmail:// link to clipboard!"));
            }
        });
        connect(btn_close, &QPushButton::clicked, &qdlg, &QDialog::accept);

        rebuild();
        qdlg.exec();
        st->stop();
    });
    vl->addWidget(btn_export_qr);

    auto* acc_box = new QVBoxLayout();
    acc_box->setSpacing(6);
    if (accounts_.empty()) {
        acc_box->addWidget(new QLabel(QStringLiteral("No accounts connected yet."), &dlg));
    } else {
        for (const auto& acc : accounts_) {
            auto* row = new QHBoxLayout();
            std::string host_meta = acc.imap_host;
            if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2) host_meta += " · OAuth 2.0";
            row->addWidget(new QLabel(QStringLiteral("%1 (%2)").arg(QString::fromUtf8(acc.email.c_str()), QString::fromUtf8(host_meta.c_str())), &dlg), 1);
            auto* rm = new QPushButton(QStringLiteral("Remove"), &dlg);
            rm->setProperty("breezeFlat", false);
            std::string aid = acc.account_id;
            connect(rm, &QPushButton::clicked, this, [this, aid, &dlg]() {
                if (client_) bm_account_remove(client_, aid.c_str(), nullptr);
                RemoveAccountFromVault(aid);
                accounts_.erase(std::remove_if(accounts_.begin(), accounts_.end(),
                    [&](const SavedAccount& a) { return a.account_id == aid; }), accounts_.end());
                folders_by_account_.erase(aid);
                RebuildNavTree();
                RefreshMessageList();
                dlg.accept();
            });
            row->addWidget(rm);
            acc_box->addLayout(row);
        }
    }
    vl->addLayout(acc_box);

    // Quick Add Account Form
    auto* form = new QFormLayout();
    form->setSpacing(6);
    auto* le_email = new QLineEdit(&dlg); le_email->setPlaceholderText(QStringLiteral("you@example.com"));
    auto* le_pass  = new QLineEdit(&dlg); le_pass->setEchoMode(QLineEdit::Password); le_pass->setPlaceholderText(QStringLiteral("App password"));
    auto* le_imap  = new QLineEdit(&dlg); le_imap->setPlaceholderText(QStringLiteral("imap.example.com"));
    auto* le_smtp  = new QLineEdit(&dlg); le_smtp->setPlaceholderText(QStringLiteral("smtp.example.com"));
    auto* cb_dir   = new QCheckBox(QStringLiteral("Bypass system proxy (Direct)"), &dlg);
    form->addRow(QStringLiteral("Email:"), le_email);
    form->addRow(QStringLiteral("Password:"), le_pass);
    form->addRow(QStringLiteral("IMAP (993):"), le_imap);
    form->addRow(QStringLiteral("SMTP (465):"), le_smtp);
    form->addRow(QString(), cb_dir);
    vl->addLayout(form);

    connect(btn_ms_oauth, &QPushButton::clicked, this, [this, le_email, cb_dir, &dlg]() {
        bool direct = cb_dir->isChecked() || current_direct_proxy_;
        std::string hint = le_email->text().trimmed().toStdString();
        dlg.accept();
        StartOutlookOAuthFlow(direct, hint);
    });

    auto* foot_hl = new QHBoxLayout();
    auto* btn_save = new QPushButton(QStringLiteral("Add & Connect"), &dlg);
    btn_save->setProperty("breezePrimary", true);
    auto* btn_close = new QPushButton(QStringLiteral("Close"), &dlg);
    btn_close->setProperty("breezeFlat", false);
    connect(btn_close, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(btn_save, &QPushButton::clicked, this, [&, this]() {
        SavedAccount acc;
        acc.email        = le_email->text().trimmed().toStdString();
        acc.account_id   = acc.email;
        acc.password     = le_pass->text().toStdString();
        acc.imap_host    = le_imap->text().trimmed().toStdString();
        acc.smtp_host    = le_smtp->text().trimmed().toStdString();
        acc.direct_proxy = cb_dir->isChecked();
        if (acc.email.empty() || acc.imap_host.empty() || acc.password.empty()) {
            ShowToast(QStringLiteral("Missing Fields"), QStringLiteral("Fill Email, Password, and IMAP Host."));
            return;
        }
        if (acc.smtp_host.empty()) acc.smtp_host = acc.imap_host;
        EnsureClientOpen(acc.direct_proxy);
        for (const auto& ex : accounts_) RegisterAccountInCore(ex);
        if (RegisterAccountInCore(acc)) {
            SaveAccountToVault(acc);
            bool found = false;
            for (auto& ex : accounts_) if (ex.account_id == acc.account_id) { ex = acc; found = true; break; }
            if (!found) accounts_.push_back(acc);
            RebuildNavTree();
            RefreshAccountFoldersAsync(acc.account_id, true);
            SyncCurrentViewAsync();
            ShowToast(QStringLiteral("Account Connected"), QString::fromUtf8(acc.email.c_str()));
            dlg.accept();
        }
    });
    foot_hl->addStretch(1);
    foot_hl->addWidget(btn_save);
    foot_hl->addWidget(btn_close);
    vl->addLayout(foot_hl);

    dlg.exec();
}

} // namespace BurnMail::QtBreeze
