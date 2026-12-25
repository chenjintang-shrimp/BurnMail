#include "oauth/oauth.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <chrono>
#include <new>
#include <vector>

namespace bm
{
	namespace
	{
		using json = nlohmann::json;

		int64_t now_utc_ms()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(
				system_clock::now().time_since_epoch()).count();
		}

		std::string base64url_encode(const uint8_t *data, size_t len)
		{
			static constexpr char kAlphabet[] =
					"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
			std::string out;
			out.reserve(((len + 2) / 3) * 4);
			size_t i = 0;
			while (i + 3 <= len)
			{
				uint32_t v = (static_cast<uint32_t>(data[i]) << 16)
						| (static_cast<uint32_t>(data[i + 1]) << 8)
						| static_cast<uint32_t>(data[i + 2]);
				out.push_back(kAlphabet[(v >> 18) & 0x3F]);
				out.push_back(kAlphabet[(v >> 12) & 0x3F]);
				out.push_back(kAlphabet[(v >> 6) & 0x3F]);
				out.push_back(kAlphabet[v & 0x3F]);
				i += 3;
			}
			if (i < len)
			{
				uint32_t v = static_cast<uint32_t>(data[i]) << 16;
				if (i + 1 < len)
				{
					v |= static_cast<uint32_t>(data[i + 1]) << 8;
				}
				out.push_back(kAlphabet[(v >> 18) & 0x3F]);
				out.push_back(kAlphabet[(v >> 12) & 0x3F]);
				if (i + 1 < len)
				{
					out.push_back(kAlphabet[(v >> 6) & 0x3F]);
				}
			}
			return out;
		}

		Result<std::string> random_base64url(size_t num_bytes)
		{
			std::vector<uint8_t> buf(num_bytes);
			if (RAND_bytes(buf.data(), static_cast<int>(buf.size())) != 1)
			{
				return Error::make(BM_ERR_INTERNAL, "OpenSSL RAND_bytes failed");
			}
			return base64url_encode(buf.data(), buf.size());
		}

		Result<std::string> pkce_s256_challenge(std::string_view verifier)
		{
			uint8_t      hash[EVP_MAX_MD_SIZE]{};
			unsigned int hash_len = 0;
			if (EVP_Digest(
				verifier.data(),
				verifier.size(),
				hash,
				&hash_len,
				EVP_sha256(),
				nullptr) != 1)
			{
				return Error::make(BM_ERR_INTERNAL, "OpenSSL SHA-256 digest failed");
			}
			return base64url_encode(hash, hash_len);
		}

		struct ResolvedEndpoints
		{
			std::string auth_endpoint;
			std::string token_endpoint;
			std::string scopes;
		};

		Result<ResolvedEndpoints> resolve_endpoints(const OAuthConfigData &cfg)
		{
			ResolvedEndpoints ep;
			if (cfg.provider == BM_OAUTH_GMAIL)
			{
				ep.auth_endpoint = "https://accounts.google.com/o/oauth2/v2/auth";
				ep.token_endpoint = "https://oauth2.googleapis.com/token";
				ep.scopes = cfg.scopes.empty() ? "https://mail.google.com/" : cfg.scopes;
				return ep;
			}
			if (cfg.provider == BM_OAUTH_OUTLOOK)
			{
				std::string tenant = cfg.tenant.empty() ? "common" : cfg.tenant;
				ep.auth_endpoint   = "https://login.microsoftonline.com/" + tenant +
						"/oauth2/v2.0/authorize";
				ep.token_endpoint = "https://login.microsoftonline.com/" + tenant +
						"/oauth2/v2.0/token";
				ep.scopes = cfg.scopes.empty()
					            ? "offline_access https://outlook.office.com/IMAP.AccessAsUser.All https://outlook.office.com/SMTP.Send"
					            : cfg.scopes;
				return ep;
			}

			if (cfg.auth_endpoint.empty() || cfg.token_endpoint.empty())
			{
				return Error::make(
					BM_ERR_INVALID_ARG,
					"Custom OAuth provider requires auth_endpoint and token_endpoint");
			}
			ep.auth_endpoint  = cfg.auth_endpoint;
			ep.token_endpoint = cfg.token_endpoint;
			ep.scopes         = cfg.scopes;
			return ep;
		}

		Result<OAuthTokensData> parse_token_response(const HttpResponse &resp)
		{
			auto parsed = json::parse(resp.body, nullptr, false);
			if (parsed.is_discarded() || !parsed.is_object())
			{
				return Error::make(
						BM_ERR_PROTOCOL,
						"OAuth token endpoint returned invalid JSON (HTTP " +
						std::to_string(resp.status_code) + ")",
						static_cast<int32_t>(resp.status_code)
					);
			}

			if (resp.status_code < 200 || resp.status_code >= 300 || parsed.contains(
				"error"))
			{
				std::string err_code = parsed.value("error", "oauth_error");
				std::string err_desc = parsed.value("error_description", "");
				std::string msg      = err_desc.empty()
					                       ? err_code
					                       : (err_code + ": " + err_desc);
				bm_status_t st = (err_code == "invalid_grant")
					                 ? BM_ERR_TOKEN_EXPIRED
					                 : BM_ERR_AUTH_FAILED;
				return Error::make(
					st,
					std::move(msg),
					static_cast<int32_t>(resp.status_code));
			}

			OAuthTokensData tokens;
			tokens.access_token = parsed.value("access_token", "");
			if (tokens.access_token.empty())
			{
				return Error::make(
					BM_ERR_PROTOCOL,
					"OAuth response missing access_token",
					static_cast<int32_t>(resp.status_code));
			}
			tokens.refresh_token = parsed.value("refresh_token", "");
			tokens.scope         = parsed.value("scope", "");
			tokens.token_type    = parsed.value("token_type", "Bearer");
			int64_t expires_in   = parsed.value("expires_in", int64_t{3600});
			tokens.expires_at_ms = now_utc_ms() + expires_in * 1000;
			return tokens;
		}
	} // namespace

	Result<OAuthConfigData> OAuthConfigData::from_c(const bm_oauth_config_t *cfg)
	{
		if (!cfg)
		{
			return Error::make(BM_ERR_INVALID_ARG, "bm_oauth_config_t must not be NULL");
		}
		if (cfg->struct_size != sizeof(bm_oauth_config_t))
		{
			return Error::make(
				BM_ERR_INVALID_ARG,
				"Invalid bm_oauth_config_t.struct_size");
		}
		if (!cfg->client_id || cfg->client_id[0] == '\0')
		{
			return Error::make(BM_ERR_INVALID_ARG, "OAuth client_id is required");
		}

		OAuthConfigData out;
		out.provider  = cfg->provider;
		out.client_id = cfg->client_id;
		if (cfg->client_secret) out.client_secret = cfg->client_secret;
		if (cfg->redirect_uri) out.redirect_uri = cfg->redirect_uri;
		if (cfg->scopes) out.scopes = cfg->scopes;
		if (cfg->tenant) out.tenant = cfg->tenant;
		if (cfg->auth_endpoint) out.auth_endpoint = cfg->auth_endpoint;
		if (cfg->token_endpoint) out.token_endpoint = cfg->token_endpoint;
		if (cfg->ca_bundle_path) out.ca_bundle_path = cfg->ca_bundle_path;
		out.proxy = ProxySettings::from_c(cfg->proxy);
		return out;
	}

	Result<OAuthAuthRequestData> oauth_build_auth_request(const OAuthConfigData &cfg)
	{
		if (cfg.redirect_uri.empty())
		{
			return Error::make(BM_ERR_INVALID_ARG, "OAuth redirect_uri is required");
		}
		auto ep_res = resolve_endpoints(cfg);
		if (!ep_res) return ep_res.error();

		auto state_res = random_base64url(24);
		if (!state_res) return state_res.error();

		auto verifier_res = random_base64url(32);
		if (!verifier_res) return verifier_res.error();

		auto challenge_res = pkce_s256_challenge(verifier_res.value());
		if (!challenge_res) return challenge_res.error();

		std::string url = ep_res.value().auth_endpoint;
		url             += (url.find('?') == std::string::npos) ? "?" : "&";
		url             += "client_id=" + url_encode(cfg.client_id);
		url             += "&redirect_uri=" + url_encode(cfg.redirect_uri);
		url             += "&response_type=code";
		if (!ep_res.value().scopes.empty())
		{
			url += "&scope=" + url_encode(ep_res.value().scopes);
		}
		url += "&state=" + url_encode(state_res.value());
		url += "&code_challenge=" + url_encode(challenge_res.value());
		url += "&code_challenge_method=S256";

		if (cfg.provider == BM_OAUTH_GMAIL)
		{
			url += "&access_type=offline&prompt=consent";
		}
		else if (cfg.provider == BM_OAUTH_OUTLOOK)
		{
			url += "&response_mode=query&prompt=select_account";
		}

		OAuthAuthRequestData out;
		out.authorize_url = std::move(url);
		out.state         = std::move(state_res.value());
		out.code_verifier = std::move(verifier_res.value());
		return out;
	}

	Result<OAuthTokensData> oauth_exchange_code(
			const OAuthConfigData &cfg,
			std::string_view       authorization_code,
			std::string_view       code_verifier,
			bm_cancel_token_t *    cancel
		)
	{
		if (authorization_code.empty())
		{
			return Error::make(BM_ERR_INVALID_ARG, "authorization_code is required");
		}
		if (cfg.redirect_uri.empty())
		{
			return Error::make(BM_ERR_INVALID_ARG, "redirect_uri is required");
		}
		auto ep_res = resolve_endpoints(cfg);
		if (!ep_res) return ep_res.error();

		std::vector<std::pair<std::string, std::string> > fields = {
			{"grant_type", "authorization_code"},
			{"client_id", cfg.client_id},
			{"code", std::string(authorization_code)},
			{"redirect_uri", cfg.redirect_uri}
		};
		if (!code_verifier.empty())
		{
			fields.emplace_back("code_verifier", std::string(code_verifier));
		}
		if (!cfg.client_secret.empty())
		{
			fields.emplace_back("client_secret", cfg.client_secret);
		}

		CurlCommonOptions curl_opts;
		curl_opts.ca_bundle_path = cfg.ca_bundle_path;
		curl_opts.proxy          = cfg.proxy;

		auto resp = http_post_form(
			ep_res.value().token_endpoint,
			fields,
			curl_opts,
			cancel);
		if (!resp) return resp.error();
		return parse_token_response(resp.value());
	}

	Result<OAuthTokensData> oauth_refresh_token(
			const OAuthConfigData &cfg,
			std::string_view       refresh_token,
			bm_cancel_token_t *    cancel
		)
	{
		if (refresh_token.empty())
		{
			return Error::make(BM_ERR_INVALID_ARG, "refresh_token is required");
		}
		auto ep_res = resolve_endpoints(cfg);
		if (!ep_res) return ep_res.error();

		std::vector<std::pair<std::string, std::string> > fields = {
			{"grant_type", "refresh_token"},
			{"client_id", cfg.client_id},
			{"refresh_token", std::string(refresh_token)}
		};
		if (!cfg.client_secret.empty())
		{
			fields.emplace_back("client_secret", cfg.client_secret);
		}
		if (!ep_res.value().scopes.empty() && cfg.provider == BM_OAUTH_OUTLOOK)
		{
			fields.emplace_back("scope", ep_res.value().scopes);
		}

		CurlCommonOptions curl_opts;
		curl_opts.ca_bundle_path = cfg.ca_bundle_path;
		curl_opts.proxy          = cfg.proxy;

		auto resp = http_post_form(
			ep_res.value().token_endpoint,
			fields,
			curl_opts,
			cancel);
		if (!resp) return resp.error();
		return parse_token_response(resp.value());
	}

	bm_oauth_tokens_t *to_c_oauth_tokens(const OAuthTokensData &data)
	{
		auto *out = new(std::nothrow) bm_oauth_tokens_t{};
		if (!out) return nullptr;
		out->access_token  = dup_cstr(data.access_token);
		out->refresh_token = dup_cstr_optional(data.refresh_token);
		out->scope         = dup_cstr_optional(data.scope);
		out->token_type    = dup_cstr_optional(data.token_type);
		out->expires_at_ms = data.expires_at_ms;
		return out;
	}
} // namespace bm

extern "C"
{
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_build_auth_request(
			const bm_oauth_config_t * config,
			bm_oauth_auth_request_t **out_request,
			bm_error_t **             out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_request)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "out_request is NULL"));
		}
		*out_request = nullptr;

		auto cfg = bm::OAuthConfigData::from_c(config);
		if (!cfg) return bm::set_out_error(out_error, cfg.error());

		auto res = bm::oauth_build_auth_request(cfg.value());
		if (!res) return bm::set_out_error(out_error, res.error());

		auto *req = new(std::nothrow) bm_oauth_auth_request_t{};
		if (!req)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
		}
		req->authorize_url = bm::dup_cstr(res.value().authorize_url);
		req->state         = bm::dup_cstr(res.value().state);
		req->code_verifier = bm::dup_cstr(res.value().code_verifier);
		*out_request       = req;
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_exchange_code(
			const bm_oauth_config_t *config,
			const char *             authorization_code,
			const char *             code_verifier,
			bm_cancel_token_t *      cancel,
			bm_oauth_tokens_t **     out_tokens,
			bm_error_t **            out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_tokens)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "out_tokens is NULL"));
		}
		*out_tokens = nullptr;

		auto cfg = bm::OAuthConfigData::from_c(config);
		if (!cfg) return bm::set_out_error(out_error, cfg.error());

		auto res = bm::oauth_exchange_code(
				cfg.value(),
				authorization_code ? authorization_code : "",
				code_verifier ? code_verifier : "",
				cancel
			);
		if (!res) return bm::set_out_error(out_error, res.error());

		*out_tokens = bm::to_c_oauth_tokens(res.value());
		if (!*out_tokens)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
		}
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_refresh_token(
			const bm_oauth_config_t *config,
			const char *             refresh_token,
			bm_cancel_token_t *      cancel,
			bm_oauth_tokens_t **     out_tokens,
			bm_error_t **            out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_tokens)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "out_tokens is NULL"));
		}
		*out_tokens = nullptr;

		auto cfg = bm::OAuthConfigData::from_c(config);
		if (!cfg) return bm::set_out_error(out_error, cfg.error());

		auto res = bm::oauth_refresh_token(
			cfg.value(),
			refresh_token ? refresh_token : "",
			cancel);
		if (!res) return bm::set_out_error(out_error, res.error());

		*out_tokens = bm::to_c_oauth_tokens(res.value());
		if (!*out_tokens)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
		}
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_oauth_auth_request_free(bm_oauth_auth_request_t *req)
	{
		if (!req) return;
		delete[] req->authorize_url;
		delete[] req->state;
		delete[] req->code_verifier;
		delete req;
	}

BURNMAIL_API void BURNMAIL_CALL bm_oauth_tokens_free(bm_oauth_tokens_t *tokens)
	{
		if (!tokens) return;
		delete[] tokens->access_token;
		delete[] tokens->refresh_token;
		delete[] tokens->scope;
		delete[] tokens->token_type;
		delete tokens;
	}
} // extern "C"
