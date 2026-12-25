#pragma once

#include "pch.h"

namespace BurnMail::Fluent2 {

class HtmlRendererD2D {
public:
    HtmlRendererD2D();
    ~HtmlRendererD2D();

    HtmlRendererD2D(const HtmlRendererD2D&) = delete;
    HtmlRendererD2D& operator=(const HtmlRendererD2D&) = delete;

    bool LoadHtml(const std::string& html_utf8, float viewport_width);
    bool RenderToBitmap(
        float viewport_width,
        float dpi_scale,
        winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap& out_bitmap,
        float& out_logical_width,
        float& out_logical_height
    );

    // Returns UTF-8 URL if (x, y) in logical DIPs hits an <a> tag, or empty string.
    std::string HitTestLink(float logical_x, float logical_y);

private:
    static uintptr_t BURNMAIL_CALL CreateFontCb(const bm_font_desc_t* desc, bm_font_metrics_t* out_metrics, void* user_data);
    static void BURNMAIL_CALL DeleteFontCb(uintptr_t font_handle, void* user_data);
    static float BURNMAIL_CALL MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void* user_data);

    winrt::com_ptr<ID2D1Factory> d2d_factory_;
    winrt::com_ptr<IDWriteFactory> dwrite_factory_;
    winrt::com_ptr<IWICImagingFactory> wic_factory_;

    bm_html_doc_t* doc_ = nullptr;
    float last_width_ = 0.0f;
};

} // namespace BurnMail::Fluent2
