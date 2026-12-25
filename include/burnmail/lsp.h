#ifndef BURNMAIL_LSP_H
#define BURNMAIL_LSP_H

#include "burnmail/error.h"
#include "burnmail/export.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

	typedef struct bm_lsp_session bm_lsp_session_t;

	typedef struct bm_lsp_options
	{
		size_t             struct_size;       /* Must be sizeof(bm_lsp_options_t) */
		const char        *command;           /* Executable name or path, e.g. "tinymist", "marksman" */
		const char *const *args;              /* Optional CLI args, e.g. {"lsp"} */
		size_t             arg_count;
		const char        *workspace_root;    /* Optional workspace directory or file:// URI */
		const char        *init_options_json; /* Optional JSON object for initializationOptions */
		uint32_t           init_timeout_ms;   /* 0 defaults to 5000 ms */
	} bm_lsp_options_t;

	typedef struct bm_lsp_diagnostic
	{
		int32_t start_line;
		int32_t start_col;
		int32_t end_line;
		int32_t end_col;
		int32_t severity; /* 1=Error, 2=Warning, 3=Info, 4=Hint */
		char   *message;
		char   *code;     /* Optional diagnostic code or NULL */
	} bm_lsp_diagnostic_t;

	typedef struct bm_lsp_diagnostic_list
	{
		bm_lsp_diagnostic_t *items;
		size_t               count;
	} bm_lsp_diagnostic_list_t;

	typedef struct bm_lsp_completion_item
	{
		char   *label;
		char   *insert_text;   /* Optional, falls back to label when NULL */
		char   *detail;        /* Optional */
		char   *documentation; /* Optional */
		int32_t kind;          /* LSP CompletionItemKind */
	} bm_lsp_completion_item_t;

	typedef struct bm_lsp_completion_list
	{
		bm_lsp_completion_item_t *items;
		size_t                    count;
		bool                      is_incomplete;
	} bm_lsp_completion_list_t;

	typedef struct bm_lsp_hover
	{
		char *contents; /* Markdown or plain text hover documentation */
	} bm_lsp_hover_t;

	/*
	 * Register an explicit binary path or directory override for a named LSP server
	 * (e.g. "tinymist" -> "D:/Tools/tinymist.exe"). Pass NULL or "" as path to clear.
	 */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_set_server_path(
		const char  *executable_name,
		const char  *path,
		bm_error_t **out_error);

	/* Append an extra directory (scanned recursively up to 2 levels) for LSP discovery. */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_add_search_dir(
		const char  *dir_path,
		bm_error_t **out_error);

	/* Clear all runtime overrides added via bm_lsp_set_server_path / bm_lsp_add_search_dir. */
	BURNMAIL_API void BURNMAIL_CALL bm_lsp_clear_search_overrides(void);

	/*
	 * Locate an LSP server binary (e.g. "tinymist", "marksman") using priority order:
	 *   1. Direct path (if executable_name contains '/' or '\\')
	 *   2. Runtime override (bm_lsp_set_server_path)
	 *   3. Env override BURNMAIL_LSP_<NAME> (e.g. BURNMAIL_LSP_TINYMIST)
	 *   4. lsp.json config ("servers" map in user config or ./Tools/lsp/lsp.json)
	 *   5. System PATH
	 *   6. Custom search dirs (bm_lsp_add_search_dir, BURNMAIL_LSP_DIR/PATH, lsp.json "search_dirs")
	 *   7. Bundled ./Tools/lsp/<subdir> and <exe_dir>/Tools/lsp/<subdir> (including nested bin/ and prefixed binaries)
	 * Caller frees *out_path via bm_string_free().
	 */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_find_server(
		const char  *executable_name,
		char       **out_path,
		bm_error_t **out_error);

	/* Spawn a stdio JSON-RPC LSP server process and complete initialize + initialized handshake. */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_session_start(
		const bm_lsp_options_t *options,
		bm_lsp_session_t      **out_session,
		bm_error_t            **out_error);

	/* Gracefully send shutdown + exit, close pipes, and terminate the child server process. */
	BURNMAIL_API void BURNMAIL_CALL bm_lsp_session_stop(bm_lsp_session_t *session);

	BURNMAIL_API bool BURNMAIL_CALL bm_lsp_session_is_alive(const bm_lsp_session_t *session);

	/* Document synchronization (full text sync). */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_did_open(
		bm_lsp_session_t *session,
		const char       *uri,
		const char       *language_id,
		int32_t           version,
		const char       *text,
		bm_error_t      **out_error);

	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_did_change(
		bm_lsp_session_t *session,
		const char       *uri,
		int32_t           version,
		const char       *full_text,
		bm_error_t      **out_error);

	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_did_close(
		bm_lsp_session_t *session,
		const char       *uri,
		bm_error_t      **out_error);

	/* Synchronous LSP queries with timeout (0 defaults to 3000 ms). */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_complete(
		bm_lsp_session_t          *session,
		const char                *uri,
		int32_t                    line,
		int32_t                    character,
		uint32_t                   timeout_ms,
		bm_lsp_completion_list_t **out_list,
		bm_error_t               **out_error);

	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_hover(
		bm_lsp_session_t *session,
		const char       *uri,
		int32_t           line,
		int32_t           character,
		uint32_t          timeout_ms,
		bm_lsp_hover_t  **out_hover,
		bm_error_t      **out_error);

	/* Snapshot latest textDocument/publishDiagnostics received for uri. */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_poll_diagnostics(
		bm_lsp_session_t          *session,
		const char                *uri,
		bm_lsp_diagnostic_list_t **out_list,
		bm_error_t               **out_error);

	/* Generic JSON-RPC escape hatch for server extensions (e.g. tinymist/exportPdf, workspace/executeCommand). */
	BURNMAIL_API bm_status_t BURNMAIL_CALL bm_lsp_raw_request(
		bm_lsp_session_t *session,
		const char       *method,
		const char       *params_json,
		uint32_t          timeout_ms,
		char            **out_result_json,
		bm_error_t      **out_error);

	BURNMAIL_API void BURNMAIL_CALL bm_lsp_diagnostic_list_free(bm_lsp_diagnostic_list_t *list);
	BURNMAIL_API void BURNMAIL_CALL bm_lsp_completion_list_free(bm_lsp_completion_list_t *list);
	BURNMAIL_API void BURNMAIL_CALL bm_lsp_hover_free(bm_lsp_hover_t *hover);

#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_LSP_H */
