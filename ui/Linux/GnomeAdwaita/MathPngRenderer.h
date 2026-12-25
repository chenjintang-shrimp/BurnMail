#pragma once

#include <burnmail/markdown.h>

#include <cstddef>
#include <cstdint>

namespace BurnMail::Gnome {

struct MathRenderConfig {
    bool  dark_theme = false;
    float base_font_px = 15.5f;
};

// Publication-quality TeX box-model LaTeX -> 2x HiDPI PNG renderer using Cairo + Pango.
// Plugs directly into bm_markdown_options_t::math_renderer so both local preview and
// outgoing multipart/related emails embed crisp PNG formula images.
bool BURNMAIL_CALL RenderLatexToPng(
    const char*              latex_utf8,
    size_t                   latex_len,
    bool                     is_display,
    bm_math_render_output_t* out_png,
    void*                    user_data
);

} // namespace BurnMail::Gnome
