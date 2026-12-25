#pragma once

#include "burnmail/types.h"

#include <atomic>

struct bm_cancel_token
{
	std::atomic<bool> cancelled{false};
};

namespace bm
{
	inline bool is_cancelled(const bm_cancel_token_t *token) noexcept
	{
		return token != nullptr && token->cancelled.load(std::memory_order_acquire);
	}
} // namespace bm
