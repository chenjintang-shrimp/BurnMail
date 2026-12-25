#ifndef BURNMAIL_TYPST_H
#define BURNMAIL_TYPST_H

#include "burnmail/error.h"
#include "burnmail/export.h"
#include "burnmail/markdown.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bm_typst_flags {
    BM_TYPST_DEFAULT            = 0,       /* HTML-first (prose/tables/links as real HTML; math formulas as inline 2x PNG), cross-workspace templates ALLOWED */
    BM_TYPST_RESTRICT_WORKSPACE = 1u << 0, /* Restrict Typst --root strictly to working_dir */
    BM_TYPST_DARK_THEME         = 1u << 1, /* Dark surface & light ink (for local dark preview) */
    BM_TYPST_FORCE_PNG          = 1u << 2  /* Render entire document as PNG pages instead of HTML */
} bm_typst_flags_t;

typedef struct bm_typst_options {
    uint32_t           struct_size;                 /* Must be sizeof(bm_typst_options_t) */
    uint32_t           flags;                       /* Bitmask of bm_typst_flags_t */
    const char*        typst_binary;                /* Optional path to typst CLI (NULL = auto-detect) */
    const char*        working_dir;                 /* Optional base dir for resolving relative #import paths */
    const char*        root_dir;                    /* Optional explicit --root override */
    const char* const* template_search_paths;       /* Optional extra search dirs for external templates */
    size_t             template_search_path_count;
    float              ppi;                         /* PNG DPI when rendering math/pages (0 = default 192.0 = 2x CSS px) */
    int32_t            timeout_ms;                  /* 0 = default 15000 ms */
} bm_typst_options_t;

/*
 * Locate the `typst` CLI executable using priority:
 *   1. Explicit override_bin (file or directory)
 *   2. Env BURNMAIL_TYPST_BIN / BURNMAIL_TYPST_PATH
 *   3. System PATH
 *   4. Bundled ./Tools/typst/<subdir> and <exe_dir>/Tools/typst/<subdir> (and ./Tools/lsp/<subdir>)
 * Caller frees *out_path via bm_string_free().
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_typst_find_binary(
    const char*  override_bin,
    char**       out_path,
    bm_error_t** out_error
);

/* Returns true if a usable `typst` CLI executable can be found. */
BURNMAIL_API bool BURNMAIL_CALL bm_typst_is_available(const char* typst_binary);

/*
 * Compile Typst source into email-safe HTML + inline CID PNG formula assets.
 * Prose, headings, links, lists, tables, and code stay real selectable HTML;
 * math equations are rendered by Typst into crisp 2x HiDPI PNGs with protective
 * white matte for outgoing emails (so dark-mode recipients always stay legible).
 * By default, allows cross-workspace & cross-drive `#import` / `#include` templates.
 * Free the result with bm_compiled_markdown_free().
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_typst_compile(
    const char*                typst_utf8,
    size_t                     typst_len,
    const bm_typst_options_t*  options,
    bm_compiled_markdown_t**   out_result,
    bm_error_t**               out_error
);

#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_TYPST_H */
