#pragma once

#include "pch.h"
#include "../../Common/EmailImageCache.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::Fluent2 {

class HtmlRendererD2D {
public:
    HtmlRendererD2D();
    ~HtmlRendererD2D();

    HtmlRendererD2D(const HtmlRendererD2D&) = delete;
    HtmlRendererD2D& operator=(const HtmlRendererD2D&) = delete;

    void SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets);
    void ClearInlineAssets();
    void SetDarkBackground(bool dark) { dark_bg_ = dark; }
    void SetDirectProxy(bool direct) { direct_proxy_ = direct; }
    void SetOnImageReady(std::function<void()> cb) { on_image_ready_ = std::move(cb); }

    bool LoadHtml(const std::string& html_utf8, float viewport_width);
    bool RenderToBitmap(
        float viewport_width,
        float dpi_scale,
        winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap& out_bitmap,
        float& out_logical_width,
        float& out_logical_height
    );

    struct TextSelection {
        std::string            text;
        std::vector<bm_rect_t> rects;
    };

    // Returns UTF-8 URL if (x, y) in logical DIPs hits an <a> tag, or empty string.
    std::string HitTestLink(float logical_x, float logical_y);
    TextSelection SelectRange(float anchor_x, float anchor_y, float focus_x, float focus_y);
    TextSelection SelectWord(float logical_x, float logical_y);
    TextSelection SelectAll();

private:
    static uintptr_t BURNMAIL_CALL CreateFontCb(const bm_font_desc_t* desc, bm_font_metrics_t* out_metrics, void* user_data);
    static void BURNMAIL_CALL DeleteFontCb(uintptr_t font_handle, void* user_data);
    static float BURNMAIL_CALL MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void* user_data);
    static void BURNMAIL_CALL LoadImageCb(const char* src, const char* baseurl, bool redraw_on_ready, void* user_data);
    static void BURNMAIL_CALL GetImageSizeCb(const char* src, const char* baseurl, float* out_w, float* out_h, void* user_data);

    UiCommon::EmailImageCache::BytesPtr ResolveImageBytes(const std::string& src, const std::string& baseurl = {});

    winrt::com_ptr<ID2D1Factory> d2d_factory_;
    winrt::com_ptr<IDWriteFactory> dwrite_factory_;
    winrt::com_ptr<IWICImagingFactory> wic_factory_;

    bm_html_doc_t* doc_ = nullptr;
    float last_width_ = 0.0f;
    bool dark_bg_ = false;
    bool direct_proxy_ = false;
    std::function<void()> on_image_ready_;
    std::unordered_map<std::string, std::vector<uint8_t>> inline_assets_;
    std::unordered_map<std::string, UiCommon::EmailImageCache::BytesPtr> decoded_b64_;
};

} // namespace BurnMail::Fluent2
