#pragma once

#include "burnmail/oauth.h"
#include "core/curl_session.hpp"
#include "core/error_util.hpp"

#include <cstdint>
#include <string>

namespace bm
{
	struct OAuthConfigData
	{
		bm_oauth_provider_t provider = BM_OAUTH_CUSTOM;
		std::string         client_id;
		std::string         client_secret;
		std::string         redirect_uri;
		std::string         scopes;
		std::string         tenant;
		std::string         auth_endpoint;
		std::string         token_endpoint;
		std::string         ca_bundle_path;
		ProxySettings       proxy;

		static Result<OAuthConfigData> from_c(const bm_oauth_config_t *cfg);
	};

	struct OAuthAuthRequestData
	{
		std::string authorize_url;
		std::string state;
		std::string code_verifier;
	};

	struct OAuthTokensData
	{
		std::string access_token;
		std::string refresh_token;
		std::string scope;
		std::string token_type;
		int64_t     expires_at_ms = 0;
		std::string account_email;
		std::string account_name;
	};

	Result<OAuthAuthRequestData> oauth_build_auth_request(const OAuthConfigData &cfg);

	Result<OAuthTokensData> oauth_exchange_code(
			const OAuthConfigData &cfg,
			std::string_view       authorization_code,
			std::string_view       code_verifier,
			bm_cancel_token_t *    cancel
		);

	Result<OAuthTokensData> oauth_refresh_token(
			const OAuthConfigData &cfg,
			std::string_view       refresh_token,
			bm_cancel_token_t *    cancel
		);

	bm_oauth_tokens_t *to_c_oauth_tokens(const OAuthTokensData &data);
} // namespace bm
