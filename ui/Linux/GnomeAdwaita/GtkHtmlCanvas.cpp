#include "GtkHtmlCanvas.h"

#include <pango/pangocairo.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace BurnMail::Gnome {
namespace {

struct PangoFontObj {
    PangoFontDescription* desc = nullptr;
    bool  underline   = false;
    bool  linethrough = false;
    float size_px     = 14.0f;
    float ascent      = 12.0f;
    float descent     = 4.0f;
    float height      = 18.0f;

    ~PangoFontObj() {
        if (desc) pango_font_description_free(desc);
    }
};

void CairoRoundedRect(cairo_t* cr, double x, double y, double w, double h, double r) {
    r = std::min(r, std::min(w * 0.5, h * 0.5));
    constexpr double kPi = 3.14159265358979323846;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r,     r, -kPi / 2.0, 0.0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0.0,        kPi / 2.0);
    cairo_arc(cr, x + r,     y + h - r, r, kPi / 2.0,  kPi);
    cairo_arc(cr, x + r,     y + r,     r, kPi,        3.0 * kPi / 2.0);
    cairo_close_path(cr);
}

struct MemPngReader {
    const uint8_t* data = nullptr;
    size_t         size = 0;
    size_t         pos  = 0;
};

cairo_status_t ReadPngFromMem(void* closure, unsigned char* out, unsigned int len) {
    auto* r = static_cast<MemPngReader*>(closure);
    if (!r || r->pos + len > r->size) return CAIRO_STATUS_READ_ERROR;
    std::memcpy(out, r->data + r->pos, len);
    r->pos += len;
    return CAIRO_STATUS_SUCCESS;
}

cairo_surface_t* DecodeImageBytes(const uint8_t* bytes, size_t len) {
    if (!bytes || len < 8) return nullptr;
    // Fast path for PNG directly via Cairo
    static constexpr uint8_t kPngSig[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
    if (std::memcmp(bytes, kPngSig, 8) == 0) {
        MemPngReader reader{ bytes, len, 0 };
        cairo_surface_t* surf = cairo_image_surface_create_from_png_stream(&ReadPngFromMem, &reader);
        if (surf && cairo_surface_status(surf) == CAIRO_STATUS_SUCCESS) return surf;
        if (surf) cairo_surface_destroy(surf);
    }

    // Universal path via GdkPixbufLoader (JPEG, GIF, WebP, BMP, PNG, ICO, etc.)
    GdkPixbufLoader* loader = gdk_pixbuf_loader_new();
    if (!loader) return nullptr;
    GError* gerr = nullptr;
    gboolean ok = gdk_pixbuf_loader_write(loader, bytes, len, &gerr);
    if (gerr) { g_error_free(gerr); gerr = nullptr; }
    if (ok) {
        ok = gdk_pixbuf_loader_close(loader, &gerr);
        if (gerr) { g_error_free(gerr); gerr = nullptr; }
    } else {
        gdk_pixbuf_loader_close(loader, nullptr);
    }
    GdkPixbuf* pb = ok ? gdk_pixbuf_loader_get_pixbuf(loader) : nullptr;
    if (!pb) {
        g_object_unref(loader);
        return nullptr;
    }

    int w = gdk_pixbuf_get_width(pb);
    int h = gdk_pixbuf_get_height(pb);
    int n_ch = gdk_pixbuf_get_n_channels(pb);
    int src_stride = gdk_pixbuf_get_rowstride(pb);
    const guchar* src = gdk_pixbuf_get_pixels(pb);

    cairo_surface_t* surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    if (!surf || cairo_surface_status(surf) != CAIRO_STATUS_SUCCESS) {
        if (surf) cairo_surface_destroy(surf);
        g_object_unref(loader);
        return nullptr;
    }
    cairo_surface_flush(surf);
    unsigned char* dst = cairo_image_surface_get_data(surf);
    int dst_stride = cairo_image_surface_get_stride(surf);

    for (int y = 0; y < h; ++y) {
        const guchar* srow = src + y * src_stride;
        uint32_t* drow = reinterpret_cast<uint32_t*>(dst + y * dst_stride);
        for (int x = 0; x < w; ++x) {
            uint32_t r = srow[x * n_ch + 0];
            uint32_t g = srow[x * n_ch + 1];
            uint32_t b = srow[x * n_ch + 2];
            uint32_t a = (n_ch >= 4) ? srow[x * n_ch + 3] : 255u;
            if (a < 255u) {
                r = (r * a + 127u) / 255u;
                g = (g * a + 127u) / 255u;
                b = (b * a + 127u) / 255u;
            }
            drow[x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    cairo_surface_mark_dirty(surf);
    g_object_unref(loader);
    return surf;
}

} // namespace

GtkHtmlCanvas::GtkHtmlCanvas() {
    drawing_area_ = gtk_drawing_area_new();
    gtk_widget_set_hexpand(drawing_area_, TRUE);
    gtk_widget_set_vexpand(drawing_area_, FALSE);
    gtk_widget_set_focusable(drawing_area_, TRUE);
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(drawing_area_), 320);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(drawing_area_), 120);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(drawing_area_), &GtkHtmlCanvas::OnDraw, this, nullptr);

    GtkGesture* drag = gtk_gesture_drag_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(drag), GDK_BUTTON_PRIMARY);
    g_signal_connect(drag, "drag-begin", G_CALLBACK(&GtkHtmlCanvas::OnDragBegin), this);
    g_signal_connect(drag, "drag-update", G_CALLBACK(&GtkHtmlCanvas::OnDragUpdate), this);
    g_signal_connect(drag, "drag-end", G_CALLBACK(&GtkHtmlCanvas::OnDragEnd), this);
    gtk_widget_add_controller(drawing_area_, GTK_EVENT_CONTROLLER(drag));

    GtkGesture* click = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
    g_signal_connect(click, "pressed", G_CALLBACK(&GtkHtmlCanvas::OnClickPressed), this);
    gtk_widget_add_controller(drawing_area_, GTK_EVENT_CONTROLLER(click));

    GtkGesture* rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rclick, "pressed", G_CALLBACK(&GtkHtmlCanvas::OnRightClickPressed), this);
    gtk_widget_add_controller(drawing_area_, GTK_EVENT_CONTROLLER(rclick));

    GtkEventController* motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(&GtkHtmlCanvas::OnMotion), this);
    gtk_widget_add_controller(drawing_area_, motion);

    GtkEventController* keys = gtk_event_controller_key_new();
    g_signal_connect(keys, "key-pressed", G_CALLBACK(&GtkHtmlCanvas::OnKeyPressed), this);
    gtk_widget_add_controller(drawing_area_, keys);
}

GtkHtmlCanvas::~GtkHtmlCanvas() {
    alive_->store(false, std::memory_order_release);
    if (context_popover_) {
        gtk_widget_unparent(context_popover_);
        context_popover_ = nullptr;
    }
    if (draw_list_) { bm_draw_list_free(draw_list_); draw_list_ = nullptr; }
    if (doc_)       { bm_html_doc_destroy(doc_);     doc_ = nullptr; }
    FreeImageCache();
}

void GtkHtmlCanvas::FreeImageCache() {
    for (auto& kv : image_cache_) {
        if (kv.second) cairo_surface_destroy(kv.second);
    }
    image_cache_.clear();
}

void GtkHtmlCanvas::SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets) {
    FreeImageCache();
    decoded_b64_.clear();
    inline_assets_ = std::move(assets);
}

void GtkHtmlCanvas::ClearInlineAssets() {
    FreeImageCache();
    decoded_b64_.clear();
    inline_assets_.clear();
}

void GtkHtmlCanvas::SetDarkBackground(bool dark) {
    dark_bg_ = dark;
    if (drawing_area_) gtk_widget_queue_draw(drawing_area_);
}

void GtkHtmlCanvas::Clear() {
    if (draw_list_) { bm_draw_list_free(draw_list_); draw_list_ = nullptr; }
    if (doc_)       { bm_html_doc_destroy(doc_);     doc_ = nullptr; }
    sel_text_.clear();
    sel_rects_.clear();
    dragging_ = false;
    dragged_  = false;
    content_w_ = 300.0f;
    content_h_ = 120.0f;
    if (drawing_area_) gtk_widget_queue_draw(drawing_area_);
}

void GtkHtmlCanvas::ApplySelection(bm_text_selection_t* sel) {
    sel_text_.clear();
    sel_rects_.clear();
    if (sel) {
        if (sel->selected_text) sel_text_ = sel->selected_text;
        if (sel->rects && sel->rect_count > 0) sel_rects_.assign(sel->rects, sel->rects + sel->rect_count);
        bm_text_selection_free(sel);
    }
    if (drawing_area_) gtk_widget_queue_draw(drawing_area_);
}

void GtkHtmlCanvas::ClearSelection() {
    if (sel_text_.empty() && sel_rects_.empty()) return;
    sel_text_.clear();
    sel_rects_.clear();
    if (drawing_area_) gtk_widget_queue_draw(drawing_area_);
}

void GtkHtmlCanvas::CopySelection() {
    if (sel_text_.empty() || !drawing_area_) return;
    if (GdkClipboard* cb = gtk_widget_get_clipboard(drawing_area_)) {
        gdk_clipboard_set_text(cb, sel_text_.c_str());
    }
}

void GtkHtmlCanvas::SelectAll() {
    if (!doc_) return;
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    bm_html_doc_select_all(doc_, &sel, &err);
    bm_error_free(err);
    ApplySelection(sel);
}

void GtkHtmlCanvas::ShowContextMenu(double x, double y) {
    if (!drawing_area_ || !doc_) return;
    if (context_popover_) {
        gtk_widget_unparent(context_popover_);
        context_popover_ = nullptr;
    }
    context_popover_ = gtk_popover_new();
    gtk_widget_set_parent(context_popover_, drawing_area_);
    gtk_popover_set_has_arrow(GTK_POPOVER(context_popover_), FALSE);

    GtkWidget* box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_margin_start(box, 4);
    gtk_widget_set_margin_end(box, 4);
    gtk_widget_set_margin_top(box, 4);
    gtk_widget_set_margin_bottom(box, 4);

    GtkWidget* btn_copy = gtk_button_new_with_label("Copy");
    gtk_widget_add_css_class(btn_copy, "flat");
    gtk_widget_set_sensitive(btn_copy, !sel_text_.empty());
    g_signal_connect(btn_copy, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
        auto* self = static_cast<GtkHtmlCanvas*>(ud);
        if (self) {
            self->CopySelection();
            if (self->context_popover_) gtk_popover_popdown(GTK_POPOVER(self->context_popover_));
        }
    }), this);
    gtk_box_append(GTK_BOX(box), btn_copy);

    GtkWidget* btn_all = gtk_button_new_with_label("Select All");
    gtk_widget_add_css_class(btn_all, "flat");
    g_signal_connect(btn_all, "clicked", G_CALLBACK(+[](GtkButton*, gpointer ud) {
        auto* self = static_cast<GtkHtmlCanvas*>(ud);
        if (self) {
            self->SelectAll();
            if (self->context_popover_) gtk_popover_popdown(GTK_POPOVER(self->context_popover_));
        }
    }), this);
    gtk_box_append(GTK_BOX(box), btn_all);

    gtk_popover_set_child(GTK_POPOVER(context_popover_), box);
    GdkRectangle pt{ static_cast<int>(std::round(x)), static_cast<int>(std::round(y)), 1, 1 };
    gtk_popover_set_pointing_to(GTK_POPOVER(context_popover_), &pt);
    gtk_popover_popup(GTK_POPOVER(context_popover_));
}

cairo_surface_t* GtkHtmlCanvas::ResolveImageSurface(const std::string& src, const std::string& baseurl) {
    if (src.empty()) return nullptr;
    auto it = image_cache_.find(src);
    if (it != image_cache_.end() && it->second) return it->second;

    if (auto bytes = UiCommon::EmailImageCache::Instance().Resolve(src, baseurl, inline_assets_, decoded_b64_)) {
        cairo_surface_t* surf = DecodeImageBytes(bytes->data(), bytes->size());
        if (surf) {
            image_cache_[src] = surf;
            return surf;
        }
    }
    return nullptr;
}

void BURNMAIL_CALL GtkHtmlCanvas::LoadImageCb(const char* src, const char* baseurl, bool, void* user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !src || !src[0]) return;
    std::string bu = baseurl ? baseurl : "";
    if (self->ResolveImageSurface(src, bu)) return;

    std::string url = UiCommon::ResolveRemoteImageUrl(src, bu);
    if (!url.empty()) {
        auto alive = self->alive_;
        UiCommon::EmailImageCache::Instance().RequestRemote(url, self->direct_proxy_, [self, alive]() {
            if (!alive->load(std::memory_order_acquire)) return;
            struct IdleCtx { GtkHtmlCanvas* canvas; std::shared_ptr<std::atomic<bool>> alive; };
            auto* ctx = new IdleCtx{ self, alive };
            g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, [](gpointer ud) -> gboolean {
                auto* c = static_cast<IdleCtx*>(ud);
                if (c->alive->load(std::memory_order_acquire) && c->canvas && c->canvas->doc_) {
                    c->canvas->Relayout(c->canvas->last_viewport_w_);
                }
                return G_SOURCE_REMOVE;
            }, ctx, [](gpointer ud) { delete static_cast<IdleCtx*>(ud); });
        });
    }
}

void BURNMAIL_CALL GtkHtmlCanvas::GetImageSizeCb(const char* src, const char* baseurl, float* out_w, float* out_h, void* user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (out_w) *out_w = 0.0f;
    if (out_h) *out_h = 0.0f;
    if (!self || !src || !src[0]) return;
    std::string bu = baseurl ? baseurl : "";
    cairo_surface_t* surf = self->ResolveImageSurface(src, bu);
    if (surf) {
        // Math/Typst CID assets are 2x HiDPI retina PNGs; CSS width/height overrides when explicitly specified.
        float scale = (std::strncmp(src, "cid:math-", 9) == 0 || std::strncmp(src, "cid:typst-", 10) == 0) ? 2.0f : 1.0f;
        if (out_w) *out_w = static_cast<float>(cairo_image_surface_get_width(surf)) / scale;
        if (out_h) *out_h = static_cast<float>(cairo_image_surface_get_height(surf)) / scale;
    }
}

uintptr_t BURNMAIL_CALL GtkHtmlCanvas::CreateFontCb(
    const bm_font_desc_t* desc,
    bm_font_metrics_t* out_metrics,
    void* user_data
) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!desc) return 0;

    std::string family = "Cantarell, Noto Sans, Noto Sans CJK SC";
    if (desc->family && desc->family[0]) {
        std::string raw(desc->family);
        auto comma = raw.find(',');
        if (comma != std::string::npos) raw.resize(comma);
        raw.erase(std::remove(raw.begin(), raw.end(), '"'), raw.end());
        raw.erase(std::remove(raw.begin(), raw.end(), '\''), raw.end());
        if (!raw.empty() && raw != "sans-serif" && raw != "system-ui" && raw != "-apple-system") {
            if (raw == "monospace") family = "Monospace";
            else if (raw == "serif") family = "Noto Serif, Serif";
            else family = raw;
        }
    }

    auto* obj = new PangoFontObj{};
    obj->desc = pango_font_description_new();
    pango_font_description_set_family(obj->desc, family.c_str());
    float px = desc->size_px > 0.0f ? desc->size_px : 14.5f;
    obj->size_px = px;
    pango_font_description_set_absolute_size(obj->desc, static_cast<int>(std::round(px * PANGO_SCALE)));
    pango_font_description_set_weight(obj->desc, static_cast<PangoWeight>(std::clamp(desc->weight > 0 ? desc->weight : 400, 100, 900)));
    pango_font_description_set_style(obj->desc, desc->italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
    obj->underline   = desc->underline;
    obj->linethrough = desc->linethrough;

    float asc = px * 1.05f;
    float dsc = px * 0.32f;
    float hgt = px * 1.42f;
    float xh  = px * 0.52f;

    if (self && self->drawing_area_) {
        PangoContext* ctx = gtk_widget_get_pango_context(self->drawing_area_);
        if (ctx) {
            PangoFontMetrics* fm = pango_context_get_metrics(ctx, obj->desc, pango_language_from_string("en"));
            if (fm) {
                float a = static_cast<float>(pango_font_metrics_get_ascent(fm)) / PANGO_SCALE;
                float d = static_cast<float>(pango_font_metrics_get_descent(fm)) / PANGO_SCALE;
                if (a + d > 1.0f) {
                    asc = a;
                    dsc = d;
                    hgt = std::max(a + d, px * 1.35f);
                }
                pango_font_metrics_unref(fm);
            }
        }
    }

    obj->ascent  = asc;
    obj->descent = dsc;
    obj->height  = hgt;

    if (out_metrics) {
        out_metrics->ascent   = asc;
        out_metrics->descent  = dsc;
        out_metrics->height   = hgt;
        out_metrics->x_height = xh;
    }
    return reinterpret_cast<uintptr_t>(obj);
}

void BURNMAIL_CALL GtkHtmlCanvas::DeleteFontCb(uintptr_t font_handle, void*) {
    delete reinterpret_cast<PangoFontObj*>(font_handle);
}

float BURNMAIL_CALL GtkHtmlCanvas::MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void* user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    auto* obj  = reinterpret_cast<PangoFontObj*>(font_handle);
    if (!self || !self->drawing_area_ || !obj || !obj->desc || !text_utf8 || !text_utf8[0]) return 0.0f;

    PangoLayout* layout = gtk_widget_create_pango_layout(self->drawing_area_, text_utf8);
    pango_layout_set_font_description(layout, obj->desc);
    PangoRectangle logical{};
    pango_layout_get_extents(layout, nullptr, &logical);
    g_object_unref(layout);
    return static_cast<float>(logical.width) / PANGO_SCALE;
}

bool GtkHtmlCanvas::LoadHtml(const std::string& html_utf8, float viewport_width) {
    Clear();
    bm_html_host_t host{};
    host.struct_size          = sizeof(host);
    host.default_font_family  = "Cantarell";
    host.default_font_size_px = 14.5f;
    host.dpi                  = 96.0f;
    host.create_font          = &GtkHtmlCanvas::CreateFontCb;
    host.delete_font          = &GtkHtmlCanvas::DeleteFontCb;
    host.measure_text         = &GtkHtmlCanvas::MeasureTextCb;
    host.load_image           = &GtkHtmlCanvas::LoadImageCb;
    host.get_image_size       = &GtkHtmlCanvas::GetImageSizeCb;
    host.user_data            = this;

    bm_error_t* err = nullptr;
    if (bm_html_doc_create(html_utf8.c_str(), nullptr, &host, &doc_, &err) != BM_OK) {
        bm_error_free(err);
        return false;
    }
    Relayout(viewport_width);
    return true;
}

void GtkHtmlCanvas::Relayout(float viewport_width) {
    if (!doc_) return;
    last_viewport_w_ = viewport_width;
    if (draw_list_) { bm_draw_list_free(draw_list_); draw_list_ = nullptr; }

    float layout_w = std::max(260.0f, viewport_width - 32.0f);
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

    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(drawing_area_), static_cast<int>(std::ceil(content_w_)) + 32);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(drawing_area_), static_cast<int>(std::ceil(content_h_)) + 28);
    gtk_widget_queue_draw(drawing_area_);
}

void GtkHtmlCanvas::OnDraw(GtkDrawingArea*, cairo_t* cr, int width, int height, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (self && self->dark_bg_) {
        cairo_set_source_rgb(cr, 0.118, 0.118, 0.118); // Matches BurnMail dark document #1E1E1E
    } else {
        cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    }
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
    if (!self || !self->draw_list_) return;

    cairo_save(cr);
    cairo_translate(cr, 16.0, 14.0);
    int clip_depth = 0;

    for (size_t i = 0; i < self->draw_list_->count; ++i) {
        const auto& cmd = self->draw_list_->commands[i];
        double x = cmd.rect.x, y = cmd.rect.y, w = cmd.rect.width, h = cmd.rect.height;

        switch (cmd.kind) {
            case BM_DRAW_FILL_RECT:
                cairo_set_source_rgba(cr, cmd.color.r / 255.0, cmd.color.g / 255.0, cmd.color.b / 255.0, cmd.color.a / 255.0);
                if (cmd.radius.top_left_x > 0.2f) CairoRoundedRect(cr, x, y, w, h, cmd.radius.top_left_x);
                else cairo_rectangle(cr, x, y, w, h);
                cairo_fill(cr);
                break;

            case BM_DRAW_TEXT: {
                auto* obj = reinterpret_cast<PangoFontObj*>(cmd.font_handle);
                if (obj && obj->desc && cmd.text && cmd.text[0]) {
                    cairo_set_source_rgba(cr, cmd.color.r / 255.0, cmd.color.g / 255.0, cmd.color.b / 255.0, cmd.color.a / 255.0);
                    PangoLayout* layout = pango_cairo_create_layout(cr);
                    pango_layout_set_font_description(layout, obj->desc);
                    pango_layout_set_text(layout, cmd.text, -1);
                    if (obj->underline || obj->linethrough) {
                        PangoAttrList* attrs = pango_attr_list_new();
                        if (obj->underline) pango_attr_list_insert(attrs, pango_attr_underline_new(PANGO_UNDERLINE_SINGLE));
                        if (obj->linethrough) pango_attr_list_insert(attrs, pango_attr_strikethrough_new(TRUE));
                        pango_layout_set_attributes(layout, attrs);
                        pango_attr_list_unref(attrs);
                    }
                    // Align EVERY run (Latin, CJK, full-width symbols) onto the exact shared baseline!
                    double layout_baseline = static_cast<double>(pango_layout_get_baseline(layout)) / PANGO_SCALE;
                    double target_baseline = y + static_cast<double>(obj->ascent);
                    cairo_move_to(cr, x, target_baseline - layout_baseline);
                    pango_cairo_show_layout(cr, layout);
                    g_object_unref(layout);
                }
                break;
            }

            case BM_DRAW_BORDER: {
                auto side = [&](const bm_border_side_t& s, double x0, double y0, double x1, double y1) {
                    if (s.style == BM_BORDER_NONE || s.width <= 0.0f || s.color.a == 0) return;
                    cairo_set_source_rgba(cr, s.color.r / 255.0, s.color.g / 255.0, s.color.b / 255.0, s.color.a / 255.0);
                    cairo_set_line_width(cr, s.width);
                    cairo_move_to(cr, x0, y0);
                    cairo_line_to(cr, x1, y1);
                    cairo_stroke(cr);
                };
                side(cmd.borders.top,    x,     y,     x + w, y);
                side(cmd.borders.bottom, x,     y + h, x + w, y + h);
                side(cmd.borders.left,   x,     y,     x,     y + h);
                side(cmd.borders.right,  x + w, y,     x + w, y + h);
                break;
            }

            case BM_DRAW_LIST_MARKER: {
                cairo_set_source_rgba(cr, cmd.color.r / 255.0, cmd.color.g / 255.0, cmd.color.b / 255.0, cmd.color.a / 255.0);
                double rad = std::max(2.5, std::min(w, h) * 0.4);
                if (cmd.marker == BM_MARKER_SQUARE) {
                    cairo_rectangle(cr, x, y, w, h);
                    cairo_fill(cr);
                } else {
                    cairo_arc(cr, x + w * 0.5, y + h * 0.5, rad, 0.0, 2.0 * 3.14159265358979323846);
                    if (cmd.marker == BM_MARKER_CIRCLE) { cairo_set_line_width(cr, 1.0); cairo_stroke(cr); }
                    else cairo_fill(cr);
                }
                break;
            }

            case BM_DRAW_PUSH_CLIP:
                cairo_save(cr);
                cairo_rectangle(cr, x, y, w, h);
                cairo_clip(cr);
                ++clip_depth;
                break;

            case BM_DRAW_POP_CLIP:
                if (clip_depth > 0) { cairo_restore(cr); --clip_depth; }
                break;

            case BM_DRAW_IMAGE: {
                cairo_surface_t* surf = (cmd.src && cmd.src[0]) ? self->ResolveImageSurface(cmd.src, cmd.baseurl ? cmd.baseurl : "") : nullptr;
                if (surf && w > 0.5 && h > 0.5) {
                    int sw = cairo_image_surface_get_width(surf);
                    int sh = cairo_image_surface_get_height(surf);
                    if (sw > 0 && sh > 0) {
                        cairo_save(cr);
                        if (cmd.radius.top_left_x > 0.2f) {
                            CairoRoundedRect(cr, x, y, w, h, cmd.radius.top_left_x);
                            cairo_clip(cr);
                        }
                        cairo_translate(cr, x, y);
                        cairo_scale(cr, w / static_cast<double>(sw), h / static_cast<double>(sh));
                        cairo_set_source_surface(cr, surf, 0.0, 0.0);
                        cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BEST);
                        cairo_paint(cr);
                        cairo_restore(cr);
                        break;
                    }
                }
                cairo_set_source_rgba(cr, 0.5, 0.5, 0.5, 0.14);
                CairoRoundedRect(cr, x, y, w, h, 6.0);
                cairo_fill(cr);
                break;
            }
        }
    }
    while (clip_depth-- > 0) cairo_restore(cr);

    if (!self->sel_rects_.empty()) {
        cairo_set_source_rgba(cr, 0.208, 0.518, 0.894, 0.30);
        for (const auto& sr : self->sel_rects_) {
            CairoRoundedRect(cr, sr.x, sr.y, sr.width, sr.height, 2.0);
            cairo_fill(cr);
        }
    }

    cairo_restore(cr);
}

void GtkHtmlCanvas::OnMotion(GtkEventControllerMotion*, double x, double y, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_) return;
    if (self->dragging_) {
        gtk_widget_set_cursor_from_name(self->drawing_area_, "text");
        return;
    }
    char* url = bm_html_doc_hit_test_link(self->doc_, static_cast<float>(x - 16.0), static_cast<float>(y - 14.0));
    gtk_widget_set_cursor_from_name(self->drawing_area_, url ? "pointer" : "text");
    bm_string_free(url);
}

void GtkHtmlCanvas::OnDragBegin(GtkGestureDrag*, double start_x, double start_y, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_) return;
    gtk_widget_grab_focus(self->drawing_area_);
    self->dragging_     = true;
    self->dragged_      = false;
    self->drag_start_x_ = static_cast<float>(start_x - 16.0);
    self->drag_start_y_ = static_cast<float>(start_y - 14.0);
    self->ClearSelection();
}

void GtkHtmlCanvas::OnDragUpdate(GtkGestureDrag*, double offset_x, double offset_y, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_ || !self->dragging_) return;
    if (!self->dragged_ && (std::fabs(offset_x) > 3.0 || std::fabs(offset_y) > 3.0)) {
        self->dragged_ = true;
    }
    if (self->dragged_) {
        bm_text_selection_t* sel = nullptr;
        bm_error_t* err = nullptr;
        bm_html_doc_select_range(
            self->doc_,
            self->drag_start_x_, self->drag_start_y_,
            self->drag_start_x_ + static_cast<float>(offset_x),
            self->drag_start_y_ + static_cast<float>(offset_y),
            &sel, &err
        );
        bm_error_free(err);
        self->ApplySelection(sel);
    }
}

void GtkHtmlCanvas::OnDragEnd(GtkGestureDrag*, double offset_x, double offset_y, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_) return;
    bool was_dragged = self->dragged_;
    self->dragging_ = false;
    self->dragged_  = false;
    if (!was_dragged) {
        float lx = self->drag_start_x_ + static_cast<float>(offset_x);
        float ly = self->drag_start_y_ + static_cast<float>(offset_y);
        char* url = bm_html_doc_hit_test_link(self->doc_, lx, ly);
        if (url) {
            std::string s(url);
            bm_string_free(url);
            if (self->on_link_) self->on_link_(s);
        }
    }
}

void GtkHtmlCanvas::OnClickPressed(GtkGestureClick*, int n_press, double x, double y, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_ || n_press < 2) return;
    gtk_widget_grab_focus(self->drawing_area_);
    bm_text_selection_t* sel = nullptr;
    bm_error_t* err = nullptr;
    bm_html_doc_select_word(self->doc_, static_cast<float>(x - 16.0), static_cast<float>(y - 14.0), &sel, &err);
    bm_error_free(err);
    self->ApplySelection(sel);
}

void GtkHtmlCanvas::OnRightClickPressed(GtkGestureClick*, int, double x, double y, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_) return;
    gtk_widget_grab_focus(self->drawing_area_);
    self->ShowContextMenu(x, y);
}

gboolean GtkHtmlCanvas::OnKeyPressed(GtkEventControllerKey*, guint keyval, guint, GdkModifierType state, gpointer user_data) {
    auto* self = static_cast<GtkHtmlCanvas*>(user_data);
    if (!self || !self->doc_) return FALSE;
    bool ctrl = (state & GDK_CONTROL_MASK) != 0;
    if (ctrl && (keyval == GDK_KEY_c || keyval == GDK_KEY_C)) {
        self->CopySelection();
        return TRUE;
    }
    if (ctrl && (keyval == GDK_KEY_a || keyval == GDK_KEY_A)) {
        self->SelectAll();
        return TRUE;
    }
    return FALSE;
}

} // namespace BurnMail::Gnome
