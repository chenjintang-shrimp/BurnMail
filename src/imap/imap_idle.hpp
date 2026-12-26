#pragma once

#include "burnmail/mail.h"
#include "core/account.hpp"
#include "core/cancel_token.hpp"
#include "core/curl_session.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace bm
{
	enum class IdleSessionOutcome
	{
		Cancelled,     // Caller cancelled via bm_cancel_token_t
		Unsupported,   // Server does not advertise RFC 2177 IDLE capability
		TokenExpiring, // OAuth2 access token approaching expiry; refresh & reconnect
		AuthFailed,    // LOGIN / AUTHENTICATE XOAUTH2 rejected
		Disconnected   // Network error, server BYE, or protocol timeout
	};

	struct IdleWatchState
	{
		bool     initialized       = false;
		uint64_t last_uid_validity = 0;
		uint64_t last_uid_next     = 0;
		uint32_t last_exists       = 0;
	};

	struct IdleSessionOptions
	{
		// RFC 2177 recommends <= 29 min; 10 min keeps NAT/Outlook/Gmail connections alive
		int32_t idle_refresh_sec  = 600;
		int32_t command_timeout_ms = 15000;
	};

	/**
	 * Runs a single persistent RFC 2177 IMAP IDLE session for one account & folder.
	 * Connects via libcurl CONNECT_ONLY (inheriting system proxy, HTTP CONNECT / SOCKS5,
	 * TLS 1.3 + native OS CA store) with OpenSSL STARTTLS upgrade support for port 143.
	 * Invokes `on_event` immediately when unsolicited EXISTS / RECENT / EXPUNGE / FETCH
	 * notifications arrive from the server.
	 */
	IdleSessionOutcome imap_idle_run_session(
			const AccountData &                             acc,
			std::string_view                                folder_id,
			const CurlCommonOptions &                       curl_opts,
			bm_cancel_token_t *                             cancel,
			IdleWatchState &                                state,
			const std::function<void(bm_watch_event_kind_t)> &on_event,
			const IdleSessionOptions &                      opts = {}
		);
} // namespace bm
