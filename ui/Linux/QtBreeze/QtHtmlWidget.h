#pragma once

#include <burnmail/burnmail.h>
#include "../../Common/EmailImageCache.h"

#include <QImage>
#include <QPointer>
#include <QWidget>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::QtBreeze {

// Native Qt 6 QWidget rendering BurnMail's litehtml draw-list C ABI via QPainter
// with exact shared CJK/Latin baseline alignment and cid:/data:image/png support.
class QtHtmlWidget : public QWidget {
    Q_OBJECT
public:
    explicit QtHtmlWidget(QWidget* parent = nullptr);
    ~QtHtmlWidget() override;

    void SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets);
    void ClearInlineAssets();
    void SetDarkBackground(bool dark);
    void SetDirectProxy(bool direct) { direct_proxy_ = direct; }

    bool LoadHtml(const std::string& html_utf8, float viewport_width);
    void Relayout(float viewport_width);
    void Clear();
    bool HasDocument() const { return doc_ != nullptr; }

signals:
    void linkActivated(const QString& url);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    static uintptr_t BURNMAIL_CALL CreateFontCb(const bm_font_desc_t* desc, bm_font_metrics_t* out_metrics, void* user_data);
    static void BURNMAIL_CALL DeleteFontCb(uintptr_t font_handle, void* user_data);
    static float BURNMAIL_CALL MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void* user_data);
    static void BURNMAIL_CALL LoadImageCb(const char* src, const char* baseurl, bool redraw_on_ready, void* user_data);
    static void BURNMAIL_CALL GetImageSizeCb(const char* src, const char* baseurl, float* out_w, float* out_h, void* user_data);

    const QImage* ResolveImage(const std::string& src, const std::string& baseurl = {});

    void ApplySelection(bm_text_selection_t* sel);
    void ClearSelection();
    void CopySelection();

    bm_html_doc_t*  doc_             = nullptr;
    bm_draw_list_t* draw_list_       = nullptr;
    float           last_viewport_w_ = 300.0f;
    float           content_w_       = 300.0f;
    float           content_h_       = 120.0f;
    bool            dark_bg_         = false;
    bool            direct_proxy_    = false;
    bool            selecting_       = false;
    bool            dragged_         = false;
    float           sel_anchor_x_    = 0.0f;
    float           sel_anchor_y_    = 0.0f;
    std::string     sel_text_;
    std::vector<bm_rect_t> sel_rects_;

    std::unordered_map<std::string, std::vector<uint8_t>> inline_assets_;
    std::unordered_map<std::string, UiCommon::EmailImageCache::BytesPtr> decoded_b64_;
    std::unordered_map<std::string, QImage>               image_cache_;
};

} // namespace BurnMail::QtBreeze
