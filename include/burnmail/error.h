#ifndef BURNMAIL_ERROR_H
#define BURNMAIL_ERROR_H

#include "burnmail/export.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
	#endif

	typedef enum bm_status
	{
		BM_OK                 = 0,
		BM_ERR_INVALID_ARG    = 1,
		BM_ERR_OUT_OF_MEMORY  = 2,
		BM_ERR_CANCELLED      = 3,
		BM_ERR_NETWORK        = 4,
		BM_ERR_TLS            = 5,
		BM_ERR_TIMEOUT        = 6,
		BM_ERR_AUTH_FAILED    = 7,
		BM_ERR_TOKEN_EXPIRED  = 8,
		BM_ERR_PROTOCOL       = 9,
		BM_ERR_STORAGE        = 10,
		BM_ERR_NOT_FOUND      = 11,
		BM_ERR_ALREADY_EXISTS = 12,
		BM_ERR_UNSUPPORTED    = 13,
		BM_ERR_INTERNAL       = 14
	} bm_status_t;

	typedef struct bm_error
	{
		bm_status_t code;
		int32_t detail_code; /* Underlying HTTP / CURL / SQLite / OS error code, or 0. */
		const char *message; /* UTF-8 diagnostic message, owned by bm_error_t. */
	} bm_error_t;

	BURNMAIL_API void BURNMAIL_CALL bm_error_free(bm_error_t *err);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_ERROR_H */
