#include "core/cancel_token.hpp"

#include <new>

extern "C"
{
	BURNMAIL_API bm_cancel_token_t * BURNMAIL_CALL bm_cancel_token_create(void)
	{
		return new(std::nothrow) bm_cancel_token{};
	}

	BURNMAIL_API void BURNMAIL_CALL bm_cancel_token_cancel(bm_cancel_token_t *token)
	{
		if (token)
		{
			token->cancelled.store(true, std::memory_order_release);
		}
	}

	BURNMAIL_API bool BURNMAIL_CALL bm_cancel_token_is_cancelled(
		const bm_cancel_token_t *token)
	{
		return bm::is_cancelled(token);
	}

	BURNMAIL_API void BURNMAIL_CALL bm_cancel_token_destroy(bm_cancel_token_t *token)
	{
		delete token;
	}
} // extern "C"
