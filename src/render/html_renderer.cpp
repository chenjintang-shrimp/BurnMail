#include "burnmail/html_render.h"

#include "core/error_util.hpp"

#include <litehtml.h>

#if defined(__has_include)
#  if __has_include(<litehtml/clipping.h>) || __has_include("litehtml/clipping.h") || __has_include("clipping.h")
#    define BM_LITEHTML_V2 1
#  endif
#endif
#ifndef BM_LITEHTML_V2
#  define BM_LITEHTML_V2 0
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace bm {
namespace {

template <typename T>
constexpr float to_px(const T& v) {
    if constexpr (std::is_arithmetic_v<T>) {
        return static_cast<float>(v);
    } else {
        return static_cast<float>(v.value());
    }
}

bm_rect_t to_bm_rect(const litehtml::position& p) {
    return bm_rect_t{to_px(p.x), to_px(p.y), to_px(p.width), to_px(p.height)};
}

bm_color_t to_bm_color(const litehtml::web_color& c) {
    return bm_color_t{c.red, c.green, c.blue, c.alpha};
}

bm_border_radius_t to_bm_radius(const litehtml::border_radiuses& r) {
    bm_border_radius_t out{};
    out.top_left_x = to_px(r.top_left_x);
    out.top_left_y = to_px(r.top_left_y);
    out.top_right_x = to_px(r.top_right_x);
    out.top_right_y = to_px(r.top_right_y);
    out.bottom_right_x = to_px(r.bottom_right_x);
    out.bottom_right_y = to_px(r.bottom_right_y);
    out.bottom_left_x = to_px(r.bottom_left_x);
    out.bottom_left_y = to_px(r.bottom_left_y);
    return out;
}

bm_border_style_t to_bm_border_style(litehtml::border_style st) {
    switch (st) {
        case litehtml::border_style_solid: return BM_BORDER_SOLID;
        case litehtml::border_style_dotted: return BM_BORDER_DOTTED;
        case litehtml::border_style_dashed: return BM_BORDER_DASHED;
        case litehtml::border_style_double: return BM_BORDER_DOUBLE;
        case litehtml::border_style_none:
        case litehtml::border_style_hidden:
        default:
            return BM_BORDER_NONE;
    }
}

bm_border_side_t to_bm_border_side(const litehtml::border& b) {
    bm_border_side_t out{};
    out.width = to_px(b.width);
    out.style = to_bm_border_style(b.style);
    out.color = to_bm_color(b.color);
    return out;
}

bm_borders_t to_bm_borders(const litehtml::borders& b) {
    bm_borders_t out{};
    out.left = to_bm_border_side(b.left);
    out.top = to_bm_border_side(b.top);
    out.right = to_bm_border_side(b.right);
    out.bottom = to_bm_border_side(b.bottom);
    out.radius = to_bm_radius(b.radius);
    return out;
}

size_t count_utf8_codepoints(const char* s) {
    if (!s) return 0;
    size_t count = 0;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(s); *p != 0; ++p) {
        if ((*p & 0xC0u) != 0x80u) {
            ++count;
        }
    }
    return count;
}

struct ImageEntry {
    std::string src;
    std::string baseurl;
};

class DrawListContainer final : public litehtml::document_container {
public:
    DrawListContainer(const bm_html_host_t* host_cfg, std::string base_url)
        : base_url_(std::move(base_url)) {
        if (host_cfg) {
            host_ = *host_cfg;
            if (host_cfg->default_font_family && host_cfg->default_font_family[0] != '\0') {
                default_font_family_ = host_cfg->default_font_family;
            }
            if (host_cfg->default_font_size_px > 0.0f) {
                default_font_size_ = host_cfg->default_font_size_px;
            }
            if (host_cfg->dpi > 0.0f) {
                dpi_ = host_cfg->dpi;
            }
        }
    }

    void set_viewport_width(float w) { viewport_width_ = w > 0.0f ? w : 800.0f; }

    void begin_paint(std::vector<bm_draw_cmd_t>* target) {
        active_list_ = target;
    }

    void end_paint() {
        active_list_ = nullptr;
    }

    void clear_clicked_url() { clicked_url_.clear(); }
    [[nodiscard]] const std::string& clicked_url() const noexcept { return clicked_url_; }

    litehtml::uint_ptr create_font(
        const litehtml::font_description& descr,
        const litehtml::document*,
        litehtml::font_metrics* fm
    ) override {
        float size_px = to_px(descr.size) > 0.0f ? to_px(descr.size) : default_font_size_;
        if (host_.create_font) {
            bm_font_desc_t c_desc{};
            c_desc.family = descr.family.empty() ? default_font_family_.c_str() : descr.family.c_str();
            c_desc.size_px = size_px;
            c_desc.weight = descr.weight;
            c_desc.italic = (descr.style == litehtml::font_style_italic);
            c_desc.underline = (descr.decoration_line & litehtml::text_decoration_line_underline) != 0;
            c_desc.linethrough = (descr.decoration_line & litehtml::text_decoration_line_line_through) != 0;
            c_desc.overline = (descr.decoration_line & litehtml::text_decoration_line_overline) != 0;

            bm_font_metrics_t c_fm{};
            uintptr_t handle = host_.create_font(&c_desc, &c_fm, host_.user_data);
            if (fm) {
                fm->font_size = size_px;
                fm->height = c_fm.height > 0.0f ? c_fm.height : size_px * 1.2f;
                fm->ascent = c_fm.ascent > 0.0f ? c_fm.ascent : size_px * 0.9f;
                fm->descent = c_fm.descent > 0.0f ? c_fm.descent : size_px * 0.3f;
                fm->x_height = c_fm.x_height > 0.0f ? c_fm.x_height : size_px * 0.5f;
                fm->draw_spaces = (descr.decoration_line != litehtml::text_decoration_line_none);
            }
            return static_cast<litehtml::uint_ptr>(handle);
        }

        if (fm) {
            fm->font_size = size_px;
            fm->height = size_px * 1.25f;
            fm->ascent = size_px * 0.95f;
            fm->descent = size_px * 0.30f;
            fm->x_height = size_px * 0.50f;
            fm->draw_spaces = false;
        }
        return static_cast<litehtml::uint_ptr>(std::max(1, static_cast<int>(std::lround(size_px))));
    }

    void delete_font(litehtml::uint_ptr hFont) override {
        if (host_.delete_font) {
            host_.delete_font(static_cast<uintptr_t>(hFont), host_.user_data);
        }
    }

    litehtml::pixel_t text_width(const char* text, litehtml::uint_ptr hFont) override {
        if (!text || text[0] == '\0') return 0.0f;
        if (host_.measure_text) {
            return host_.measure_text(text, static_cast<uintptr_t>(hFont), host_.user_data);
        }
        float size_px = hFont > 0 ? static_cast<float>(hFont) : default_font_size_;
        return static_cast<float>(count_utf8_codepoints(text)) * (size_px * 0.55f);
    }

#if BM_LITEHTML_V2
    void draw_text(
        litehtml::uint_ptr,
        const char* text,
        const litehtml::draw_text_opt& opt
    ) override {
        if (!active_list_ || !text || text[0] == '\0') return;
        push_clip_if_needed(opt.clip);
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_TEXT;
        cmd.rect = to_bm_rect(opt.pos);
        cmd.color = to_bm_color(opt.color);
        cmd.font_handle = static_cast<uintptr_t>(opt.font);
        cmd.text = dup_cstr(text);
        active_list_->push_back(cmd);
        pop_clip_if_needed(opt.clip);
    }

    litehtml::pixel_t pt_to_px(float pt) const override {
        return pt * dpi_ / 72.0f;
    }

    litehtml::pixel_t get_default_font_size() const override {
        return default_font_size_;
    }

    const char* get_default_font_name() const override {
        return default_font_family_.c_str();
    }

    void draw_list_marker(
        litehtml::uint_ptr,
        const litehtml::list_marker& marker,
        const litehtml::clipping* clip
    ) override {
        if (!active_list_) return;
        push_clip_if_needed(clip);
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_LIST_MARKER;
        cmd.rect = to_bm_rect(marker.pos);
        cmd.color = to_bm_color(marker.color);
        if (marker.image_id.has_value()) {
            auto it = images_.find(*marker.image_id);
            if (it != images_.end()) {
                cmd.marker = BM_MARKER_IMAGE;
                cmd.src = dup_cstr(it->second.src);
                cmd.baseurl = dup_cstr_optional(it->second.baseurl);
            }
        } else {
            switch (marker.marker_type) {
                case litehtml::list_style_type_circle: cmd.marker = BM_MARKER_CIRCLE; break;
                case litehtml::list_style_type_square: cmd.marker = BM_MARKER_SQUARE; break;
                default: cmd.marker = BM_MARKER_DISC; break;
            }
        }
        active_list_->push_back(cmd);
        pop_clip_if_needed(clip);
    }

    litehtml::uint_ptr load_image(
        const std::string& src,
        const std::string& baseurl,
        bool redraw_on_ready
    ) override {
        if (src.empty()) return 0;
        std::string resolved_base = baseurl.empty() ? base_url_ : baseurl;
        if (host_.load_image) {
            host_.load_image(src.c_str(), resolved_base.c_str(), redraw_on_ready, host_.user_data);
        }
        litehtml::uint_ptr id = next_image_id_++;
        images_.emplace(id, ImageEntry{src, std::move(resolved_base)});
        return id;
    }

    void get_image_size(litehtml::uint_ptr image_id, litehtml::size& sz) override {
        sz.width = 0.0f;
        sz.height = 0.0f;
        if (!host_.get_image_size) return;
        auto it = images_.find(image_id);
        if (it == images_.end()) return;
        float w = 0.0f, h = 0.0f;
        host_.get_image_size(it->second.src.c_str(), it->second.baseurl.c_str(), &w, &h, host_.user_data);
        sz.width = w;
        sz.height = h;
    }

    void draw_image(
        litehtml::uint_ptr,
        const litehtml::background_layer& layer,
        litehtml::uint_ptr image_id,
        const litehtml::clipping* clip
    ) override {
        if (!active_list_) return;
        auto it = images_.find(image_id);
        if (it == images_.end()) return;
        push_clip_if_needed(clip);
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_IMAGE;
        cmd.rect = to_bm_rect(layer.origin_box);
        cmd.radius = to_bm_radius(layer.border_radius);
        cmd.src = dup_cstr(it->second.src);
        cmd.baseurl = dup_cstr_optional(it->second.baseurl);
        active_list_->push_back(cmd);
        pop_clip_if_needed(clip);
    }

    void draw_solid_fill(
        litehtml::uint_ptr,
        const litehtml::background_layer& layer,
        const litehtml::web_color& color,
        const litehtml::clipping* clip
    ) override {
        if (!active_list_ || color.alpha == 0) return;
        push_clip_if_needed(clip);
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_FILL_RECT;
        cmd.rect = to_bm_rect(layer.border_box);
        cmd.color = to_bm_color(color);
        cmd.radius = to_bm_radius(layer.border_radius);
        active_list_->push_back(cmd);
        pop_clip_if_needed(clip);
    }

    void draw_linear_gradient(
        litehtml::uint_ptr hdc,
        const litehtml::background_layer& layer,
        const litehtml::background_layer::linear_gradient& gradient,
        const litehtml::clipping* clip
    ) override {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(hdc, layer, gradient.color_points.front().color, clip);
        }
    }

    void draw_radial_gradient(
        litehtml::uint_ptr hdc,
        const litehtml::background_layer& layer,
        const litehtml::background_layer::radial_gradient& gradient,
        const litehtml::clipping* clip
    ) override {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(hdc, layer, gradient.color_points.front().color, clip);
        }
    }

    void draw_conic_gradient(
        litehtml::uint_ptr hdc,
        const litehtml::background_layer& layer,
        const litehtml::background_layer::conic_gradient& gradient,
        const litehtml::clipping* clip
    ) override {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(hdc, layer, gradient.color_points.front().color, clip);
        }
    }

    void draw_borders(
        litehtml::uint_ptr,
        const litehtml::borders& borders,
        const litehtml::position& draw_pos,
        bool,
        const litehtml::clipping* clip
    ) override {
        if (!active_list_) return;
        push_clip_if_needed(clip);
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_BORDER;
        cmd.rect = to_bm_rect(draw_pos);
        cmd.borders = to_bm_borders(borders);
        active_list_->push_back(cmd);
        pop_clip_if_needed(clip);
    }

    void draw_combobox_marker(
        litehtml::uint_ptr,
        const litehtml::position&,
        const litehtml::web_color&,
        const litehtml::clipping*
    ) override {}

    void draw_checkbox(
        litehtml::uint_ptr,
        const litehtml::position&,
        bool,
        bool,
        const litehtml::clipping*
    ) override {}

    void draw_radio(
        litehtml::uint_ptr,
        const litehtml::position&,
        bool,
        bool,
        const litehtml::clipping*
    ) override {}
#else
    void draw_text(
        litehtml::uint_ptr,
        const char* text,
        litehtml::uint_ptr hFont,
        litehtml::web_color color,
        const litehtml::position& pos
    ) override {
        if (!active_list_ || !text || text[0] == '\0') return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_TEXT;
        cmd.rect = to_bm_rect(pos);
        cmd.color = to_bm_color(color);
        cmd.font_handle = static_cast<uintptr_t>(hFont);
        cmd.text = dup_cstr(text);
        active_list_->push_back(cmd);
    }

    litehtml::pixel_t pt_to_px(float pt) const override {
        return pt * dpi_ / 72.0f;
    }

    litehtml::pixel_t get_default_font_size() const override {
        return default_font_size_;
    }

    const char* get_default_font_name() const override {
        return default_font_family_.c_str();
    }

    void draw_list_marker(
        litehtml::uint_ptr,
        const litehtml::list_marker& marker
    ) override {
        if (!active_list_) return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_LIST_MARKER;
        cmd.rect = to_bm_rect(marker.pos);
        cmd.color = to_bm_color(marker.color);
        if (!marker.image.empty()) {
            cmd.marker = BM_MARKER_IMAGE;
            cmd.src = dup_cstr(marker.image);
            cmd.baseurl = dup_cstr_optional(marker.baseurl ? marker.baseurl : base_url_);
        } else {
            switch (marker.marker_type) {
                case litehtml::list_style_type_circle: cmd.marker = BM_MARKER_CIRCLE; break;
                case litehtml::list_style_type_square: cmd.marker = BM_MARKER_SQUARE; break;
                default: cmd.marker = BM_MARKER_DISC; break;
            }
        }
        active_list_->push_back(cmd);
    }

    void load_image(
        const char* src,
        const char* baseurl,
        bool redraw_on_ready
    ) override {
        if (!src || src[0] == '\0') return;
        std::string resolved_base = (baseurl && baseurl[0]) ? baseurl : base_url_;
        if (host_.load_image) {
            host_.load_image(src, resolved_base.c_str(), redraw_on_ready, host_.user_data);
        }
    }

    void get_image_size(const char* src, const char* baseurl, litehtml::size& sz) override {
        sz.width = 0.0f;
        sz.height = 0.0f;
        if (!host_.get_image_size || !src || src[0] == '\0') return;
        std::string resolved_base = (baseurl && baseurl[0]) ? baseurl : base_url_;
        float w = 0.0f, h = 0.0f;
        host_.get_image_size(src, resolved_base.c_str(), &w, &h, host_.user_data);
        sz.width = w;
        sz.height = h;
    }

    void draw_image(
        litehtml::uint_ptr,
        const litehtml::background_layer& layer,
        const std::string& url,
        const std::string& base_url
    ) override {
        if (!active_list_ || url.empty()) return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_IMAGE;
        cmd.rect = to_bm_rect(layer.origin_box);
        cmd.radius = to_bm_radius(layer.border_radius);
        cmd.src = dup_cstr(url);
        cmd.baseurl = dup_cstr_optional(base_url.empty() ? base_url_ : base_url);
        active_list_->push_back(cmd);
    }

    void draw_solid_fill(
        litehtml::uint_ptr,
        const litehtml::background_layer& layer,
        const litehtml::web_color& color
    ) override {
        if (!active_list_ || color.alpha == 0) return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_FILL_RECT;
        cmd.rect = to_bm_rect(layer.border_box);
        cmd.color = to_bm_color(color);
        cmd.radius = to_bm_radius(layer.border_radius);
        active_list_->push_back(cmd);
    }

    void draw_linear_gradient(
        litehtml::uint_ptr hdc,
        const litehtml::background_layer& layer,
        const litehtml::background_layer::linear_gradient& gradient
    ) override {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(hdc, layer, gradient.color_points.front().color);
        }
    }

    void draw_radial_gradient(
        litehtml::uint_ptr hdc,
        const litehtml::background_layer& layer,
        const litehtml::background_layer::radial_gradient& gradient
    ) override {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(hdc, layer, gradient.color_points.front().color);
        }
    }

    void draw_conic_gradient(
        litehtml::uint_ptr hdc,
        const litehtml::background_layer& layer,
        const litehtml::background_layer::conic_gradient& gradient
    ) override {
        if (!gradient.color_points.empty()) {
            draw_solid_fill(hdc, layer, gradient.color_points.front().color);
        }
    }

    void draw_borders(
        litehtml::uint_ptr,
        const litehtml::borders& borders,
        const litehtml::position& draw_pos,
        bool
    ) override {
        if (!active_list_) return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_BORDER;
        cmd.rect = to_bm_rect(draw_pos);
        cmd.borders = to_bm_borders(borders);
        active_list_->push_back(cmd);
    }

    void set_clip(const litehtml::position& pos, const litehtml::border_radiuses& bdr_radius) override {
        if (!active_list_) return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_PUSH_CLIP;
        cmd.rect = to_bm_rect(pos);
        cmd.radius = to_bm_radius(bdr_radius);
        active_list_->push_back(cmd);
    }

    void del_clip() override {
        if (!active_list_) return;
        bm_draw_cmd_t cmd{};
        cmd.kind = BM_DRAW_POP_CLIP;
        active_list_->push_back(cmd);
    }
#endif

    void set_caption(const char*) override {}

    void set_base_url(const char* base_url) override {
        if (base_url) base_url_ = base_url;
    }

    void link(const std::shared_ptr<litehtml::document>&, const litehtml::element::ptr&) override {}

    void on_anchor_click(const char* url, const litehtml::element::ptr&) override {
        if (url && url[0] != '\0') {
            clicked_url_ = url;
        }
    }

    void on_mouse_event(const litehtml::element::ptr&, litehtml::mouse_event) override {}
    void set_cursor(const char*) override {}

    void transform_text(std::string& text, litehtml::text_transform tt) override {
        if (tt == litehtml::text_transform_uppercase) {
            for (char& c : text) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        } else if (tt == litehtml::text_transform_lowercase) {
            for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        } else if (tt == litehtml::text_transform_capitalize) {
            bool new_word = true;
            for (char& c : text) {
                unsigned char uc = static_cast<unsigned char>(c);
                if (std::isspace(uc)) {
                    new_word = true;
                } else if (new_word) {
                    c = static_cast<char>(std::toupper(uc));
                    new_word = false;
                }
            }
        }
    }

    void import_css(std::string&, const std::string&, std::string&) override {
        // Remote external CSS imports are intentionally blocked for email privacy/security.
    }

    void get_viewport(litehtml::position& viewport) const override {
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = viewport_width_;
        viewport.height = viewport_height_;
    }

    litehtml::element::ptr create_element(
        const char*,
        const litehtml::string_map&,
        const std::shared_ptr<litehtml::document>&
    ) override {
        return nullptr;
    }

    void get_media_features(litehtml::media_features& media) const override {
        media.type = litehtml::media_type_screen;
        media.width = viewport_width_;
        media.height = viewport_height_;
        media.device_width = viewport_width_;
        media.device_height = viewport_height_;
        media.color = 8;
        media.color_index = 0;
        media.monochrome = 0;
        media.resolution = dpi_;
    }

    void get_language(std::string& language, std::string& culture) const override {
        language = "zh";
        culture = "CN";
    }

    void split_text(
        const char* text,
        const std::function<void(const char*)>& on_word,
        const std::function<void(const char*)>& on_space
    ) override {
        if (!text || text[0] == '\0') return;
        const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
        std::string buf;

        auto flush_word = [&]() {
            if (!buf.empty()) {
                on_word(buf.c_str());
                buf.clear();
            }
        };

        auto is_cjk = [](uint32_t cp) -> bool {
            return (cp >= 0x2E80u && cp <= 0x9FFFu)
                || (cp >= 0xF900u && cp <= 0xFAFFu)
                || (cp >= 0xFE30u && cp <= 0xFE4Fu)
                || (cp >= 0xFF00u && cp <= 0xFFEFu)
                || (cp >= 0x20000u && cp <= 0x2FA1Fu);
        };

        while (*p) {
            if (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') {
                flush_word();
                char sp[2] = {static_cast<char>(*p), '\0'};
                on_space(sp);
                ++p;
                continue;
            }

            uint32_t cp = 0;
            size_t len = 1;
            if ((*p & 0x80u) == 0) {
                cp = *p;
                len = 1;
            } else if ((*p & 0xE0u) == 0xC0u && p[1]) {
                cp = ((*p & 0x1Fu) << 6) | (p[1] & 0x3Fu);
                len = 2;
            } else if ((*p & 0xF0u) == 0xE0u && p[1] && p[2]) {
                cp = ((*p & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu);
                len = 3;
            } else if ((*p & 0xF8u) == 0xF0u && p[1] && p[2] && p[3]) {
                cp = ((*p & 0x07u) << 18) | ((p[1] & 0x3Fu) << 12) | ((p[2] & 0x3Fu) << 6) | (p[3] & 0x3Fu);
                len = 4;
            } else {
                cp = *p;
                len = 1;
            }

            if (is_cjk(cp)) {
                flush_word();
                std::string ch(reinterpret_cast<const char*>(p), len);
                on_word(ch.c_str());
            } else {
                buf.append(reinterpret_cast<const char*>(p), len);
            }
            p += len;
        }
        flush_word();
    }

private:
#if BM_LITEHTML_V2
    size_t push_clip_if_needed(const litehtml::clipping* clip) {
        if (!active_list_ || !clip) return 0;
        size_t count = 0;
        clip->apply([&](const litehtml::clipping& c) {
            bm_draw_cmd_t cmd{};
            cmd.kind = BM_DRAW_PUSH_CLIP;
            cmd.rect = to_bm_rect(c.pos());
            cmd.radius = to_bm_radius(c.radius());
            active_list_->push_back(cmd);
            ++count;
        });
        return count;
    }

    void pop_clip_if_needed(const litehtml::clipping* clip) {
        if (!active_list_ || !clip) return;
        clip->apply([&](const litehtml::clipping&) {
            bm_draw_cmd_t cmd{};
            cmd.kind = BM_DRAW_POP_CLIP;
            active_list_->push_back(cmd);
        });
    }
#endif

    bm_html_host_t host_{};
    std::string base_url_;
    std::string default_font_family_ = "sans-serif";
    float default_font_size_ = 16.0f;
    float dpi_ = 96.0f;
    float viewport_width_ = 800.0f;
    float viewport_height_ = 600.0f;

#if BM_LITEHTML_V2
    litehtml::uint_ptr next_image_id_ = 1;
    std::unordered_map<litehtml::uint_ptr, ImageEntry> images_;
#endif

    std::vector<bm_draw_cmd_t>* active_list_ = nullptr;
    std::string clicked_url_;
};

} // namespace
} // namespace bm

struct bm_html_doc {
    std::unique_ptr<bm::DrawListContainer> container;
    litehtml::document::ptr document;
};

extern "C" {

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_create(
    const char* html_utf8,
    const char* base_url,
    const bm_html_host_t* host,
    bm_html_doc_t** out_doc,
    bm_error_t** out_error
) {
    bm::clear_out_error(out_error);
    if (!out_doc) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "out_doc is NULL"));
    }
    *out_doc = nullptr;
    if (!html_utf8) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "html_utf8 is NULL"));
    }
    if (host && host->struct_size != sizeof(bm_html_host_t)) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid bm_html_host_t.struct_size"));
    }

    auto* doc = new (std::nothrow) bm_html_doc{};
    if (!doc) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
    }

    // Workaround for an upstream litehtml bug where inherited `list-style-position: inside`
    // (commonly emitted by Lark Mail / webmail quote wrappers) injects a phantom 16px list-marker
    // left offset into non-list block/inline-block children (breaking stacked CSS fractions, etc.).
    static constexpr const char* kEmailCompatUserCss =
        "div, span, p, td, th, blockquote, section, article, pre, code { list-style-position: outside !important; }\n";

    doc->container = std::make_unique<bm::DrawListContainer>(host, base_url ? base_url : "");
    doc->document = litehtml::document::createFromString(
        html_utf8, doc->container.get(), litehtml::master_css, kEmailCompatUserCss
    );
    if (!doc->document) {
        delete doc;
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "litehtml failed to parse HTML document"));
    }

    *out_doc = doc;
    return BM_OK;
}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_layout(
    bm_html_doc_t* doc,
    float viewport_width,
    float* out_content_width,
    float* out_content_height
) {
    if (!doc || !doc->document || viewport_width <= 0.0f) {
        return BM_ERR_INVALID_ARG;
    }
    doc->container->set_viewport_width(viewport_width);
    doc->document->render(viewport_width);
    if (out_content_width) *out_content_width = bm::to_px(doc->document->width());
    if (out_content_height) *out_content_height = bm::to_px(doc->document->height());
    return BM_OK;
}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_paint(
    bm_html_doc_t* doc,
    float x,
    float y,
    const bm_rect_t* clip_rect,
    bm_draw_list_t** out_list,
    bm_error_t** out_error
) {
    bm::clear_out_error(out_error);
    if (!doc || !doc->document || !out_list) {
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
    }
    *out_list = nullptr;

    litehtml::position clip;
    if (clip_rect) {
        clip.x = clip_rect->x;
        clip.y = clip_rect->y;
        clip.width = clip_rect->width;
        clip.height = clip_rect->height;
    } else {
        clip.x = x;
        clip.y = y;
        clip.width = bm::to_px(doc->document->width()) > 0.0f ? bm::to_px(doc->document->width()) : 10000.0f;
        clip.height = bm::to_px(doc->document->height()) > 0.0f ? bm::to_px(doc->document->height()) : 10000.0f;
    }

    std::vector<bm_draw_cmd_t> recorded;
    doc->container->begin_paint(&recorded);
    doc->document->draw(0, x, y, &clip);
    doc->container->end_paint();

    auto* list = new (std::nothrow) bm_draw_list_t{};
    if (!list) {
        for (auto& c : recorded) {
            delete[] c.text;
            delete[] c.src;
            delete[] c.baseurl;
        }
        return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
    }

    list->count = recorded.size();
    if (!recorded.empty()) {
        list->commands = new (std::nothrow) bm_draw_cmd_t[recorded.size()];
        if (!list->commands) {
            for (auto& c : recorded) {
                delete[] c.text;
                delete[] c.src;
                delete[] c.baseurl;
            }
            delete list;
            return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
        }
        std::memcpy(list->commands, recorded.data(), recorded.size() * sizeof(bm_draw_cmd_t));
    }

    *out_list = list;
    return BM_OK;
}

BURNMAIL_API void BURNMAIL_CALL bm_draw_list_free(bm_draw_list_t* list) {
    if (!list) return;
    if (list->commands) {
        for (size_t i = 0; i < list->count; ++i) {
            delete[] list->commands[i].text;
            delete[] list->commands[i].src;
            delete[] list->commands[i].baseurl;
        }
        delete[] list->commands;
    }
    delete list;
}

BURNMAIL_API char* BURNMAIL_CALL bm_html_doc_hit_test_link(
    bm_html_doc_t* doc,
    float x,
    float y
) {
    if (!doc || !doc->document) return nullptr;
    doc->container->clear_clicked_url();
#if BM_LITEHTML_V2
    auto noop_redraw = [](const litehtml::position&) {};
    doc->document->on_lbutton_down(x, y, x, y, litehtml::mouse_modifier_none, noop_redraw);
    doc->document->on_lbutton_up(x, y, x, y, noop_redraw);
#else
    litehtml::position::vector redraw_boxes;
    doc->document->on_lbutton_down(x, y, x, y, redraw_boxes);
    doc->document->on_lbutton_up(x, y, x, y, redraw_boxes);
#endif
    const std::string& url = doc->container->clicked_url();
    return url.empty() ? nullptr : bm::dup_cstr(url);
}

BURNMAIL_API void BURNMAIL_CALL bm_html_doc_destroy(bm_html_doc_t* doc) {
    if (!doc) return;
    doc->document.reset();
    doc->container.reset();
    delete doc;
}

} // extern "C"
