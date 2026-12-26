#include "MetroHtmlCanvas.h"
#include "../Common/WinMathPngRenderer.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace BurnMail::Metro {
namespace {

std::wstring Utf8ToW(const char* s) {
    if (!s || s[0] == '\0') return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, -1, out.data(), len);
    return out;
}

D2D1_COLOR_F ToD2DColor(bm_color_t c, float alpha_mul) {
    return D2D1::ColorF(
        static_cast<float>(c.r) / 255.0f,
        static_cast<float>(c.g) / 255.0f,
        static_cast<float>(c.b) / 255.0f,
        (static_cast<float>(c.a) / 255.0f) * alpha_mul
    );
}

std::wstring PickPrimaryFontFamily(const char* family_list) {
    if (!family_list || family_list[0] == '\0') return L"Segoe UI";
    std::string raw(family_list);
    size_t comma = raw.find(',');
    std::string first = (comma == std::string::npos) ? raw : raw.substr(0, comma);
    auto trim = [](std::string& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\'' || s.front() == '"')) s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\'' || s.back() == '"')) s.pop_back();
    };
    trim(first);
    if (first.empty()) return L"Segoe UI";
    std::string low = first;
    for (char& ch : low) {
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    }
    if (low == "sans-serif" || low == "system-ui" || low == "-apple-system" || low == "blinkmacsystemfont") {
        return L"Segoe UI";
    }
    if (low == "serif") return L"Cambria";
    if (low == "monospace") return L"Consolas";
    return Utf8ToW(first.c_str());
}

} // namespace

MetroHtmlCanvas::~MetroHtmlCanvas() {
    Clear();
    ClearBitmapCache();
    if (wic_) { wic_->Release(); wic_ = nullptr; }
}

void MetroHtmlCanvas::ClearBitmapCache() {
    for (auto& kv : bitmap_cache_) if (kv.second) kv.second->Release();
    bitmap_cache_.clear();
    cached_rt_ = nullptr;
}

void MetroHtmlCanvas::SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets) {
    ClearBitmapCache();
    decoded_b64_.clear();
    inline_assets_ = std::move(assets);
}

void MetroHtmlCanvas::ClearInlineAssets() {
    ClearBitmapCache();
    decoded_b64_.clear();
    inline_assets_.clear();
}

UiCommon::EmailImageCache::BytesPtr MetroHtmlCanvas::ResolveImageBytes(const std::string& src, const std::string& baseurl) {
    return UiCommon::EmailImageCache::Instance().Resolve(src, baseurl, inline_assets_, decoded_b64_);
}

ID2D1Bitmap* MetroHtmlCanvas::ResolveBitmap(ID2D1RenderTarget* rt, const std::string& src, const std::string& baseurl) {
    if (!rt || src.empty()) return nullptr;
    if (cached_rt_ != rt) {
        ClearBitmapCache();
        cached_rt_ = rt;
    }
    auto it = bitmap_cache_.find(src);
    if (it != bitmap_cache_.end()) return it->second;

    if (!wic_) {
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic_));
    }
    ID2D1Bitmap* bmp = nullptr;
    if (auto bytes = ResolveImageBytes(src, baseurl)) {
        bmp = WinCommon::detail::DecodeImageBytesToD2DBitmap(wic_, rt, bytes->data(), bytes->size());
        if (bmp) bitmap_cache_[src] = bmp;
    }
    return bmp;
}

void MetroHtmlCanvas::Clear() {
    if (draw_list_) {
        bm_draw_list_free(draw_list_);
        draw_list_ = nullptr;
    }
    if (doc_) {
        bm_html_doc_destroy(doc_);
        doc_ = nullptr;
    }
    for (auto& kv : fonts_) {
        if (kv.second.format) kv.second.format->Release();
    }
    fonts_.clear();
    sel_text_.clear();
    sel_rects_.clear();
    layout_w_ = content_w_ = content_h_ = 0.0f;
}

uintptr_t BURNMAIL_CALL MetroHtmlCanvas::CbCreateFont(
    const bm_font_desc_t* desc,
    bm_font_metrics_t* out_metrics,
    void* ud
) {
    auto* self = static_cast<MetroHtmlCanvas*>(ud);
    if (!self || !self->dwrite_ || !desc) return 0;

    float size = desc->size_px > 1.0f ? desc->size_px : 14.5f;
    std::wstring family = PickPrimaryFontFamily(desc->family);
    DWRITE_FONT_WEIGHT weight = static_cast<DWRITE_FONT_WEIGHT>(
        std::clamp(desc->weight > 0 ? desc->weight : 400, 100, 950));
    DWRITE_FONT_STYLE style = desc->italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;

    IDWriteTextFormat* fmt = nullptr;
    HRESULT hr = self->dwrite_->CreateTextFormat(
        family.c_str(), nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &fmt
    );
    if (FAILED(hr) || !fmt) {
        hr = self->dwrite_->CreateTextFormat(
            L"Segoe UI", nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, size, L"zh-CN", &fmt
        );
    }
    if (FAILED(hr) || !fmt) return 0;
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

    float real_h = size * 1.28f;
    float real_base = size * 0.96f;
    IDWriteTextLayout* layout = nullptr;
    if (SUCCEEDED(self->dwrite_->CreateTextLayout(L"Ag\u4E2D", 3, fmt, 1000.0f, 1000.0f, &layout)) && layout) {
        DWRITE_LINE_METRICS lm{};
        UINT32 count = 0;
        if (SUCCEEDED(layout->GetLineMetrics(&lm, 1, &count)) && count >= 1 && lm.height > 1.0f) {
            real_h = lm.height;
            real_base = lm.baseline;
        }
        layout->Release();
    }

    uintptr_t h = self->next_font_++;
    self->fonts_[h] = { fmt, size, real_base, desc->underline, desc->linethrough };

    if (out_metrics) {
        out_metrics->height = real_h;
        out_metrics->ascent = real_base;
        out_metrics->descent = std::max(1.0f, real_h - real_base);
        out_metrics->x_height = size * 0.52f;
    }
    return h;
}

void BURNMAIL_CALL MetroHtmlCanvas::CbDeleteFont(uintptr_t font, void* ud) {
    auto* self = static_cast<MetroHtmlCanvas*>(ud);
    if (!self) return;
    auto it = self->fonts_.find(font);
    if (it != self->fonts_.end()) {
        if (it->second.format) it->second.format->Release();
        self->fonts_.erase(it);
    }
}

float BURNMAIL_CALL MetroHtmlCanvas::CbMeasureText(const char* text_utf8, uintptr_t font, void* ud) {
    auto* self = static_cast<MetroHtmlCanvas*>(ud);
    if (!self || !self->dwrite_ || !text_utf8 || text_utf8[0] == '\0') return 0.0f;
    auto it = self->fonts_.find(font);
    if (it == self->fonts_.end() || !it->second.format) return 0.0f;

    std::wstring w = Utf8ToW(text_utf8);
    if (w.empty()) return 0.0f;

    IDWriteTextLayout* layout = nullptr;
    if (FAILED(self->dwrite_->CreateTextLayout(w.c_str(), static_cast<UINT32>(w.size()), it->second.format, 100000.0f, 1000.0f, &layout)) || !layout) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS tm{};
    layout->GetMetrics(&tm);
    layout->Release();
    return tm.widthIncludingTrailingWhitespace;
}

void BURNMAIL_CALL MetroHtmlCanvas::CbLoadImage(const char* src, const char* baseurl, bool, void* ud) {
    auto* self = static_cast<MetroHtmlCanvas*>(ud);
    if (!self || !src || !src[0]) return;
    std::string url = UiCommon::ResolveRemoteImageUrl(src, baseurl ? baseurl : "");
    if (!url.empty()) {
        UiCommon::EmailImageCache::Instance().RequestRemote(url, self->direct_proxy_, self->on_image_ready_);
    }
}

void BURNMAIL_CALL MetroHtmlCanvas::CbGetImageSize(const char* src, const char* baseurl, float* out_w, float* out_h, void* ud) {
    auto* self = static_cast<MetroHtmlCanvas*>(ud);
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

bool MetroHtmlCanvas::LoadHtml(const std::string& html, float viewport_width) {
    Clear();
    if (!dwrite_ || html.empty()) return false;

    bm_html_host_t host{};
    host.struct_size = sizeof(host);
    host.user_data = this;
    host.default_font_size_px = 15.0f;
    host.default_font_family = "Segoe UI";
    host.dpi = 96.0f;
    host.create_font = &MetroHtmlCanvas::CbCreateFont;
    host.delete_font = &MetroHtmlCanvas::CbDeleteFont;
    host.measure_text = &MetroHtmlCanvas::CbMeasureText;
    host.load_image = &MetroHtmlCanvas::CbLoadImage;
    host.get_image_size = &MetroHtmlCanvas::CbGetImageSize;

    bm_error_t* err = nullptr;
    if (bm_html_doc_create(html.c_str(), nullptr, &host, &doc_, &err) != BM_OK || !doc_) {
        bm_error_free(err);
        return false;
    }

    Layout(viewport_width, true);
    return true;
}

void MetroHtmlCanvas::Layout(float viewport_width, bool force) {
    if (!doc_) return;
    float w = std::max(260.0f, viewport_width);
    if (!force && std::fabs(w - layout_w_) < 1.0f && draw_list_) return;
    layout_w_ = w;

    float cw = 0.0f, ch = 0.0f;
    bm_html_doc_layout(doc_, w, &cw, &ch);
    content_w_ = std::max(w, cw);
    content_h_ = std::max(40.0f, ch + 24.0f);

    if (draw_list_) {
        bm_draw_list_free(draw_list_);
        draw_list_ = nullptr;
    }
    bm_error_t* err = nullptr;
    bm_html_doc_paint(doc_, 0.0f, 0.0f, nullptr, &draw_list_, &err);
    bm_error_free(err);
    sel_text_.clear();
    sel_rects_.clear();
}

void MetroHtmlCanvas::Draw(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    float origin_x,
    float origin_y,
    float clip_left,
    float clip_top,
    float clip_right,
    float clip_bottom,
    float scroll_y,
    float alpha
) {
    if (!rt || !brush || !draw_list_) return;

    rt->PushAxisAlignedClip(D2D1::RectF(clip_left, clip_top, clip_right, clip_bottom), D2D1_ANTIALIAS_MODE_ALIASED);
    int clip_depth = 0;

    float vis_top = clip_top - (origin_y - scroll_y) - 64.0f;
    float vis_bot = clip_bottom - (origin_y - scroll_y) + 64.0f;

    for (size_t i = 0; i < draw_list_->count; ++i) {
        const auto& cmd = draw_list_->commands[i];

        if (cmd.kind == BM_DRAW_PUSH_CLIP) {
            D2D1_RECT_F cr = D2D1::RectF(
                origin_x + cmd.rect.x,
                origin_y - scroll_y + cmd.rect.y,
                origin_x + cmd.rect.x + cmd.rect.width,
                origin_y - scroll_y + cmd.rect.y + cmd.rect.height
            );
            rt->PushAxisAlignedClip(cr, D2D1_ANTIALIAS_MODE_ALIASED);
            ++clip_depth;
            continue;
        }
        if (cmd.kind == BM_DRAW_POP_CLIP) {
            if (clip_depth > 0) {
                rt->PopAxisAlignedClip();
                --clip_depth;
            }
            continue;
        }

        if (cmd.rect.y + cmd.rect.height < vis_top || cmd.rect.y > vis_bot) {
            continue;
        }

        float x = origin_x + cmd.rect.x;
        float y = origin_y - scroll_y + cmd.rect.y;
        float w = cmd.rect.width;
        float h = cmd.rect.height;

        switch (cmd.kind) {
            case BM_DRAW_FILL_RECT:
            {
                if (cmd.color.a == 0) break;
                brush->SetColor(ToD2DColor(cmd.color, alpha));
                D2D1_RECT_F r = D2D1::RectF(x, y, x + w, y + h);
                if (cmd.radius.top_left_x > 0.5f) {
                    rt->FillRoundedRectangle(D2D1::RoundedRect(r, cmd.radius.top_left_x, cmd.radius.top_left_y), brush);
                } else {
                    rt->FillRectangle(r, brush);
                }
                break;
            }
            case BM_DRAW_BORDER:
            {
                auto draw_edge = [&](const bm_border_side_t& edge, D2D1_RECT_F r) {
                    if (edge.width <= 0.0f || edge.color.a == 0 || edge.style == BM_BORDER_NONE) return;
                    brush->SetColor(ToD2DColor(edge.color, alpha));
                    rt->FillRectangle(r, brush);
                };
                draw_edge(cmd.borders.top,    D2D1::RectF(x, y, x + w, y + cmd.borders.top.width));
                draw_edge(cmd.borders.bottom, D2D1::RectF(x, y + h - cmd.borders.bottom.width, x + w, y + h));
                draw_edge(cmd.borders.left,   D2D1::RectF(x, y, x + cmd.borders.left.width, y + h));
                draw_edge(cmd.borders.right,  D2D1::RectF(x + w - cmd.borders.right.width, y, x + w, y + h));
                break;
            }
            case BM_DRAW_TEXT:
            {
                if (!cmd.text || cmd.text[0] == '\0' || cmd.color.a == 0) break;
                auto it = fonts_.find(cmd.font_handle);
                if (it == fonts_.end() || !it->second.format) break;
                std::wstring wt = Utf8ToW(cmd.text);
                if (wt.empty()) break;

                brush->SetColor(ToD2DColor(cmd.color, alpha));
                IDWriteTextLayout* layout = nullptr;
                if (dwrite_ && SUCCEEDED(dwrite_->CreateTextLayout(wt.c_str(), static_cast<UINT32>(wt.size()),
                        it->second.format, 100000.0f, 1000.0f, &layout)) && layout) {
                    DWRITE_LINE_METRICS lm{};
                    UINT32 cnt = 0;
                    float draw_y = y;
                    if (SUCCEEDED(layout->GetLineMetrics(&lm, 1, &cnt)) && cnt >= 1 && lm.baseline > 0.0f) {
                        draw_y = y + (it->second.ascent - lm.baseline);
                    }
                    DWRITE_TEXT_RANGE range{ 0, static_cast<UINT32>(wt.size()) };
                    if (it->second.underline) layout->SetUnderline(TRUE, range);
                    if (it->second.linethrough) layout->SetStrikethrough(TRUE, range);
                    rt->DrawTextLayout(D2D1::Point2F(x, draw_y), layout, brush, D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
                    layout->Release();
                }
                break;
            }
            case BM_DRAW_LIST_MARKER:
            {
                if (cmd.color.a == 0) break;
                brush->SetColor(ToD2DColor(cmd.color, alpha));
                float r = std::max(2.0f, std::min(w, h) * 0.4f);
                rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(x + w * 0.5f, y + h * 0.5f), r, r), brush);
                break;
            }
            case BM_DRAW_IMAGE:
            {
                if (cmd.src && cmd.src[0] && w > 0.5f && h > 0.5f) {
                    if (ID2D1Bitmap* bmp = ResolveBitmap(rt, cmd.src, cmd.baseurl ? cmd.baseurl : "")) {
                        rt->DrawBitmap(bmp, D2D1::RectF(x, y, x + w, y + h), alpha, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                        break;
                    }
                }
                brush->SetColor(D2D1::ColorF(0.92f, 0.94f, 0.97f, alpha));
                rt->FillRectangle(D2D1::RectF(x, y, x + w, y + h), brush);
                break;
            }
            default:
                break;
        }
    }

    while (clip_depth > 0) {
        rt->PopAxisAlignedClip();
        --clip_depth;
    }

    if (!sel_rects_.empty()) {
        brush->SetColor(D2D1::ColorF(0.0f, 0.47f, 0.84f, 0.30f * alpha));
        for (const auto& sr : sel_rects_) {
            if (sr.y + sr.height < vis_top || sr.y > vis_bot) continue;
            float sx = origin_x + sr.x;
            float sy = origin_y - scroll_y + sr.y;
            rt->FillRectangle(D2D1::RectF(sx, sy, sx + sr.width, sy + sr.height), brush);
        }
    }

    rt->PopAxisAlignedClip();
}

std::string MetroHtmlCanvas::HitTestLink(float local_x, float local_y) const {
    if (!doc_) return {};
    char* url = bm_html_doc_hit_test_link(doc_, local_x, local_y);
    if (!url) return {};
    std::string out(url);
    bm_string_free(url);
    return out;
}

bool MetroHtmlCanvas::SelectRange(float anchor_x, float anchor_y, float focus_x, float focus_y) {
    sel_text_.clear();
    sel_rects_.clear();
    if (!doc_) return false;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    if (bm_html_doc_select_range(doc_, anchor_x, anchor_y, focus_x, focus_y, &sel, &err) == BM_OK && sel) {
        if (sel->selected_text) sel_text_ = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) sel_rects_.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    bm_error_free(err);
    return !sel_text_.empty();
}

bool MetroHtmlCanvas::SelectWord(float x, float y) {
    sel_text_.clear();
    sel_rects_.clear();
    if (!doc_) return false;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    if (bm_html_doc_select_word(doc_, x, y, &sel, &err) == BM_OK && sel) {
        if (sel->selected_text) sel_text_ = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) sel_rects_.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    bm_error_free(err);
    return !sel_text_.empty();
}

bool MetroHtmlCanvas::SelectAll() {
    sel_text_.clear();
    sel_rects_.clear();
    if (!doc_) return false;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    if (bm_html_doc_select_all(doc_, &sel, &err) == BM_OK && sel) {
        if (sel->selected_text) sel_text_ = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) sel_rects_.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    bm_error_free(err);
    return !sel_text_.empty();
}

void MetroHtmlCanvas::ClearSelection() {
    sel_text_.clear();
    sel_rects_.clear();
}

} // namespace BurnMail::Metro
