#ifndef BURNMAIL_OAUTH_H
#define BURNMAIL_OAUTH_H

#include "burnmail/error.h"
#include "burnmail/export.h"
#include "burnmail/types.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
	#endif

	typedef enum bm_oauth_provider
	{
		BM_OAUTH_CUSTOM  = 0,
		BM_OAUTH_GMAIL   = 1,
		BM_OAUTH_OUTLOOK = 2
	} bm_oauth_provider_t;

	typedef struct bm_oauth_config
	{
		uint32_t            struct_size; /* Must be sizeof(bm_oauth_config_t) */
		bm_oauth_provider_t provider;
		const char *        client_id;     /* Required */
		const char *        client_secret; /* Optional (public native clients use PKCE) */
		const char *        redirect_uri;
		/* Required (e.g. http://127.0.0.1:PORT/callback or custom scheme) */
		const char *        scopes; /* Optional; NULL uses provider default mail scopes */
		const char *        tenant; /* Outlook only; NULL defaults to "common" */
		/* Custom provider endpoints (ignored when provider != BM_OAUTH_CUSTOM) */
		const char *        auth_endpoint;
		const char *        token_endpoint;
		const char *        ca_bundle_path; /* Optional custom CA bundle PEM path */
		bm_proxy_config_t   proxy;          /* Zero-init defaults to BM_PROXY_SYSTEM */
	} bm_oauth_config_t;

	typedef struct bm_oauth_auth_request
	{
		char *authorize_url;
		/* Open this URL in system browser / ASWebAuthenticationSession / Custom Tabs */
		char *state;         /* CSRF state to verify on redirect */
		char *code_verifier; /* PKCE S256 verifier to pass into bm_oauth_exchange_code */
	} bm_oauth_auth_request_t;

	typedef struct bm_oauth_tokens
	{
		char *  access_token;
		char *  refresh_token; /* May be NULL if server did not rotate refresh token */
		char *  scope;
		char *  token_type;
		int64_t expires_at_ms; /* UTC epoch milliseconds */
		char *  account_email; /* Optional; decoded from OIDC id_token (preferred_username / email) */
		char *  account_name;  /* Optional; decoded from OIDC id_token (name) */
	} bm_oauth_tokens_t;

	typedef struct bm_oauth_loopback bm_oauth_loopback_t;

	/** Generates an OAuth2 + PKCE (S256) authorization URL for Gmail / Outlook / custom provider. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_build_auth_request(
			const bm_oauth_config_t * config,
			bm_oauth_auth_request_t **out_request,
			bm_error_t **             out_error
		);

	/** Exchanges an authorization code + PKCE verifier for access and refresh tokens. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_exchange_code(
			const bm_oauth_config_t *config,
			const char *             authorization_code,
			const char *             code_verifier,
			bm_cancel_token_t *      cancel,
			bm_oauth_tokens_t **     out_tokens,
			bm_error_t **            out_error
		);

	/** Refreshes an expired access token using a refresh token. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_refresh_token(
			const bm_oauth_config_t *config,
			const char *             refresh_token,
			bm_cancel_token_t *      cancel,
			bm_oauth_tokens_t **     out_tokens,
			bm_error_t **            out_error
		);

	/**
	 * Starts a local RFC 8252 loopback HTTP callback listener on 127.0.0.1
	 * (ephemeral port when preferred_port == 0) and builds a PKCE S256 authorize URL
	 * with redirect_uri = http://localhost:<bound_port> (preserving any custom path).
	 * Open *out_authorize_url in the system browser, then call bm_oauth_loopback_finish().
	 * Free *out_authorize_url with bm_string_free().
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_loopback_start(
			const bm_oauth_config_t *config,
			uint16_t                 preferred_port,
			bm_oauth_loopback_t **   out_loopback,
			char **                  out_authorize_url,
			bm_error_t **            out_error
		);

	/** Returns the actual bound localhost TCP port of an active loopback session. */
BURNMAIL_API uint16_t BURNMAIL_CALL bm_oauth_loopback_port(const bm_oauth_loopback_t *loopback);

	/**
	 * Waits for the browser OAuth2 redirect on localhost, validates CSRF state,
	 * replies with a confirmation HTML page, and exchanges the code + PKCE verifier
	 * for tokens (including decoded OIDC account_email / account_name when present).
	 * timeout_ms == 0 defaults to 180000 ms (3 minutes).
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_loopback_finish(
			bm_oauth_loopback_t *loopback,
			uint32_t             timeout_ms,
			bm_cancel_token_t *  cancel,
			bm_oauth_tokens_t ** out_tokens,
			bm_error_t **        out_error
		);

	/** Signals an active loopback wait to abort promptly. */
BURNMAIL_API void BURNMAIL_CALL bm_oauth_loopback_cancel(bm_oauth_loopback_t *loopback);

	/** Closes sockets and frees a loopback session handle. */
BURNMAIL_API void BURNMAIL_CALL bm_oauth_loopback_free(bm_oauth_loopback_t *loopback);

	/**
	 * Resolves configured OAuth2 public client_id (and optional tenant) for a provider:
	 *   1. Env BURNMAIL_OUTLOOK_CLIENT_ID / BURNMAIL_OUTLOOK_TENANT (or BURNMAIL_GMAIL_CLIENT_ID)
	 *   2. User config %APPDATA%/BurnMail/oauth.json (~/.config/burnmail/oauth.json)
	 *   3. Bundled ./Tools/oauth.json or <exe_dir>/oauth.json
	 * Caller frees returned strings via bm_string_free().
	 */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_resolve_client_id(
			bm_oauth_provider_t provider,
			char **             out_client_id,
			char **             out_tenant,
			bm_error_t **       out_error
		);

	/** Saves a public OAuth2 client_id (and optional tenant) to user oauth.json so all UIs share it. */
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_save_client_id(
			bm_oauth_provider_t provider,
			const char *        client_id,
			const char *        tenant,
			bm_error_t **       out_error
		);

BURNMAIL_API void BURNMAIL_CALL bm_oauth_auth_request_free(bm_oauth_auth_request_t *req);

BURNMAIL_API void BURNMAIL_CALL bm_oauth_tokens_free(bm_oauth_tokens_t *tokens);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_OAUTH_H */
