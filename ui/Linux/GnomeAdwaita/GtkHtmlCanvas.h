#pragma once

#include <burnmail/burnmail.h>
#include "../../Common/EmailImageCache.h"
#include <cairo/cairo.h>
#include <gtk/gtk.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::Gnome {

// Native GTK 4 GtkDrawingArea + Cairo + Pango renderer for BurnMail's litehtml draw-list C ABI.
class GtkHtmlCanvas {
public:
    GtkHtmlCanvas();
    ~GtkHtmlCanvas();

    GtkHtmlCanvas(const GtkHtmlCanvas&) = delete;
    GtkHtmlCanvas& operator=(const GtkHtmlCanvas&) = delete;

    GtkWidget* Widget() const { return drawing_area_; }
    void SetLinkCallback(std::function<void(const std::string&)> cb) { on_link_ = std::move(cb); }

    // Provide inline CID assets (e.g. math-1@burnmail -> PNG bytes) before LoadHtml().
    void SetInlineAssets(std::unordered_map<std::string, std::vector<uint8_t>> assets);
    void ClearInlineAssets();

    bool LoadHtml(const std::string& html_utf8, float viewport_width);
    void Relayout(float viewport_width);
    void Clear();
    void SetDarkBackground(bool dark);
    void SetDirectProxy(bool direct) { direct_proxy_ = direct; }
    bool HasDocument() const { return doc_ != nullptr; }

private:
    static void OnDraw(GtkDrawingArea* area, cairo_t* cr, int width, int height, gpointer user_data);
    static void OnClickPressed(GtkGestureClick* gesture, int n_press, double x, double y, gpointer user_data);
    static void OnRightClickPressed(GtkGestureClick* gesture, int n_press, double x, double y, gpointer user_data);
    static void OnDragBegin(GtkGestureDrag* gesture, double start_x, double start_y, gpointer user_data);
    static void OnDragUpdate(GtkGestureDrag* gesture, double offset_x, double offset_y, gpointer user_data);
    static void OnDragEnd(GtkGestureDrag* gesture, double offset_x, double offset_y, gpointer user_data);
    static void OnMotion(GtkEventControllerMotion* ctrl, double x, double y, gpointer user_data);
    static gboolean OnKeyPressed(GtkEventControllerKey* ctrl, guint keyval, guint keycode, GdkModifierType state, gpointer user_data);

    void ApplySelection(bm_text_selection_t* sel);
    void ClearSelection();
    void CopySelection();
    void SelectAll();
    void ShowContextMenu(double x, double y);

    static uintptr_t BURNMAIL_CALL CreateFontCb(const bm_font_desc_t* desc, bm_font_metrics_t* out_metrics, void* user_data);
    static void BURNMAIL_CALL DeleteFontCb(uintptr_t font_handle, void* user_data);
    static float BURNMAIL_CALL MeasureTextCb(const char* text_utf8, uintptr_t font_handle, void* user_data);
    static void BURNMAIL_CALL LoadImageCb(const char* src, const char* baseurl, bool redraw_on_ready, void* user_data);
    static void BURNMAIL_CALL GetImageSizeCb(const char* src, const char* baseurl, float* out_w, float* out_h, void* user_data);

    cairo_surface_t* ResolveImageSurface(const std::string& src, const std::string& baseurl = {});
    void FreeImageCache();

    GtkWidget*      drawing_area_    = nullptr;
    GtkWidget*      context_popover_ = nullptr;
    bm_html_doc_t*  doc_             = nullptr;
    bm_draw_list_t* draw_list_       = nullptr;
    float           last_viewport_w_ = 300.0f;
    float           content_w_       = 300.0f;
    float           content_h_       = 120.0f;
    bool            dark_bg_         = false;
    bool            direct_proxy_    = false;
    bool            dragging_        = false;
    bool            dragged_         = false;
    float           drag_start_x_    = 0.0f;
    float           drag_start_y_    = 0.0f;
    std::string     sel_text_;
    std::vector<bm_rect_t> sel_rects_;
    std::function<void(const std::string&)> on_link_;
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);

    std::unordered_map<std::string, std::vector<uint8_t>> inline_assets_;
    std::unordered_map<std::string, UiCommon::EmailImageCache::BytesPtr> decoded_b64_;
    std::unordered_map<std::string, cairo_surface_t*>     image_cache_;
};

} // namespace BurnMail::Gnome
