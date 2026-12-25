#pragma once

#include <burnmail/burnmail.h>

#include <QWidget>
#include <string>

namespace BurnMail::QtBreeze {

// Native QPainter backend for BurnMail's litehtml draw-list C ABI:
// zero WebEngine memory bloat, crisp HiDPI rendering, native hyperlink clicking!
class QtHtmlWidget : public QWidget {
    Q_OBJECT
public:
    explicit QtHtmlWidget(QWidget* parent = nullptr);
    ~QtHtmlWidget() override;

    bool LoadHtml(const std::string& html_utf8, float viewport_width);
    void Relayout(float viewport_width);
    void Clear();
    bool HasDocument() const { return doc_ != nullptr; }

signals:
    void linkActivated(const QString& url);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;

private:
    static uintptr_t BURNMAIL_CALL CreateFontCb(const bm_font_desc_t* desc, bm_font_metrics_t* out_metrics, void* user_data);
    static void BURNMAIL_CALL DeleteFontCb(uintptr_t font_handle, void* user_data);
    static float BURNMAIL_CALL MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void* user_data);

    bm_html_doc_t*  doc_       = nullptr;
    bm_draw_list_t* draw_list_ = nullptr;
    float           content_w_ = 300.0f;
    float           content_h_ = 120.0f;
};

} // namespace BurnMail::QtBreeze
