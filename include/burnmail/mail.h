#ifndef BURNMAIL_MAIL_H
#define BURNMAIL_MAIL_H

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

	typedef enum bm_folder_role
	{
		BM_FOLDER_CUSTOM  = 0,
		BM_FOLDER_INBOX   = 1,
		BM_FOLDER_SENT    = 2,
		BM_FOLDER_DRAFTS  = 3,
		BM_FOLDER_TRASH   = 4,
		BM_FOLDER_JUNK    = 5,
		BM_FOLDER_ARCHIVE = 6,
		BM_FOLDER_ALL     = 7
	} bm_folder_role_t;

	typedef enum bm_message_flags
	{
		BM_FLAG_NONE     = 0,
		BM_FLAG_SEEN     = 1u << 0,
		BM_FLAG_FLAGGED  = 1u << 1,
		BM_FLAG_ANSWERED = 1u << 2,
		BM_FLAG_DRAFT    = 1u << 3,
		BM_FLAG_DELETED  = 1u << 4
	} bm_message_flags_t;

	typedef struct bm_folder
	{
		char *           folder_id; /* Remote mailbox name / path (UTF-8) */
		char *           display_name;
		char *           delimiter;
		bm_folder_role_t role;
		uint32_t         total_count;
		uint32_t         unread_count;
		uint64_t         uid_validity;
	} bm_folder_t;

	typedef struct bm_folder_list
	{
		bm_folder_t *items;
		size_t       count;
	} bm_folder_list_t;

	typedef struct bm_message_summary
	{
		char *account_id; /* Owning account_id (useful for unified inbox queries) */
		char *folder_id;  /* Owning folder_id (useful for unified inbox queries) */
		char *message_uid; /* Folder-scoped UID (IMAP UID string; JMAP ID later) */
		char *message_id; /* RFC 5322 Message-ID header */
		char *thread_id; /* Thread grouping key (References / X-GM-THRID) */
		char *subject;
		char *snippet; /* Short plain-text preview */
		bm_address_t from;
		bm_address_t *to;
		size_t to_count;
		int64_t date_ms; /* UTC epoch milliseconds */
		uint32_t flags; /* Bitmask of bm_message_flags_t */
		uint64_t size_bytes;
		bool has_attachments;
	} bm_message_summary_t;

	typedef struct bm_message_summary_list
	{
		bm_message_summary_t *items;
		size_t                count;
	} bm_message_summary_list_t;

	typedef struct bm_attachment_meta
	{
		char *   part_id;
		char *   filename;
		char *   mime_type;
		char *   content_id; /* Non-NULL for inline CID images */
		uint64_t size_bytes;
		bool     is_inline;
	} bm_attachment_meta_t;

	typedef struct bm_message_detail
	{
		bm_message_summary_t  summary;
		bm_address_t *        cc;
		size_t                cc_count;
		bm_address_t *        reply_to;
		size_t                reply_to_count;
		char *                body_plain; /* Optional UTF-8 plain text body */
		char *                body_html;  /* Optional UTF-8 HTML body */
		bm_attachment_meta_t *attachments;
		size_t                attachment_count;
	} bm_message_detail_t;

	typedef struct bm_sync_progress
	{
		uint32_t fetched;
		uint32_t total;
	} bm_sync_progress_t;

	typedef void (BURNMAIL_CALL *bm_sync_progress_cb)(
			const bm_sync_progress_t *progress,
			void *                    user_data
		);

	typedef struct bm_attachment_input
	{
		const char *   filename;
		const char *   mime_type;
		const uint8_t *data;
		size_t         data_len;
		const char *   content_id; /* Optional, for inline images */
		bool           is_inline;
	} bm_attachment_input_t;

	typedef struct bm_draft
	{
		uint32_t                     struct_size; /* Must be sizeof(bm_draft_t) */
		const bm_address_t *         to;
		size_t                       to_count;
		const bm_address_t *         cc;
		size_t                       cc_count;
		const bm_address_t *         bcc;
		size_t                       bcc_count;
		const char *                 subject;
		const char *                 body_plain; /* Optional */
		const char *                 body_html;  /* Optional */
		const char *                 in_reply_to;
		const char *                 references;
		const bm_attachment_input_t *attachments;
		size_t                       attachment_count;
	} bm_draft_t;

	/* Folder operations */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_list_folders(
			bm_client_t *      client,
			const char *       account_id,
			bool               refresh_remote,
			bm_cancel_token_t *cancel,
			bm_folder_list_t **out_folders,
			bm_error_t **      out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_folder_list_free(bm_folder_list_t *list);

	/* Incremental sync into local SQLite cache */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_sync_folder(
			bm_client_t *       client,
			const char *        account_id,
			const char *        folder_id,
			uint32_t            max_initial_fetch,
			bm_sync_progress_cb on_progress,
			void *              user_data,
			bm_cancel_token_t * cancel,
			bm_error_t **       out_error
		);

	/* Fast local query against SQLite cache */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_query_messages(
			bm_client_t *               client,
			const char *                account_id,
			const char *                folder_id,
			const char *                search_query,
			/* Optional full-text / subject / sender filter */
			uint32_t                    offset,
			uint32_t                    limit,
			bm_message_summary_list_t **out_messages,
			bm_error_t **               out_error
		);

	/* Aggregated cross-account query against local SQLite cache (e.g. Unified Inbox) */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_query_unified_messages(
			bm_client_t *               client,
			bm_folder_role_t            role,
			const char *                search_query,
			uint32_t                    offset,
			uint32_t                    limit,
			bm_message_summary_list_t **out_messages,
			bm_error_t **               out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_message_summary_list_free(
		bm_message_summary_list_t *list);

	/* Fetch full message body & attachment metadata (cache-first, remote fallback) */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_fetch_message(
			bm_client_t *         client,
			const char *          account_id,
			const char *          folder_id,
			const char *          message_uid,
			bm_cancel_token_t *   cancel,
			bm_message_detail_t **out_detail,
			bm_error_t **         out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_message_detail_free(bm_message_detail_t *detail);

	/* Download a single attachment payload */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_fetch_attachment(
			bm_client_t *      client,
			const char *       account_id,
			const char *       folder_id,
			const char *       message_uid,
			const char *       part_id,
			bm_cancel_token_t *cancel,
			uint8_t **         out_bytes,
			size_t *           out_len,
			bm_error_t **      out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_bytes_free(uint8_t * bytes);

	/* Message mutations */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_set_message_flags(
			bm_client_t *      client,
			const char *       account_id,
			const char *       folder_id,
			const char *const* message_uids,
			size_t             uid_count,
			uint32_t           add_flags,
			uint32_t           remove_flags,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		);

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_move_messages(
			bm_client_t *      client,
			const char *       account_id,
			const char *       src_folder_id,
			const char *       dst_folder_id,
			const char *const* message_uids,
			size_t             uid_count,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		);

	/* SMTP send */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_send_message(
			bm_client_t *      client,
			const char *       account_id,
			const bm_draft_t * draft,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		);

	/* Real-time folder watch (IMAP IDLE; JMAP EventSource later) */
	typedef enum bm_watch_event_kind
	{
		BM_WATCH_NEW_MAIL      = 0,
		BM_WATCH_FLAGS_CHANGED = 1,
		BM_WATCH_DISCONNECTED  = 2
	} bm_watch_event_kind_t;

	typedef void (BURNMAIL_CALL *bm_watch_event_cb)(
			const char *          account_id,
			const char *          folder_id,
			bm_watch_event_kind_t event_kind,
			void *                user_data
		);

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_folder_watch_start(
			bm_client_t *       client,
			const char *        account_id,
			const char *        folder_id,
			bm_watch_event_cb   on_event,
			void *              user_data,
			bm_watch_handle_t **out_watch,
			bm_error_t **       out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_folder_watch_stop(bm_watch_handle_t * watch);

	/* Offline local drafts (stored in local SQLite, works completely offline) */
	typedef struct bm_local_draft_attachment
	{
		char *   filename;
		char *   mime_type;
		uint8_t *data;
		size_t   data_len;
	} bm_local_draft_attachment_t;

	typedef struct bm_local_draft
	{
		char *                       draft_id;    /* NULL/empty creates new draft; non-empty updates existing */
		char *                       account_id;
		char *                       to;
		char *                       cc;
		char *                       bcc;
		char *                       subject;
		char *                       body;        /* Raw Markdown / Typst / Plain source */
		char *                       format;      /* "markdown" | "typst" | "plain" */
		char *                       in_reply_to;
		char *                       references;
		int64_t                      updated_ms;  /* UTC epoch ms (auto-set on save if 0) */
		bm_local_draft_attachment_t *attachments; /* NULL on list(); populated on get() */
		size_t                       attachment_count;
	} bm_local_draft_t;

	typedef struct bm_local_draft_list
	{
		bm_local_draft_t *items;
		size_t            count;
	} bm_local_draft_list_t;

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_save(
			bm_client_t *           client,
			const bm_local_draft_t *draft,
			char **                 out_draft_id,
			bm_error_t **           out_error
		);

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_list(
			bm_client_t *            client,
			const char *             account_id_or_null,
			bm_local_draft_list_t ** out_list,
			bm_error_t **            out_error
		);

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_get(
			bm_client_t *       client,
			const char *        draft_id,
			bm_local_draft_t ** out_draft,
			bm_error_t **       out_error
		);

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_delete(
			bm_client_t *client,
			const char * draft_id,
			bm_error_t **out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_local_draft_free(bm_local_draft_t *draft);
BURNMAIL_API void BURNMAIL_CALL bm_local_draft_list_free(bm_local_draft_list_t *list);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_MAIL_H */
