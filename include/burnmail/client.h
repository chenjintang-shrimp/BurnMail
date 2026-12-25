#ifndef BURNMAIL_CLIENT_H
#define BURNMAIL_CLIENT_H

#include "burnmail/error.h"
#include "burnmail/export.h"
#include "burnmail/oauth.h"
#include "burnmail/types.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
	#endif

	typedef struct bm_account_config
	{
		uint32_t           struct_size;  /* Must be sizeof(bm_account_config_t) */
		const char *       account_id;   /* Caller-assigned stable UTF-8 ID (e.g. UUID) */
		const char *       email;        /* Primary email address */
		const char *       display_name; /* Optional sender display name */
		bm_provider_kind_t provider;
		bm_auth_kind_t     auth_kind;

		/* IMAP / SMTP endpoints (optional for GMAIL/OUTLOOK presets; NULL host uses preset) */
		bm_endpoint_t imap;
		bm_endpoint_t smtp;

		/* Credentials (host app stores secrets in OS keychain and passes them in) */
		const char *username; /* Optional; defaults to email */
		const char *password; /* Used when auth_kind == BM_AUTH_PASSWORD */
		const char *access_token; /* Used when auth_kind == BM_AUTH_OAUTH2_XOAUTH2 */
		const char *refresh_token; /* Optional; enables automatic refresh */
		int64_t token_expires_at_ms;
		const bm_oauth_config_t *oauth; /* Optional; required for automatic refresh */
	} bm_account_config_t;

	/**
 * Invoked when BurnMail automatically refreshes an OAuth2 token,
 * so the host UI can persist updated tokens back into OS keychain.
 */
	typedef void (BURNMAIL_CALL *bm_token_refreshed_cb)(
			const char *             account_id,
			const bm_oauth_tokens_t *new_tokens,
			void *                   user_data
		);

	typedef struct bm_client_options
	{
		uint32_t struct_size; /* Must be sizeof(bm_client_options_t) */
		const char *db_path; /* SQLite database file path (UTF-8), or ":memory:" */
		const char *ca_bundle_path;
		/* Optional custom CA bundle PEM path (useful on Win7/Android) */
		int32_t connect_timeout_ms; /* 0 uses default (15000 ms) */
		int32_t request_timeout_ms; /* 0 uses default (60000 ms) */
		bm_proxy_config_t proxy; /* Zero-init defaults to BM_PROXY_SYSTEM */
		bm_token_refreshed_cb on_token_refreshed;
		void *user_data;
	} bm_client_options_t;

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_client_create(
			const bm_client_options_t *options,
			bm_client_t **             out_client,
			bm_error_t **              out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_client_destroy(bm_client_t * client);

	/** Adds or updates an account in the client and local SQLite metadata store. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_upsert(
			bm_client_t *              client,
			const bm_account_config_t *config,
			bm_error_t **              out_error
		);

	/** Removes an account and its cached local data. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_remove(
			bm_client_t *client,
			const char * account_id,
			bm_error_t **out_error
		);

	/** Updates in-memory credentials/tokens for an existing account. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_update_tokens(
			bm_client_t *client,
			const char * account_id,
			const char * access_token,
			const char * refresh_token,
			int64_t      expires_at_ms,
			bm_error_t **out_error
		);

	/** Verifies IMAP and SMTP connectivity and authentication for an account. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_test_connection(
			bm_client_t *      client,
			const char *       account_id,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_CLIENT_H */
