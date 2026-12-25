#pragma once

#include <burnmail/markdown.h>

#include <cstddef>
#include <cstdint>

namespace BurnMail::QtBreeze {

struct QtMathRenderConfig {
    bool  dark_theme   = false;
    float base_font_px = 15.0f;
};

// Qt QPainter + QImage 2x HiDPI LaTeX -> PNG renderer callback for bm_markdown_compile().
bool BURNMAIL_CALL RenderLatexToPngQt(
    const char*              latex_utf8,
    size_t                   latex_len,
    bool                     is_display,
    bm_math_render_output_t* out_png,
    void*                    user_data
);

} // namespace BurnMail::QtBreeze
