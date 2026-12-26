#ifndef BURNMAIL_HTML_RENDER_H
#define BURNMAIL_HTML_RENDER_H

#include "burnmail/error.h"
#include "burnmail/export.h"
#include "burnmail/types.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
	#endif

	typedef struct bm_html_doc bm_html_doc_t;

	typedef struct bm_rect
	{
		float x;
		float y;
		float width;
		float height;
	} bm_rect_t;

	typedef struct bm_color
	{
		uint8_t r;
		uint8_t g;
		uint8_t b;
		uint8_t a;
	} bm_color_t;

	typedef struct bm_border_radius
	{
		float top_left_x;
		float top_left_y;
		float top_right_x;
		float top_right_y;
		float bottom_right_x;
		float bottom_right_y;
		float bottom_left_x;
		float bottom_left_y;
	} bm_border_radius_t;

	typedef enum bm_border_style
	{
		BM_BORDER_NONE   = 0,
		BM_BORDER_SOLID  = 1,
		BM_BORDER_DOTTED = 2,
		BM_BORDER_DASHED = 3,
		BM_BORDER_DOUBLE = 4
	} bm_border_style_t;

	typedef struct bm_border_side
	{
		float             width;
		bm_border_style_t style;
		bm_color_t        color;
	} bm_border_side_t;

	typedef struct bm_borders
	{
		bm_border_side_t   left;
		bm_border_side_t   top;
		bm_border_side_t   right;
		bm_border_side_t   bottom;
		bm_border_radius_t radius;
	} bm_borders_t;

	typedef struct bm_font_desc
	{
		const char *family;
		float       size_px;
		int32_t     weight; /* CSS font-weight: 400 normal, 700 bold */
		bool        italic;
		bool        underline;
		bool        linethrough;
		bool        overline;
	} bm_font_desc_t;

	typedef struct bm_font_metrics
	{
		float height;
		float ascent;
		float descent;
		float x_height;
	} bm_font_metrics_t;

	typedef uintptr_t(BURNMAIL_CALL *bm_html_create_font_fn)(
			const bm_font_desc_t *desc,
			bm_font_metrics_t *   out_metrics,
			void *                user_data
		);

	typedef void (BURNMAIL_CALL *bm_html_delete_font_fn)(
			uintptr_t font_handle,
			void *    user_data
		);

	typedef float (BURNMAIL_CALL *bm_html_measure_text_fn)(
			const char *text_utf8,
			uintptr_t   font_handle,
			void *      user_data
		);

	typedef void (BURNMAIL_CALL *bm_html_get_image_size_fn)(
			const char *src,
			const char *baseurl,
			float *     out_width,
			float *     out_height,
			void *      user_data
		);

	typedef void (BURNMAIL_CALL *bm_html_load_image_fn)(
			const char *src,
			const char *baseurl,
			bool        redraw_on_ready,
			void *      user_data
		);

	/**
 * Platform-provided font & image metrics callbacks for litehtml layout.
 * Any callback may be NULL to use built-in fallback metrics.
 */
	typedef struct bm_html_host
	{
		uint32_t struct_size; /* Must be sizeof(bm_html_host_t) */
		const char *default_font_family; /* Optional; defaults to "sans-serif" */
		float default_font_size_px; /* Optional; defaults to 16.0f */
		float dpi; /* Optional; defaults to 96.0f */
		bm_html_create_font_fn create_font;
		bm_html_delete_font_fn delete_font;
		bm_html_measure_text_fn measure_text;
		bm_html_get_image_size_fn get_image_size;
		bm_html_load_image_fn load_image;
		void *user_data;
	} bm_html_host_t;

	typedef enum bm_draw_cmd_kind
	{
		BM_DRAW_FILL_RECT   = 0,
		BM_DRAW_TEXT        = 1,
		BM_DRAW_BORDER      = 2,
		BM_DRAW_IMAGE       = 3,
		BM_DRAW_LIST_MARKER = 4,
		BM_DRAW_PUSH_CLIP   = 5,
		BM_DRAW_POP_CLIP    = 6
	} bm_draw_cmd_kind_t;

	typedef enum bm_list_marker_type
	{
		BM_MARKER_DISC   = 0,
		BM_MARKER_CIRCLE = 1,
		BM_MARKER_SQUARE = 2,
		BM_MARKER_IMAGE  = 3
	} bm_list_marker_type_t;

	typedef struct bm_draw_cmd
	{
		bm_draw_cmd_kind_t kind;
		bm_rect_t rect;
		bm_color_t color;
		bm_border_radius_t radius;
		bm_borders_t borders;
		uintptr_t font_handle; /* Used by BM_DRAW_TEXT */
		char *text; /* UTF-8 text for BM_DRAW_TEXT */
		char *src; /* Image URL / cid: for BM_DRAW_IMAGE / BM_DRAW_LIST_MARKER */
		char *baseurl; /* Base URL for BM_DRAW_IMAGE / BM_DRAW_LIST_MARKER */
		bm_list_marker_type_t marker; /* Used by BM_DRAW_LIST_MARKER */
	} bm_draw_cmd_t;

	typedef struct bm_draw_list
	{
		bm_draw_cmd_t *commands;
		size_t         count;
	} bm_draw_list_t;

	/** Parses an HTML email body into a layoutable litehtml document. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_create(
			const char *          html_utf8,
			const char *          base_url,
			const bm_html_host_t *host,
			/* Optional; NULL uses fallback metrics */
			bm_html_doc_t **      out_doc,
			bm_error_t **         out_error
		);

	/** Performs layout for the given viewport width and returns content dimensions. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_layout(
			bm_html_doc_t *doc,
			float          viewport_width,
			float *        out_content_width,
			float *        out_content_height
		);

	/**
 * Records flat draw commands for the visible clip_rect (or full document if clip_rect is NULL).
 * Free the returned list with bm_draw_list_free().
 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_paint(
			bm_html_doc_t *  doc,
			float            x,
			float            y,
			const bm_rect_t *clip_rect,
			bm_draw_list_t **out_list,
			bm_error_t **    out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_draw_list_free(bm_draw_list_t *list);

	/**
 * Hit-tests (x, y) in document coordinates for an anchor (<a href="...">).
 * Returns a newly allocated UTF-8 URL (free with bm_string_free) to be opened
 * by the platform's native browser/handler, or NULL if no link was hit.
 */
BURNMAIL_API char * BURNMAIL_CALL bm_html_doc_hit_test_link(
			bm_html_doc_t *doc,
			float          x,
			float          y
		);

	typedef struct bm_text_selection
	{
		char *     selected_text; /* Newly allocated UTF-8 selected text */
		bm_rect_t *rects;         /* Highlight rectangles in document coordinates */
		size_t     rect_count;
	} bm_text_selection_t;

	/**
	 * Computes character-accurate text selection between two points in document
	 * coordinates (anchor -> focus, supporting forward & backward multi-line drag).
	 * Free the returned selection with bm_text_selection_free().
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_select_range(
			bm_html_doc_t *       doc,
			float                 anchor_x,
			float                 anchor_y,
			float                 focus_x,
			float                 focus_y,
			bm_text_selection_t **out_selection,
			bm_error_t **         out_error
		);

	/**
	 * Selects the word at (x, y) in document coordinates (for double-click / long-press).
	 * Free the returned selection with bm_text_selection_free().
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_select_word(
			bm_html_doc_t *       doc,
			float                 x,
			float                 y,
			bm_text_selection_t **out_selection,
			bm_error_t **         out_error
		);

	/**
	 * Selects all text in the laid-out document (for Ctrl+A / Cmd+A).
	 * Free the returned selection with bm_text_selection_free().
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_html_doc_select_all(
			bm_html_doc_t *       doc,
			bm_text_selection_t **out_selection,
			bm_error_t **         out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_text_selection_free(bm_text_selection_t *sel);

BURNMAIL_API void BURNMAIL_CALL bm_html_doc_destroy(bm_html_doc_t *doc);

	/**
	 * Fetches a remote http(s):// resource (such as an HTML email image) using
	 * BurnMail's libcurl stack with OS system proxy auto-detection and native root CAs.
	 * Free *out_bytes with bm_bytes_free() and *out_mime_type with bm_string_free().
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_http_fetch_url(
			const char *              url,
			const bm_proxy_config_t * proxy,
			uint32_t                  max_bytes,
			uint32_t                  timeout_ms,
			bm_cancel_token_t *       cancel,
			uint8_t **                out_bytes,
			size_t *                  out_len,
			char **                   out_mime_type,
			bm_error_t **             out_error
		);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_HTML_RENDER_H */
