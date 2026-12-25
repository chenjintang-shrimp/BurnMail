#include "QtHtmlWidget.h"

#include <QFont>
#include <QFontMetricsF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace BurnMail::QtBreeze {
namespace {

struct QtFontObj {
    QFont font;
    bool  underline   = false;
    bool  linethrough = false;
};

QColor ToQColor(const bm_color_t& c) {
    return QColor(c.r, c.g, c.b, c.a);
}

} // namespace

QtHtmlWidget::QtHtmlWidget(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(120);
}

QtHtmlWidget::~QtHtmlWidget() {
    Clear();
}

void QtHtmlWidget::Clear() {
    if (draw_list_) { bm_draw_list_free(draw_list_); draw_list_ = nullptr; }
    if (doc_)       { bm_html_doc_destroy(doc_);     doc_ = nullptr; }
    content_w_ = 300.0f;
    content_h_ = 120.0f;
    update();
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

    if (out_metrics) {
        QFontMetricsF fm(obj->font);
        out_metrics->ascent   = static_cast<float>(fm.ascent());
        out_metrics->descent  = static_cast<float>(fm.descent());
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

    setMinimumSize(static_cast<int>(std::ceil(content_w_)) + 28, static_cast<int>(std::ceil(content_h_)) + 24);
    resize(static_cast<int>(std::ceil(content_w_)) + 28, static_cast<int>(std::ceil(content_h_)) + 24);
    update();
}

void QtHtmlWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.fillRect(rect(), Qt::white);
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
                    QFontMetricsF fm(obj->font);
                    p.drawText(QPointF(cmd.rect.x, cmd.rect.y + fm.ascent()), QString::fromUtf8(cmd.text));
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
            case BM_DRAW_IMAGE:
                p.fillRect(r, QColor(0xEE, 0xF2, 0xF6));
                break;
        }
    }
    while (clip_depth-- > 0) p.restore();
}

void QtHtmlWidget::mouseMoveEvent(QMouseEvent* event) {
    if (!doc_) return;
    char* url = bm_html_doc_hit_test_link(doc_, static_cast<float>(event->position().x() - 14.0),
                                          static_cast<float>(event->position().y() - 12.0));
    setCursor(url ? Qt::PointingHandCursor : Qt::ArrowCursor);
    bm_string_free(url);
}

void QtHtmlWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (!doc_ || event->button() != Qt::LeftButton) return;
    char* url = bm_html_doc_hit_test_link(doc_, static_cast<float>(event->position().x() - 14.0),
                                          static_cast<float>(event->position().y() - 12.0));
    if (url) {
        QString qurl = QString::fromUtf8(url);
        bm_string_free(url);
        emit linkActivated(qurl);
    }
}

} // namespace BurnMail::QtBreeze
