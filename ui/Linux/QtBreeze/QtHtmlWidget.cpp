#include "QtHtmlWidget.h"

#include <QByteArray>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFont>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace BurnMail::QtBreeze {
namespace {

struct QtFontObj {
    QFont font;
    bool  underline   = false;
    bool  linethrough = false;
    float ascent      = 12.0f;
    float descent     = 4.0f;
};

QColor ToQColor(const bm_color_t& c) {
    return QColor(c.r, c.g, c.b, c.a);
}

} // namespace

QtHtmlWidget::QtHtmlWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::ClickFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(120);
}

QtHtmlWidget::~QtHtmlWidget() {
    Clear();
}

void QtHtmlWidget::SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets) {
    image_cache_.clear();
    decoded_b64_.clear();
    inline_assets_ = std::move(assets);
}

void QtHtmlWidget::ClearInlineAssets() {
    image_cache_.clear();
    decoded_b64_.clear();
    inline_assets_.clear();
}

void QtHtmlWidget::SetDarkBackground(bool dark) {
    dark_bg_ = dark;
    update();
}

void QtHtmlWidget::Clear() {
    if (draw_list_) { bm_draw_list_free(draw_list_); draw_list_ = nullptr; }
    if (doc_)       { bm_html_doc_destroy(doc_);     doc_ = nullptr; }
    sel_text_.clear();
    sel_rects_.clear();
    selecting_ = false;
    dragged_   = false;
    content_w_ = 300.0f;
    content_h_ = 120.0f;
    update();
}

void QtHtmlWidget::ApplySelection(bm_text_selection_t* sel) {
    sel_text_.clear();
    sel_rects_.clear();
    if (sel) {
        if (sel->selected_text) sel_text_ = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) sel_rects_.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    update();
}

void QtHtmlWidget::ClearSelection() {
    if (sel_text_.empty() && sel_rects_.empty()) return;
    sel_text_.clear();
    sel_rects_.clear();
    update();
}

void QtHtmlWidget::CopySelection() {
    if (sel_text_.empty()) return;
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setText(QString::fromUtf8(sel_text_.c_str(), static_cast<qsizetype>(sel_text_.size())));
    }
}

const QImage* QtHtmlWidget::ResolveImage(const std::string& src, const std::string& baseurl) {
    if (src.empty()) return nullptr;
    auto it = image_cache_.find(src);
    if (it != image_cache_.end() && !it->second.isNull()) return &it->second;

    if (auto bytes = UiCommon::EmailImageCache::Instance().Resolve(src, baseurl, inline_assets_, decoded_b64_)) {
        QImage img;
        // Auto-detect PNG / JPEG / GIF / WebP / BMP
        if (img.loadFromData(bytes->data(), static_cast<int>(bytes->size())) && !img.isNull()) {
            auto [ins_it, _] = image_cache_.insert_or_assign(src, std::move(img));
            return &ins_it->second;
        }
    }
    return nullptr;
}

void BURNMAIL_CALL QtHtmlWidget::LoadImageCb(const char* src, const char* baseurl, bool, void* user_data) {
    auto* self = static_cast<QtHtmlWidget*>(user_data);
    if (!self || !src || !src[0]) return;
    std::string bu = baseurl ? baseurl : "";
    if (self->ResolveImage(src, bu)) return;

    std::string url = UiCommon::ResolveRemoteImageUrl(src, bu);
    if (!url.empty()) {
        QPointer<QtHtmlWidget> guard(self);
        UiCommon::EmailImageCache::Instance().RequestRemote(url, self->direct_proxy_, [guard]() {
            if (!guard) return;
            QMetaObject::invokeMethod(guard, [guard]() {
                if (guard && guard->doc_) {
                    guard->Relayout(guard->last_viewport_w_);
                }
            }, Qt::QueuedConnection);
        });
    }
}

void BURNMAIL_CALL QtHtmlWidget::GetImageSizeCb(const char* src, const char* baseurl, float* out_w, float* out_h, void* user_data) {
    auto* self = static_cast<QtHtmlWidget*>(user_data);
    if (out_w) *out_w = 0.0f;
    if (out_h) *out_h = 0.0f;
    if (!self || !src || !src[0]) return;
    std::string bu = baseurl ? baseurl : "";
    if (const QImage* img = self->ResolveImage(src, bu)) {
        float scale = (std::strncmp(src, "cid:math-", 9) == 0 || std::strncmp(src, "cid:typst-", 10) == 0) ? 2.0f : 1.0f;
        if (out_w) *out_w = static_cast<float>(img->width()) / scale;
        if (out_h) *out_h = static_cast<float>(img->height()) / scale;
    }
}

uintptr_t BURNMAIL_CALL QtHtmlWidget::CreateFontCb(
    const bm_font_desc_t* desc,
    bm_font_metrics_t* out_metrics,
    void*
) {
    if (!desc) return 0;
    QString family = QStringLiteral("Noto Sans");
    if (desc->family && desc->family[0]) {
        QString raw = QString::fromUtf8(desc->family).split(',').first().trimmed();
        raw.remove('"');
        raw.remove('\'');
        if (!raw.isEmpty() && raw != "sans-serif" && raw != "system-ui" && raw != "-apple-system") {
            if (raw == "monospace") family = QStringLiteral("Hack");
            else if (raw == "serif") family = QStringLiteral("Noto Serif");
            else family = raw;
        }
    }

    auto* obj = new QtFontObj{};
    obj->font = QFont(family);
    float px = desc->size_px > 0.0f ? desc->size_px : 14.0f;
    obj->font.setPixelSize(std::max(8, static_cast<int>(std::round(px))));
    int w = std::clamp(desc->weight > 0 ? desc->weight : 400, 100, 900);
    obj->font.setWeight(static_cast<QFont::Weight>(w));
    obj->font.setItalic(desc->italic);
    obj->underline   = desc->underline;
    obj->linethrough = desc->linethrough;
    obj->font.setUnderline(desc->underline);
    obj->font.setStrikeOut(desc->linethrough);

    QFontMetricsF fm(obj->font);
    obj->ascent  = static_cast<float>(fm.ascent());
    obj->descent = static_cast<float>(fm.descent());

    if (out_metrics) {
        out_metrics->ascent   = obj->ascent;
        out_metrics->descent  = obj->descent;
        out_metrics->height   = static_cast<float>(std::max(fm.height(), static_cast<qreal>(px * 1.35f)));
        out_metrics->x_height = static_cast<float>(fm.xHeight());
    }
    return reinterpret_cast<uintptr_t>(obj);
}

void BURNMAIL_CALL QtHtmlWidget::DeleteFontCb(uintptr_t font_handle, void*) {
    delete reinterpret_cast<QtFontObj*>(font_handle);
}

float BURNMAIL_CALL QtHtmlWidget::MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void*) {
    auto* obj = reinterpret_cast<QtFontObj*>(font_handle);
    if (!obj || !text_utf8 || !text_utf8[0]) return 0.0f;
    QFontMetricsF fm(obj->font);
    return static_cast<float>(fm.horizontalAdvance(QString::fromUtf8(text_utf8)));
}

bool QtHtmlWidget::LoadHtml(const std::string& html_utf8, float viewport_width) {
    Clear();
    bm_html_host_t host{};
    host.struct_size          = sizeof(host);
    host.default_font_family  = "Noto Sans";
    host.default_font_size_px = 14.0f;
    host.dpi                  = 96.0f;
    host.create_font          = &QtHtmlWidget::CreateFontCb;
    host.delete_font          = &QtHtmlWidget::DeleteFontCb;
    host.measure_text         = &QtHtmlWidget::MeasureTextCb;
    host.load_image           = &QtHtmlWidget::LoadImageCb;
    host.get_image_size       = &QtHtmlWidget::GetImageSizeCb;
    host.user_data            = this;

    bm_error_t* err = nullptr;
    if (bm_html_doc_create(html_utf8.c_str(), nullptr, &host, &doc_, &err) != BM_OK) {
        bm_error_free(err);
        return false;
    }
    Relayout(viewport_width);
    return true;
}

void QtHtmlWidget::Relayout(float viewport_width) {
    if (!doc_) return;
    last_viewport_w_ = viewport_width;
    if (draw_list_) { bm_draw_list_free(draw_list_); draw_list_ = nullptr; }

    float layout_w = std::max(260.0f, viewport_width - 28.0f);
    float cw = 0.0f, ch = 0.0f;
    if (bm_html_doc_layout(doc_, layout_w, &cw, &ch) != BM_OK) return;

    content_w_ = std::max(layout_w, cw);
    content_h_ = std::clamp(ch + 28.0f, 120.0f, 12000.0f);

    bm_rect_t clip{ 0.0f, 0.0f, content_w_, content_h_ };
    bm_error_t* err = nullptr;
    bm_html_doc_paint(doc_, 0.0f, 0.0f, &clip, &draw_list_, &err);
    bm_error_free(err);
    sel_text_.clear();
    sel_rects_.clear();

    setMinimumSize(static_cast<int>(std::ceil(content_w_)) + 28, static_cast<int>(std::ceil(content_h_)) + 24);
    resize(static_cast<int>(std::ceil(content_w_)) + 28, static_cast<int>(std::ceil(content_h_)) + 24);
    update();
}

void QtHtmlWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    p.fillRect(rect(), dark_bg_ ? QColor(0x1E, 0x1E, 0x1E) : Qt::white);
    if (!draw_list_) return;

    p.translate(14.0, 12.0);
    int clip_depth = 0;

    for (size_t i = 0; i < draw_list_->count; ++i) {
        const auto& cmd = draw_list_->commands[i];
        QRectF r(cmd.rect.x, cmd.rect.y, cmd.rect.width, cmd.rect.height);

        switch (cmd.kind) {
            case BM_DRAW_FILL_RECT: {
                QColor col = ToQColor(cmd.color);
                if (cmd.radius.top_left_x > 0.2f || cmd.radius.top_left_y > 0.2f) {
                    p.setPen(Qt::NoPen);
                    p.setBrush(col);
                    p.drawRoundedRect(r, cmd.radius.top_left_x, cmd.radius.top_left_y);
                } else {
                    p.fillRect(r, col);
                }
                break;
            }
            case BM_DRAW_TEXT: {
                auto* obj = reinterpret_cast<QtFontObj*>(cmd.font_handle);
                if (obj && cmd.text && cmd.text[0]) {
                    p.setFont(obj->font);
                    p.setPen(ToQColor(cmd.color));
                    // QPainter::drawText(QPointF) draws at the exact baseline y + obj->ascent
                    p.drawText(QPointF(cmd.rect.x, cmd.rect.y + obj->ascent), QString::fromUtf8(cmd.text));
                }
                break;
            }
            case BM_DRAW_BORDER: {
                auto draw_side = [&](const bm_border_side_t& s, QPointF a, QPointF b) {
                    if (s.style == BM_BORDER_NONE || s.width <= 0.0f || s.color.a == 0) return;
                    p.setPen(QPen(ToQColor(s.color), s.width));
                    p.drawLine(a, b);
                };
                draw_side(cmd.borders.top,    r.topLeft(),    r.topRight());
                draw_side(cmd.borders.bottom, r.bottomLeft(), r.bottomRight());
                draw_side(cmd.borders.left,   r.topLeft(),    r.bottomLeft());
                draw_side(cmd.borders.right,  r.topRight(),   r.bottomRight());
                break;
            }
            case BM_DRAW_LIST_MARKER: {
                QColor col = ToQColor(cmd.color);
                if (cmd.marker == BM_MARKER_CIRCLE) {
                    p.setPen(QPen(col, 1.0));
                    p.setBrush(Qt::NoBrush);
                    p.drawEllipse(r.center(), std::max(2.5, r.width() * 0.4), std::max(2.5, r.height() * 0.4));
                } else if (cmd.marker == BM_MARKER_SQUARE) {
                    p.fillRect(r, col);
                } else {
                    p.setPen(Qt::NoPen);
                    p.setBrush(col);
                    p.drawEllipse(r.center(), std::max(2.5, r.width() * 0.4), std::max(2.5, r.height() * 0.4));
                }
                break;
            }
            case BM_DRAW_PUSH_CLIP:
                p.save();
                p.setClipRect(r);
                ++clip_depth;
                break;
            case BM_DRAW_POP_CLIP:
                if (clip_depth > 0) { p.restore(); --clip_depth; }
                break;
            case BM_DRAW_IMAGE: {
                if (const QImage* img = (cmd.src && cmd.src[0]) ? ResolveImage(cmd.src, cmd.baseurl ? cmd.baseurl : "") : nullptr) {
                    p.save();
                    if (cmd.radius.top_left_x > 0.2f) {
                        QPainterPath clip_path;
                        clip_path.addRoundedRect(r, cmd.radius.top_left_x, cmd.radius.top_left_y);
                        p.setClipPath(clip_path);
                    }
                    p.drawImage(r, *img);
                    p.restore();
                } else {
                    p.fillRect(r, QColor(0xEE, 0xF2, 0xF6));
                }
                break;
            }
        }
    }
    while (clip_depth-- > 0) p.restore();

    if (!sel_rects_.empty()) {
        QColor hi = palette().highlight().color();
        hi.setAlpha(82);
        p.setPen(Qt::NoPen);
        p.setBrush(hi);
        for (const auto& sr : sel_rects_) {
            p.drawRoundedRect(QRectF(sr.x, sr.y, sr.width, sr.height), 2.0, 2.0);
        }
    }
}

void QtHtmlWidget::mousePressEvent(QMouseEvent* event) {
    if (!doc_ || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    setFocus(Qt::MouseFocusReason);
    selecting_    = true;
    dragged_      = false;
    sel_anchor_x_ = static_cast<float>(event->position().x() - 14.0);
    sel_anchor_y_ = static_cast<float>(event->position().y() - 12.0);
    ClearSelection();
    event->accept();
}

void QtHtmlWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!doc_) return;
    float lx = static_cast<float>(event->position().x() - 14.0);
    float ly = static_cast<float>(event->position().y() - 12.0);
    if (selecting_) {
        if (!dragged_ && (std::fabs(lx - sel_anchor_x_) > 3.0f || std::fabs(ly - sel_anchor_y_) > 3.0f)) {
            dragged_ = true;
        }
        if (dragged_) {
            bm_text_selection_t* sel = nullptr;
            bm_error_t* err = nullptr;
            bm_html_doc_select_range(doc_, sel_anchor_x_, sel_anchor_y_, lx, ly, &sel, &err);
            bm_error_free(err);
            ApplySelection(sel);
        }
        event->accept();
        return;
    }
    char* url = bm_html_doc_hit_test_link(doc_, lx, ly);
    setCursor(url ? Qt::PointingHandCursor : Qt::IBeamCursor);
    bm_string_free(url);
}

void QtHtmlWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (!doc_ || event->button() != Qt::LeftButton) return;
    bool was_dragged = dragged_;
    selecting_ = false;
    dragged_   = false;
    if (!was_dragged) {
        char* url = bm_html_doc_hit_test_link(doc_, static_cast<float>(event->position().x() - 14.0),
                                              static_cast<float>(event->position().y() - 12.0));
        if (url) {
            QString qurl = QString::fromUtf8(url);
            bm_string_free(url);
            emit linkActivated(qurl);
        }
    }
}

void QtHtmlWidget::mouseDoubleClickEvent(QMouseEvent* event) {
    if (!doc_ || event->button() != Qt::LeftButton) return;
    float lx = static_cast<float>(event->position().x() - 14.0);
    float ly = static_cast<float>(event->position().y() - 12.0);
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    bm_html_doc_select_word(doc_, lx, ly, &sel, &err);
    bm_error_free(err);
    ApplySelection(sel);
    event->accept();
}

void QtHtmlWidget::keyPressEvent(QKeyEvent* event) {
    if (event->matches(QKeySequence::Copy)) {
        CopySelection();
        event->accept();
        return;
    }
    if (event->matches(QKeySequence::SelectAll) && doc_) {
        bm_text_selection_t* sel = nullptr;
        bm_error_t* err = nullptr;
        bm_html_doc_select_all(doc_, &sel, &err);
        bm_error_free(err);
        ApplySelection(sel);
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void QtHtmlWidget::contextMenuEvent(QContextMenuEvent* event) {
    if (!doc_) return;
    QMenu menu(this);
    QAction* copy_act = menu.addAction(QStringLiteral("Copy"));
    copy_act->setShortcut(QKeySequence::Copy);
    copy_act->setEnabled(!sel_text_.empty());
    connect(copy_act, &QAction::triggered, this, &QtHtmlWidget::CopySelection);

    QAction* all_act = menu.addAction(QStringLiteral("Select All"));
    all_act->setShortcut(QKeySequence::SelectAll);
    connect(all_act, &QAction::triggered, this, [this]() {
        if (!doc_) return;
        bm_text_selection_t* sel = nullptr;
        bm_error_t* err = nullptr;
        bm_html_doc_select_all(doc_, &sel, &err);
        bm_error_free(err);
        ApplySelection(sel);
    });

    menu.exec(event->globalPos());
}

} // namespace BurnMail::QtBreeze
