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
	} bm_oauth_tokens_t;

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

BURNMAIL_API void BURNMAIL_CALL bm_oauth_auth_request_free(bm_oauth_auth_request_t *req);

BURNMAIL_API void BURNMAIL_CALL bm_oauth_tokens_free(bm_oauth_tokens_t *tokens);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_OAUTH_H */
