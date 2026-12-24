#ifndef BURNMAIL_TYPES_H
#define BURNMAIL_TYPES_H

#include "burnmail/export.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
	#endif

	/* Opaque handles */
	typedef struct bm_client       bm_client_t;
	typedef struct bm_cancel_token bm_cancel_token_t;
	typedef struct bm_watch_handle bm_watch_handle_t;

	typedef enum bm_provider_kind
	{
		BM_PROVIDER_IMAP_SMTP = 0,
		BM_PROVIDER_GMAIL     = 1,
		BM_PROVIDER_OUTLOOK   = 2,
		BM_PROVIDER_JMAP      = 3 /* Reserved for future JMAP backend */
	} bm_provider_kind_t;

	typedef enum bm_security_mode
	{
		BM_SECURITY_IMPLICIT_TLS = 0, /* e.g. IMAPS 993 / SMTPS 465 */
		BM_SECURITY_STARTTLS     = 1, /* e.g. IMAP 143 / SMTP 587 */
		BM_SECURITY_NONE         = 2  /* Plaintext (local/dev only) */
	} bm_security_mode_t;

	typedef enum bm_auth_kind
	{
		BM_AUTH_PASSWORD       = 0,
		BM_AUTH_OAUTH2_XOAUTH2 = 1
	} bm_auth_kind_t;

	typedef struct bm_address
	{
		const char *display_name; /* Optional, UTF-8 */
		const char *email;        /* Required, UTF-8 */
	} bm_address_t;

	typedef struct bm_endpoint
	{
		const char *       host;
		uint16_t           port;
		bm_security_mode_t security;
	} bm_endpoint_t;

	/* Cooperative cancellation token (thread-safe) */
BURNMAIL_API bm_cancel_token_t * BURNMAIL_CALL bm_cancel_token_create(void);

BURNMAIL_API void BURNMAIL_CALL bm_cancel_token_cancel(bm_cancel_token_t *token);

BURNMAIL_API bool BURNMAIL_CALL bm_cancel_token_is_cancelled(
		const bm_cancel_token_t *token);

BURNMAIL_API void BURNMAIL_CALL bm_cancel_token_destroy(bm_cancel_token_t *token);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_TYPES_H */
