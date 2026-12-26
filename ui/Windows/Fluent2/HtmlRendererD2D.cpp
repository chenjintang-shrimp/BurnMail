#include "pch.h"
#include "HtmlRendererD2D.h"
#include "../Common/WinMathPngRenderer.h"

#include <wrl/client.h>
#include <robuffer.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace BurnMail::Fluent2 {
namespace {

std::wstring Utf8ToWide(const char* s) {
    if (!s || s[0] == '\0') return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

D2D1_COLOR_F ToD2DColor(const bm_color_t& c) {
    return D2D1::ColorF(c.r / 255.0f, c.g / 255.0f, c.b / 255.0f, c.a / 255.0f);
}

struct DWriteFontObj {
    winrt::com_ptr<IDWriteTextFormat> format;
    bool underline = false;
    bool linethrough = false;
    float size_px = 15.0f;
    float ascent = 12.0f;
};

} // namespace

HtmlRendererD2D::HtmlRendererD2D() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_factory_.put());
    DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwrite_factory_.put())
    );
    CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(wic_factory_.put())
    );
}

HtmlRendererD2D::~HtmlRendererD2D() {
    if (doc_) {
        bm_html_doc_destroy(doc_);
        doc_ = nullptr;
    }
}

void HtmlRendererD2D::SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets) {
    decoded_b64_.clear();
    inline_assets_ = std::move(assets);
}

void HtmlRendererD2D::ClearInlineAssets() {
    decoded_b64_.clear();
    inline_assets_.clear();
}

UiCommon::EmailImageCache::BytesPtr HtmlRendererD2D::ResolveImageBytes(const std::string& src, const std::string& baseurl) {
    return UiCommon::EmailImageCache::Instance().Resolve(src, baseurl, inline_assets_, decoded_b64_);
}

uintptr_t BURNMAIL_CALL HtmlRendererD2D::CreateFontCb(
    const bm_font_desc_t* desc,
    bm_font_metrics_t* out_metrics,
    void* user_data
) {
    auto* self = static_cast<HtmlRendererD2D*>(user_data);
    if (!self || !self->dwrite_factory_ || !desc) return 0;

    std::wstring family = L"Segoe UI";
    if (desc->family && desc->family[0] != '\0') {
        std::string raw(desc->family);
        size_t comma = raw.find(',');
        if (comma != std::string::npos) raw = raw.substr(0, comma);
        raw.erase(std::remove(raw.begin(), raw.end(), '"'), raw.end());
        raw.erase(std::remove(raw.begin(), raw.end(), '\''), raw.end());
        if (!raw.empty() && raw != "sans-serif" && raw != "system-ui" && raw != "-apple-system") {
            if (raw == "monospace") family = L"Cascadia Mono";
            else if (raw == "serif") family = L"Georgia";
            else family = Utf8ToWide(raw.c_str());
        }
    }

    float size_px = desc->size_px > 0.0f ? desc->size_px : 15.0f;
    DWRITE_FONT_WEIGHT weight = static_cast<DWRITE_FONT_WEIGHT>(
        std::clamp(desc->weight > 0 ? desc->weight : 400, 100, 950)
    );
    DWRITE_FONT_STYLE style = desc->italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;

    auto* obj = new DWriteFontObj{};
    obj->underline = desc->underline;
    obj->linethrough = desc->linethrough;
    obj->size_px = size_px;
    obj->ascent = size_px * 1.10f;

    HRESULT hr = self->dwrite_factory_->CreateTextFormat(
        family.c_str(), nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, size_px, L"zh-CN", obj->format.put()
    );
    if (FAILED(hr) || !obj->format) {
        self->dwrite_factory_->CreateTextFormat(
            L"Segoe UI", nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, size_px, L"zh-CN", obj->format.put()
        );
    }

    if (obj->format) obj->format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    float hgt = size_px * 1.45f;
    float asc = size_px * 1.10f;
    float dsc = size_px * 0.35f;
    if (obj->format) {
        winrt::com_ptr<IDWriteTextLayout> sample;
        const wchar_t* probe = L"Ag\u4E2D";
        if (SUCCEEDED(self->dwrite_factory_->CreateTextLayout(
                probe, 3, obj->format.get(), 10000.0f, 10000.0f, sample.put()))) {
            DWRITE_LINE_METRICS lm{};
            UINT32 actual = 0;
            if (SUCCEEDED(sample->GetLineMetrics(&lm, 1, &actual)) && actual >= 1 && lm.height > 0.0f) {
                hgt = lm.height;
                asc = lm.baseline;
                dsc = std::max(1.0f, lm.height - lm.baseline);
            }
        }
    }
    obj->ascent = asc;

    if (out_metrics) {
        out_metrics->height = hgt;
        out_metrics->ascent = asc;
        out_metrics->descent = dsc;
        out_metrics->x_height = size_px * 0.52f;
    }

    return reinterpret_cast<uintptr_t>(obj);
}

void BURNMAIL_CALL HtmlRendererD2D::DeleteFontCb(uintptr_t font_handle, void*) {
    delete reinterpret_cast<DWriteFontObj*>(font_handle);
}

float BURNMAIL_CALL HtmlRendererD2D::MeasureTextCb(
    const char* text_utf8,
    uintptr_t font_handle,
    void* user_data
) {
    auto* self = static_cast<HtmlRendererD2D*>(user_data);
    auto* font = reinterpret_cast<DWriteFontObj*>(font_handle);
    if (!self || !self->dwrite_factory_ || !font || !font->format || !text_utf8 || text_utf8[0] == '\0') {
        return 0.0f;
    }

    std::wstring wtext = Utf8ToWide(text_utf8);
    if (wtext.empty()) return 0.0f;

    winrt::com_ptr<IDWriteTextLayout> layout;
    if (FAILED(self->dwrite_factory_->CreateTextLayout(
            wtext.c_str(), static_cast<UINT32>(wtext.size()), font->format.get(), 100000.0f, 100000.0f, layout.put()))) {
        return static_cast<float>(wtext.size()) * font->size_px * 0.55f;
    }

    DWRITE_TEXT_METRICS metrics{};
    if (SUCCEEDED(layout->GetMetrics(&metrics))) {
        return metrics.widthIncludingTrailingWhitespace;
    }
    return 0.0f;
}

void BURNMAIL_CALL HtmlRendererD2D::LoadImageCb(const char* src, const char* baseurl, bool, void* user_data) {
    auto* self = static_cast<HtmlRendererD2D*>(user_data);
    if (!self || !src || !src[0]) return;
    std::string url = UiCommon::ResolveRemoteImageUrl(src, baseurl ? baseurl : "");
    if (!url.empty()) {
        UiCommon::EmailImageCache::Instance().RequestRemote(url, self->direct_proxy_, self->on_image_ready_);
    }
}

void BURNMAIL_CALL HtmlRendererD2D::GetImageSizeCb(const char* src, const char* baseurl, float* out_w, float* out_h, void* user_data) {
    auto* self = static_cast<HtmlRendererD2D*>(user_data);
    if (out_w) *out_w = 0.0f;
    if (out_h) *out_h = 0.0f;
    if (!self || !src || !src[0]) return;
    if (auto bytes = self->ResolveImageBytes(src, baseurl ? baseurl : "")) {
        uint32_t pw = 0, ph = 0;
        if (UiCommon::ParseImageDims(bytes->data(), bytes->size(), pw, ph)) {
            float scale = (std::strncmp(src, "cid:math-", 9) == 0 || std::strncmp(src, "cid:typst-", 10) == 0) ? 2.0f : 1.0f;
            if (out_w) *out_w = static_cast<float>(pw) / scale;
            if (out_h) *out_h = static_cast<float>(ph) / scale;
        }
    }
}

bool HtmlRendererD2D::LoadHtml(const std::string& html_utf8, float viewport_width) {
    if (doc_) {
        bm_html_doc_destroy(doc_);
        doc_ = nullptr;
    }

    bm_html_host_t host{};
    host.struct_size = sizeof(host);
    host.default_font_family = "Segoe UI";
    host.default_font_size_px = 14.5f;
    host.dpi = 96.0f;
    host.create_font = &HtmlRendererD2D::CreateFontCb;
    host.delete_font = &HtmlRendererD2D::DeleteFontCb;
    host.measure_text = &HtmlRendererD2D::MeasureTextCb;
    host.load_image = &HtmlRendererD2D::LoadImageCb;
    host.get_image_size = &HtmlRendererD2D::GetImageSizeCb;
    host.user_data = this;

    bm_error_t* err = nullptr;
    if (bm_html_doc_create(html_utf8.c_str(), nullptr, &host, &doc_, &err) != BM_OK) {
        bm_error_free(err);
        return false;
    }

    last_width_ = std::max(240.0f, viewport_width);
    float cw = 0.0f, ch = 0.0f;
    return bm_html_doc_layout(doc_, last_width_, &cw, &ch) == BM_OK;
}

bool HtmlRendererD2D::RenderToBitmap(
    float viewport_width,
    float dpi_scale,
    winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap& out_bitmap,
    float& out_logical_width,
    float& out_logical_height
) {
    if (!doc_ || !d2d_factory_ || !wic_factory_) return false;

    float layout_w = std::max(240.0f, viewport_width);
    float content_w = 0.0f, content_h = 0.0f;
    if (bm_html_doc_layout(doc_, layout_w, &content_w, &content_h) != BM_OK) {
        return false;
    }

    out_logical_width = std::max(layout_w, content_w);
    out_logical_height = std::clamp(content_h + 24.0f, 80.0f, 8192.0f);

    float scale = std::clamp(dpi_scale, 1.0f, 3.0f);
    UINT px_w = static_cast<UINT>(std::ceil(out_logical_width * scale));
    UINT px_h = static_cast<UINT>(std::ceil(out_logical_height * scale));
    if (px_w == 0 || px_h == 0) return false;

    bm_draw_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    bm_rect_t clip{0.0f, 0.0f, out_logical_width, out_logical_height};
    if (bm_html_doc_paint(doc_, 0.0f, 0.0f, &clip, &list, &err) != BM_OK || !list) {
        bm_error_free(err);
        return false;
    }

    winrt::com_ptr<IWICBitmap> wic_bmp;
    HRESULT hr = wic_factory_->CreateBitmap(
        px_w, px_h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wic_bmp.put()
    );
    if (FAILED(hr)) {
        bm_draw_list_free(list);
        return false;
    }

    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f * scale,
        96.0f * scale
    );
    winrt::com_ptr<ID2D1RenderTarget> rt;
    hr = d2d_factory_->CreateWicBitmapRenderTarget(wic_bmp.get(), props, rt.put());
    if (FAILED(hr)) {
        bm_draw_list_free(list);
        return false;
    }

    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt->BeginDraw();
    rt->Clear(dark_bg_ ? D2D1::ColorF(0.118f, 0.118f, 0.118f, 1.0f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));

    winrt::com_ptr<ID2D1SolidColorBrush> brush;
    rt->CreateSolidColorBrush(D2D1::ColorF(D2D1::ColorF::Black), brush.put());

    std::unordered_map<std::string, ID2D1Bitmap*> pass_bmps;
    int clip_depth = 0;
    for (size_t i = 0; i < list->count; ++i) {
        const auto& cmd = list->commands[i];
        D2D1_RECT_F r = D2D1::RectF(
            cmd.rect.x,
            cmd.rect.y,
            cmd.rect.x + cmd.rect.width,
            cmd.rect.y + cmd.rect.height
        );

        switch (cmd.kind) {
            case BM_DRAW_FILL_RECT: {
                brush->SetColor(ToD2DColor(cmd.color));
                float rx = cmd.radius.top_left_x;
                float ry = cmd.radius.top_left_y;
                if (rx > 0.0f || ry > 0.0f) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(r, rx, ry), brush.get());
                } else {
                    rt->FillRectangle(r, brush.get());
                }
                break;
            }
            case BM_DRAW_TEXT: {
                auto* font = reinterpret_cast<DWriteFontObj*>(cmd.font_handle);
                if (font && font->format && cmd.text) {
                    std::wstring wtext = Utf8ToWide(cmd.text);
                    if (!wtext.empty()) {
                        brush->SetColor(ToD2DColor(cmd.color));
                        winrt::com_ptr<IDWriteTextLayout> layout;
                        if (SUCCEEDED(dwrite_factory_->CreateTextLayout(
                                wtext.c_str(),
                                static_cast<UINT32>(wtext.size()),
                                font->format.get(),
                                100000.0f,
                                100000.0f,
                                layout.put()))) {
                            DWRITE_LINE_METRICS lm{};
                            UINT32 cnt = 0;
                            float draw_y = cmd.rect.y;
                            if (SUCCEEDED(layout->GetLineMetrics(&lm, 1, &cnt)) && cnt >= 1 && lm.baseline > 0.0f) {
                                draw_y = cmd.rect.y + (font->ascent - lm.baseline);
                            }
                            DWRITE_TEXT_RANGE range{0, static_cast<UINT32>(wtext.size())};
                            if (font->underline) layout->SetUnderline(TRUE, range);
                            if (font->linethrough) layout->SetStrikethrough(TRUE, range);
                            rt->DrawTextLayout(D2D1::Point2F(cmd.rect.x, draw_y), layout.get(), brush.get());
                        }
                    }
                }
                break;
            }
            case BM_DRAW_BORDER: {
                auto draw_side = [&](const bm_border_side_t& s, D2D1_POINT_2F p0, D2D1_POINT_2F p1) {
                    if (s.style == BM_BORDER_NONE || s.width <= 0.0f || s.color.a == 0) return;
                    brush->SetColor(ToD2DColor(s.color));
                    rt->DrawLine(p0, p1, brush.get(), s.width);
                };
                draw_side(cmd.borders.top, D2D1::Point2F(r.left, r.top), D2D1::Point2F(r.right, r.top));
                draw_side(cmd.borders.bottom, D2D1::Point2F(r.left, r.bottom), D2D1::Point2F(r.right, r.bottom));
                draw_side(cmd.borders.left, D2D1::Point2F(r.left, r.top), D2D1::Point2F(r.left, r.bottom));
                draw_side(cmd.borders.right, D2D1::Point2F(r.right, r.top), D2D1::Point2F(r.right, r.bottom));
                break;
            }
            case BM_DRAW_LIST_MARKER: {
                brush->SetColor(ToD2DColor(cmd.color));
                D2D1_ELLIPSE el = D2D1::Ellipse(
                    D2D1::Point2F((r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f),
                    std::max(2.5f, cmd.rect.width * 0.4f),
                    std::max(2.5f, cmd.rect.height * 0.4f)
                );
                if (cmd.marker == BM_MARKER_CIRCLE) rt->DrawEllipse(el, brush.get(), 1.0f);
                else if (cmd.marker == BM_MARKER_SQUARE) rt->FillRectangle(r, brush.get());
                else rt->FillEllipse(el, brush.get());
                break;
            }
            case BM_DRAW_PUSH_CLIP:
                rt->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
                ++clip_depth;
                break;
            case BM_DRAW_POP_CLIP:
                if (clip_depth > 0) {
                    rt->PopAxisAlignedClip();
                    --clip_depth;
                }
                break;
            case BM_DRAW_IMAGE: {
                ID2D1Bitmap* bmp = nullptr;
                if (cmd.src && cmd.src[0] && cmd.rect.width > 0.5f && cmd.rect.height > 0.5f) {
                    std::string key(cmd.src);
                    auto bit = pass_bmps.find(key);
                    if (bit != pass_bmps.end()) {
                        bmp = bit->second;
                    } else {
                        if (auto bytes = ResolveImageBytes(key, cmd.baseurl ? cmd.baseurl : "")) {
                            bmp = WinCommon::detail::DecodeImageBytesToD2DBitmap(wic_factory_.get(), rt.get(), bytes->data(), bytes->size());
                        }
                        pass_bmps[key] = bmp;
                    }
                }
                if (bmp) {
                    rt->DrawBitmap(bmp, r, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                } else {
                    brush->SetColor(D2D1::ColorF(0.92f, 0.94f, 0.97f, 1.0f));
                    rt->FillRoundedRectangle(D2D1::RoundedRect(r, 6.0f, 6.0f), brush.get());
                }
                break;
            }
        }
    }
    while (clip_depth-- > 0) {
        rt->PopAxisAlignedClip();
    }

    rt->EndDraw();
    for (auto& kv : pass_bmps) if (kv.second) kv.second->Release();
    bm_draw_list_free(list);

    winrt::Microsoft::UI::Xaml::Media::Imaging::WriteableBitmap wb(
        static_cast<int32_t>(px_w), static_cast<int32_t>(px_h)
    );
    auto buf = wb.PixelBuffer();
    auto byte_access = buf.as<Windows::Storage::Streams::IBufferByteAccess>();
    uint8_t* dst = nullptr;
    if (FAILED(byte_access->Buffer(&dst)) || !dst) return false;

    WICRect lock_rect{0, 0, static_cast<INT>(px_w), static_cast<INT>(px_h)};
    winrt::com_ptr<IWICBitmapLock> lock;
    if (FAILED(wic_bmp->Lock(&lock_rect, WICBitmapLockRead, lock.put()))) return false;

    UINT stride = 0, buf_size = 0;
    BYTE* src = nullptr;
    lock->GetStride(&stride);
    lock->GetDataPointer(&buf_size, &src);
    UINT row_bytes = px_w * 4;
    for (UINT y = 0; y < px_h; ++y) {
        std::memcpy(dst + y * row_bytes, src + y * stride, row_bytes);
    }

    out_bitmap = wb;
    return true;
}

std::string HtmlRendererD2D::HitTestLink(float logical_x, float logical_y) {
    if (!doc_) return {};
    char* url = bm_html_doc_hit_test_link(doc_, logical_x, logical_y);
    if (!url) return {};
    std::string result(url);
    bm_string_free(url);
    return result;
}

HtmlRendererD2D::TextSelection HtmlRendererD2D::SelectRange(float anchor_x, float anchor_y, float focus_x, float focus_y) {
    TextSelection out;
    if (!doc_) return out;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    if (bm_html_doc_select_range(doc_, anchor_x, anchor_y, focus_x, focus_y, &sel, &err) == BM_OK && sel) {
        if (sel->selected_text) out.text = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) out.rects.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    bm_error_free(err);
    return out;
}

HtmlRendererD2D::TextSelection HtmlRendererD2D::SelectWord(float logical_x, float logical_y) {
    TextSelection out;
    if (!doc_) return out;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    if (bm_html_doc_select_word(doc_, logical_x, logical_y, &sel, &err) == BM_OK && sel) {
        if (sel->selected_text) out.text = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) out.rects.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    bm_error_free(err);
    return out;
}

HtmlRendererD2D::TextSelection HtmlRendererD2D::SelectAll() {
    TextSelection out;
    if (!doc_) return out;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    if (bm_html_doc_select_all(doc_, &sel, &err) == BM_OK && sel) {
        if (sel->selected_text) out.text = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) out.rects.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    bm_error_free(err);
    return out;
}

} // namespace BurnMail::Fluent2
