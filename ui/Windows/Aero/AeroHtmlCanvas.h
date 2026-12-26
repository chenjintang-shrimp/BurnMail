#pragma once

#include <burnmail/burnmail.h>
#include "../../Common/EmailImageCache.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::Aero {

class AeroHtmlCanvas {
public:
    AeroHtmlCanvas() = default;
    ~AeroHtmlCanvas();

    AeroHtmlCanvas(const AeroHtmlCanvas&) = delete;
    AeroHtmlCanvas& operator=(const AeroHtmlCanvas&) = delete;

    void SetDWriteFactory(IDWriteFactory* dwrite) { dwrite_ = dwrite; }
    void SetDirectProxy(bool direct) { direct_proxy_ = direct; }
    void SetOnImageReady(std::function<void()> cb) { on_image_ready_ = std::move(cb); }
    void SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets);
    void ClearInlineAssets();

    bool LoadHtml(const std::string& html, float viewport_width);
    void Layout(float viewport_width, bool force = false);
    void Clear();

    void Draw(
        ID2D1RenderTarget* rt,
        ID2D1SolidColorBrush* brush,
        float origin_x,
        float origin_y,
        float clip_left,
        float clip_top,
        float clip_right,
        float clip_bottom,
        float scroll_y,
        float alpha = 1.0f
    );

    std::string HitTestLink(float local_x, float local_y) const;
    bool SelectRange(float anchor_x, float anchor_y, float focus_x, float focus_y);
    bool SelectWord(float x, float y);
    bool SelectAll();
    void ClearSelection();
    bool HasSelection() const { return !sel_text_.empty(); }
    const std::string& SelectedText() const { return sel_text_; }

    bool HasDocument() const { return doc_ != nullptr; }
    float ContentWidth() const { return content_w_; }
    float ContentHeight() const { return content_h_; }

private:
    struct FontEntry {
        IDWriteTextFormat* format      = nullptr;
        float              size        = 14.5f;
        float              ascent      = 12.0f;
        bool               underline   = false;
        bool               linethrough = false;
    };

    static uintptr_t BURNMAIL_CALL CbCreateFont(const bm_font_desc_t* desc, bm_font_metrics_t* out_metrics, void* ud);
    static void BURNMAIL_CALL CbDeleteFont(uintptr_t font, void* ud);
    static float BURNMAIL_CALL CbMeasureText(const char* text_utf8, uintptr_t font, void* ud);
    static void BURNMAIL_CALL CbLoadImage(const char* src, const char* baseurl, bool redraw_on_ready, void* ud);
    static void BURNMAIL_CALL CbGetImageSize(const char* src, const char* baseurl, float* out_w, float* out_h, void* ud);

    UiCommon::EmailImageCache::BytesPtr ResolveImageBytes(const std::string& src, const std::string& baseurl = {});
    ID2D1Bitmap* ResolveBitmap(ID2D1RenderTarget* rt, const std::string& src, const std::string& baseurl = {});
    void ClearBitmapCache();

    IDWriteFactory*                          dwrite_    = nullptr;
    IWICImagingFactory*                      wic_       = nullptr;
    ID2D1RenderTarget*                       cached_rt_ = nullptr;
    bm_html_doc_t*                           doc_       = nullptr;
    bm_draw_list_t*                          draw_list_ = nullptr;
    uintptr_t                                next_font_ = 1;
    bool                                     direct_proxy_ = false;
    std::function<void()>                    on_image_ready_;
    std::unordered_map<uintptr_t, FontEntry> fonts_;
    std::unordered_map<std::string, std::vector<uint8_t>> inline_assets_;
    std::unordered_map<std::string, UiCommon::EmailImageCache::BytesPtr> decoded_b64_;
    std::unordered_map<std::string, ID2D1Bitmap*>         bitmap_cache_;
    float                                    layout_w_  = 0.0f;
    float                                    content_w_ = 0.0f;
    float                                    content_h_ = 0.0f;
    std::string                              sel_text_;
    std::vector<bm_rect_t>                   sel_rects_;
};

} // namespace BurnMail::Aero
