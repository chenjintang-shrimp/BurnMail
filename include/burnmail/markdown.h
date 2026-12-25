#ifndef BURNMAIL_MARKDOWN_H
#define BURNMAIL_MARKDOWN_H

#include "burnmail/error.h"
#include "burnmail/export.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bm_markdown_flags {
    BM_MD_DEFAULT       = 0,
    BM_MD_GFM           = 1u << 0, /* Tables, strikethrough, task lists, autolinks */
    BM_MD_LATEX_MATH    = 1u << 1, /* $...$ inline & $$...$$ display LaTeX math spans */
    BM_MD_GITHUB_ALERTS = 1u << 2, /* > [!NOTE], [!TIP], [!IMPORTANT], [!WARNING], [!CAUTION] */
    BM_MD_DARK_THEME    = 1u << 3  /* Emit dark-surface inline CSS (for local dark preview) */
} bm_markdown_flags_t;

typedef struct bm_math_render_output {
    uint8_t* png_bytes;      /* Heap-allocated PNG bytes (freed via math_free or free()) */
    size_t   png_len;
    float    display_width;  /* Logical CSS width in px (0 = auto) */
    float    display_height; /* Logical CSS height in px (0 = auto) */
    float    baseline_px;    /* Optional baseline offset in px for inline vertical-align */
} bm_math_render_output_t;

typedef void (BURNMAIL_CALL *bm_math_free_fn)(uint8_t* png_bytes, void* user_data);

/*
 * Pluggable LaTeX math renderer callback.
 * Return true with non-empty png_bytes to embed as an inline CID PNG
 * (multipart/related, 100% compatible with Gmail/Outlook/Apple Mail/Feishu).
 * Return false to fall back to BurnMail's built-in email-safe HTML/Unicode math formatter.
 */
typedef bool (BURNMAIL_CALL *bm_math_renderer_cb)(
    const char*              latex_utf8,
    size_t                   latex_len,
    bool                     is_display,
    bm_math_render_output_t* out_png,
    void*                    user_data
);

typedef struct bm_markdown_options {
    uint32_t            struct_size;    /* Must be sizeof(bm_markdown_options_t) */
    uint32_t            flags;          /* Bitmask of bm_markdown_flags_t (0 = GFM | LATEX_MATH | GITHUB_ALERTS) */
    bm_math_renderer_cb math_renderer;  /* Optional pluggable LaTeX -> PNG backend */
    bm_math_free_fn     math_free;      /* Optional custom freer for png_bytes (defaults to free()) */
    void*               math_user_data;
} bm_markdown_options_t;

typedef struct bm_inline_asset {
    char*    content_id; /* e.g. "math-1@burnmail" */
    char*    filename;   /* e.g. "math-1.png" */
    char*    mime_type;  /* e.g. "image/png" */
    uint8_t* data;
    size_t   data_len;
} bm_inline_asset_t;

typedef struct bm_compiled_markdown {
    char*              html;               /* Email-safe inline-CSS HTML document */
    char*              plain_text;         /* Original UTF-8 Markdown source (for text/plain part) */
    bm_inline_asset_t* inline_assets;      /* Generated inline CID assets (e.g. math PNGs) */
    size_t             inline_asset_count;
} bm_compiled_markdown_t;

/*
 * Compile GFM + LaTeX Markdown into email-safe inline-CSS HTML and optional inline CID assets.
 * Output can be sent directly via bm_draft_t (multipart/alternative + multipart/related)
 * or previewed locally via bm_html_doc_create (litehtml).
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_markdown_compile(
    const char*                  markdown_utf8,
    size_t                       markdown_len,
    const bm_markdown_options_t* options,
    bm_compiled_markdown_t**     out_result,
    bm_error_t**                 out_error
);

BURNMAIL_API void BURNMAIL_CALL bm_compiled_markdown_free(bm_compiled_markdown_t* result);

#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_MARKDOWN_H */
