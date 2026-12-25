#pragma once

#include "burnmail/mail.h"
#include "core/account.hpp"
#include "core/curl_session.hpp"
#include "core/error_util.hpp"

namespace bm
{
	Result<void> smtp_test_connection(
			const AccountData &      acc,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);

	Result<void> smtp_send_message(
			const AccountData &      acc,
			const bm_draft_t &       draft,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);
} // namespace bm
