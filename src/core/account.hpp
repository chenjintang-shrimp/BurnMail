#pragma once

#include "burnmail/client.h"
#include "core/curl_session.hpp"
#include "oauth/oauth.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace bm
{
	struct EndpointData
	{
		std::string        host;
		uint16_t           port     = 0;
		bm_security_mode_t security = BM_SECURITY_IMPLICIT_TLS;
	};

	struct AccountData
	{
		std::string        account_id;
		std::string        email;
		std::string        display_name;
		bm_provider_kind_t provider  = BM_PROVIDER_IMAP_SMTP;
		bm_auth_kind_t     auth_kind = BM_AUTH_PASSWORD;

		EndpointData imap;
		EndpointData smtp;

		std::string                    username;
		std::string                    password;
		std::string                    access_token;
		std::string                    refresh_token;
		int64_t                        token_expires_at_ms = 0;
		std::optional<OAuthConfigData> oauth;

		[[nodiscard]] const std::string &effective_username() const noexcept
		{
			return username.empty() ? email : username;
		}

		void apply_provider_defaults()
		{
			if (provider == BM_PROVIDER_GMAIL)
			{
				if (imap.host.empty())
				{
					imap.host     = "imap.gmail.com";
					imap.port     = 993;
					imap.security = BM_SECURITY_IMPLICIT_TLS;
				}
				if (smtp.host.empty())
				{
					smtp.host     = "smtp.gmail.com";
					smtp.port     = 465;
					smtp.security = BM_SECURITY_IMPLICIT_TLS;
				}
			}
			else if (provider == BM_PROVIDER_OUTLOOK)
			{
				if (imap.host.empty())
				{
					imap.host     = "outlook.office365.com";
					imap.port     = 993;
					imap.security = BM_SECURITY_IMPLICIT_TLS;
				}
				if (smtp.host.empty())
				{
					smtp.host     = "smtp.office365.com";
					smtp.port     = 587;
					smtp.security = BM_SECURITY_STARTTLS;
				}
			}
			if (imap.port == 0)
			{
				imap.port = (imap.security == BM_SECURITY_IMPLICIT_TLS) ? 993 : 143;
			}
			if (smtp.port == 0)
			{
				smtp.port = (smtp.security == BM_SECURITY_IMPLICIT_TLS) ? 465 : 587;
			}
		}
	};

	inline void apply_mail_auth(
		CURL *             curl,
		const AccountData &acc,
		bm_security_mode_t security)
	{
		if (security == BM_SECURITY_STARTTLS)
		{
			curl_easy_setopt(curl, CURLOPT_USE_SSL, static_cast<long>(CURLUSESSL_ALL));
		}
		curl_easy_setopt(curl, CURLOPT_USERNAME, acc.effective_username().c_str());
		if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2)
		{
			curl_easy_setopt(curl, CURLOPT_XOAUTH2_BEARER, acc.access_token.c_str());
			curl_easy_setopt(curl, CURLOPT_LOGIN_OPTIONS, "AUTH=XOAUTH2");
		}
		else
		{
			curl_easy_setopt(curl, CURLOPT_PASSWORD, acc.password.c_str());
		}
	}
} // namespace bm
