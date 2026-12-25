#include "oauth/oauth.hpp"
#include "core/cancel_token.hpp"

#include <nlohmann/json.hpp>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <new>
#include <unordered_map>
#include <vector>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <windows.h>
#else
#  include <arpa/inet.h>
#  include <netinet/in.h>
#  include <sys/select.h>
#  include <sys/socket.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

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

		std::string base64url_decode(std::string_view in)
		{
			auto val = [](unsigned char c) -> int
			{
				if (c >= 'A' && c <= 'Z') return c - 'A';
				if (c >= 'a' && c <= 'z') return c - 'a' + 26;
				if (c >= '0' && c <= '9') return c - '0' + 52;
				if (c == '-' || c == '+') return 62;
				if (c == '_' || c == '/') return 63;
				return -1;
			};
			std::string out;
			out.reserve((in.size() * 3) / 4);
			int acc = 0;
			int bits = -8;
			for (unsigned char c : in)
			{
				if (c == '=') break;
				int v = val(c);
				if (v < 0) continue;
				acc = (acc << 6) | v;
				bits += 6;
				if (bits >= 0)
				{
					out.push_back(static_cast<char>((acc >> bits) & 0xFF));
					bits -= 8;
				}
			}
			return out;
		}

		void extract_identity_from_jwt(std::string_view jwt, std::string &out_email, std::string &out_name)
		{
			size_t dot1 = jwt.find('.');
			if (dot1 == std::string_view::npos) return;
			size_t dot2 = jwt.find('.', dot1 + 1);
			if (dot2 == std::string_view::npos) return;
			std::string payload = base64url_decode(jwt.substr(dot1 + 1, dot2 - dot1 - 1));
			auto parsed = json::parse(payload, nullptr, false);
			if (parsed.is_discarded() || !parsed.is_object()) return;

			if (out_email.empty())
			{
				for (const char *k : {"preferred_username", "email", "upn", "unique_name"})
				{
					if (parsed.contains(k) && parsed[k].is_string())
					{
						std::string v = parsed[k].get<std::string>();
						if (v.find('@') != std::string::npos)
						{
							out_email = std::move(v);
							break;
						}
					}
				}
			}
			if (out_name.empty() && parsed.contains("name") && parsed["name"].is_string())
			{
				out_name = parsed["name"].get<std::string>();
			}
		}

		std::string url_decode(std::string_view s)
		{
			auto hex = [](char c) -> int
			{
				if (c >= '0' && c <= '9') return c - '0';
				if (c >= 'a' && c <= 'f') return c - 'a' + 10;
				if (c >= 'A' && c <= 'F') return c - 'A' + 10;
				return -1;
			};
			std::string out;
			out.reserve(s.size());
			for (size_t i = 0; i < s.size(); ++i)
			{
				if (s[i] == '+') out.push_back(' ');
				else if (s[i] == '%' && i + 2 < s.size())
				{
					int hi = hex(s[i + 1]);
					int lo = hex(s[i + 2]);
					if (hi >= 0 && lo >= 0)
					{
						out.push_back(static_cast<char>((hi << 4) | lo));
						i += 2;
					}
					else out.push_back(s[i]);
				}
				else out.push_back(s[i]);
			}
			return out;
		}

		std::unordered_map<std::string, std::string> parse_query_params(std::string_view q)
		{
			std::unordered_map<std::string, std::string> params;
			size_t pos = 0;
			while (pos <= q.size())
			{
				size_t amp = q.find('&', pos);
				std::string_view pair = (amp == std::string_view::npos) ? q.substr(pos) : q.substr(pos, amp - pos);
				if (!pair.empty())
				{
					size_t eq = pair.find('=');
					if (eq != std::string_view::npos)
					{
						params[url_decode(pair.substr(0, eq))] = url_decode(pair.substr(eq + 1));
					}
					else
					{
						params[url_decode(pair)] = "";
					}
				}
				if (amp == std::string_view::npos) break;
				pos = amp + 1;
			}
			return params;
		}

		namespace fs = std::filesystem;

		fs::path oauth_user_config_path()
		{
#if defined(_WIN32)
			const char *appdata = std::getenv("APPDATA");
			if (appdata && appdata[0]) return fs::path(appdata) / "BurnMail" / "oauth.json";
			return {};
#else
			const char *xdg = std::getenv("XDG_CONFIG_HOME");
			if (xdg && xdg[0]) return fs::path(xdg) / "burnmail" / "oauth.json";
			const char *home = std::getenv("HOME");
			if (home && home[0]) return fs::path(home) / ".config" / "burnmail" / "oauth.json";
			return {};
#endif
		}

		fs::path oauth_exe_dir()
		{
#if defined(_WIN32)
			wchar_t buf[MAX_PATH * 4]{};
			DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
			if (n > 0 && n < std::size(buf)) return fs::path(std::wstring(buf, n)).parent_path();
			return {};
#else
			char buf[4096]{};
			ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
			if (n > 0) { buf[n] = '\0'; return fs::path(buf).parent_path(); }
			return {};
#endif
		}

		const char *provider_json_key(bm_oauth_provider_t provider)
		{
			switch (provider)
			{
				case BM_OAUTH_OUTLOOK: return "outlook";
				case BM_OAUTH_GMAIL:   return "gmail";
				default:               return "custom";
			}
		}

		std::string build_loopback_redirect_uri(const std::string &requested_uri, uint16_t bound_port)
		{
			std::string port_s = std::to_string(bound_port);
			if (requested_uri.empty())
			{
				return "http://localhost:" + port_s;
			}
			// Preserve host (localhost or 127.0.0.1) and path while injecting the actual bound port
			std::string scheme = "http://";
			std::string rest   = requested_uri;
			if (rest.rfind("http://", 0) == 0) rest = rest.substr(7);
			else if (rest.rfind("https://", 0) == 0) rest = rest.substr(8);

			size_t slash = rest.find('/');
			std::string hostport = (slash == std::string::npos) ? rest : rest.substr(0, slash);
			std::string path     = (slash == std::string::npos) ? ""   : rest.substr(slash);
			size_t colon = hostport.find(':');
			std::string host = (colon == std::string::npos) ? hostport : hostport.substr(0, colon);
			if (host.empty()) host = "localhost";
			return scheme + host + ":" + port_s + path;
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
				std::string tenant = cfg.tenant.empty() ? "consumers" : cfg.tenant;
				ep.auth_endpoint   = "https://login.microsoftonline.com/" + tenant +
						"/oauth2/v2.0/authorize";
				ep.token_endpoint = "https://login.microsoftonline.com/" + tenant +
						"/oauth2/v2.0/token";
				ep.scopes = cfg.scopes.empty()
					            ? "openid email profile offline_access https://outlook.office.com/IMAP.AccessAsUser.All https://outlook.office.com/SMTP.Send"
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
			if (parsed.contains("id_token") && parsed["id_token"].is_string())
			{
				extract_identity_from_jwt(parsed["id_token"].get<std::string>(), tokens.account_email, tokens.account_name);
			}
			if (tokens.account_email.empty())
			{
				extract_identity_from_jwt(tokens.access_token, tokens.account_email, tokens.account_name);
			}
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
		out->account_email = dup_cstr_optional(data.account_email);
		out->account_name  = dup_cstr_optional(data.account_name);
		return out;
	}
} // namespace bm

struct bm_oauth_loopback
{
#if defined(_WIN32)
	SOCKET            listen_sock = INVALID_SOCKET;
	bool              wsa_inited  = false;
#else
	int               listen_sock = -1;
#endif
	uint16_t          port = 0;
	bm::OAuthConfigData cfg;
	std::string       expected_state;
	std::string       code_verifier;
	std::atomic<bool> cancelled{false};

	void close_socket()
	{
#if defined(_WIN32)
		if (listen_sock != INVALID_SOCKET)
		{
			closesocket(listen_sock);
			listen_sock = INVALID_SOCKET;
		}
		if (wsa_inited)
		{
			WSACleanup();
			wsa_inited = false;
		}
#else
		if (listen_sock >= 0)
		{
			::close(listen_sock);
			listen_sock = -1;
		}
#endif
	}

	~bm_oauth_loopback()
	{
		close_socket();
	}
};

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

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_loopback_start(
			const bm_oauth_config_t *config,
			uint16_t                 preferred_port,
			bm_oauth_loopback_t **   out_loopback,
			char **                  out_authorize_url,
			bm_error_t **            out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_loopback || !out_authorize_url)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "out_loopback and out_authorize_url are required"));
		}
		*out_loopback = nullptr;
		*out_authorize_url = nullptr;

		auto cfg_res = bm::OAuthConfigData::from_c(config);
		if (!cfg_res) return bm::set_out_error(out_error, cfg_res.error());

		auto *lb = new(std::nothrow) bm_oauth_loopback{};
		if (!lb) return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));

#if defined(_WIN32)
		WSADATA wsa{};
		if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
		{
			delete lb;
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "WSAStartup failed"));
		}
		lb->wsa_inited = true;
		lb->listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (lb->listen_sock == INVALID_SOCKET)
		{
			delete lb;
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "Failed to create loopback socket"));
		}
#else
		lb->listen_sock = ::socket(AF_INET, SOCK_STREAM, 0);
		if (lb->listen_sock < 0)
		{
			delete lb;
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "Failed to create loopback socket"));
		}
#endif
		int opt = 1;
		setsockopt(lb->listen_sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&opt), sizeof(opt));

		sockaddr_in addr{};
		addr.sin_family      = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port        = htons(preferred_port);

		if (bind(lb->listen_sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
		{
			if (preferred_port != 0)
			{
				// Fallback to ephemeral port if preferred_port is busy
				addr.sin_port = 0;
				if (bind(lb->listen_sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
				{
					delete lb;
					return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "Failed to bind loopback OAuth callback port"));
				}
			}
			else
			{
				delete lb;
				return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "Failed to bind loopback OAuth callback port"));
			}
		}

		if (listen(lb->listen_sock, 4) != 0)
		{
			delete lb;
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "Failed to listen on loopback OAuth socket"));
		}

		sockaddr_in bound{};
#if defined(_WIN32)
		int blen = sizeof(bound);
#else
		socklen_t blen = sizeof(bound);
#endif
		if (getsockname(lb->listen_sock, reinterpret_cast<sockaddr *>(&bound), &blen) != 0)
		{
			delete lb;
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NETWORK, "Failed to query bound loopback port"));
		}
		lb->port = ntohs(bound.sin_port);

		lb->cfg = cfg_res.value();
		lb->cfg.redirect_uri = bm::build_loopback_redirect_uri(lb->cfg.redirect_uri, lb->port);

		auto req_res = bm::oauth_build_auth_request(lb->cfg);
		if (!req_res)
		{
			delete lb;
			return bm::set_out_error(out_error, req_res.error());
		}

		lb->expected_state = req_res.value().state;
		lb->code_verifier  = req_res.value().code_verifier;

		*out_authorize_url = bm::dup_cstr(req_res.value().authorize_url);
		*out_loopback      = lb;
		return BM_OK;
	}

BURNMAIL_API uint16_t BURNMAIL_CALL bm_oauth_loopback_port(const bm_oauth_loopback_t *loopback)
	{
		return loopback ? loopback->port : 0;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_loopback_finish(
			bm_oauth_loopback_t *loopback,
			uint32_t             timeout_ms,
			bm_cancel_token_t *  cancel,
			bm_oauth_tokens_t ** out_tokens,
			bm_error_t **        out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!loopback || !out_tokens)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "loopback and out_tokens are required"));
		}
		*out_tokens = nullptr;

		auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms > 0 ? timeout_ms : 180000u);
		std::string auth_code;
		std::string oauth_err;

		auto send_http_html = [](
#if defined(_WIN32)
			SOCKET client_sock,
#else
			int client_sock,
#endif
			int status,
			const char *status_text,
			const std::string &body_html
		)
		{
			std::string resp =
				"HTTP/1.1 " + std::to_string(status) + " " + status_text + "\r\n"
				"Content-Type: text/html; charset=utf-8\r\n"
				"Connection: close\r\n"
				"Content-Length: " + std::to_string(body_html.size()) + "\r\n\r\n" + body_html;
			send(client_sock, resp.data(), static_cast<int>(resp.size()), 0);
		};

		while (true)
		{
			if (loopback->cancelled.load(std::memory_order_acquire) || bm::is_cancelled(cancel))
			{
				loopback->close_socket();
				return bm::set_out_error(out_error, bm::Error::make(BM_ERR_CANCELLED, "OAuth sign-in cancelled"));
			}
			if (std::chrono::steady_clock::now() >= deadline)
			{
				loopback->close_socket();
				return bm::set_out_error(out_error, bm::Error::make(BM_ERR_TIMEOUT, "Timed out waiting for browser OAuth callback"));
			}

			fd_set rfds;
			FD_ZERO(&rfds);
			FD_SET(loopback->listen_sock, &rfds);
			timeval tv{};
			tv.tv_sec  = 0;
			tv.tv_usec = 100000; // 100 ms poll slice

#if defined(_WIN32)
			int sel = select(0, &rfds, nullptr, nullptr, &tv);
#else
			int sel = ::select(loopback->listen_sock + 1, &rfds, nullptr, nullptr, &tv);
#endif
			if (sel <= 0) continue;

#if defined(_WIN32)
			SOCKET cs = accept(loopback->listen_sock, nullptr, nullptr);
			if (cs == INVALID_SOCKET) continue;
#else
			int cs = ::accept(loopback->listen_sock, nullptr, nullptr);
			if (cs < 0) continue;
#endif
			char buf[8192]{};
			int n = recv(cs, buf, static_cast<int>(sizeof(buf) - 1), 0);
			std::string req_str(n > 0 ? buf : "", n > 0 ? static_cast<size_t>(n) : 0);

			// Parse request target from "GET /path?query HTTP/1.1"
			std::string target;
			size_t sp1 = req_str.find(' ');
			if (sp1 != std::string::npos)
			{
				size_t sp2 = req_str.find(' ', sp1 + 1);
				if (sp2 != std::string::npos) target = req_str.substr(sp1 + 1, sp2 - sp1 - 1);
			}

			if (target == "/favicon.ico")
			{
				send_http_html(cs, 404, "Not Found", "");
#if defined(_WIN32)
				closesocket(cs);
#else
				::close(cs);
#endif
				continue;
			}

			size_t qpos = target.find('?');
			auto params = (qpos != std::string::npos)
				? bm::parse_query_params(std::string_view(target).substr(qpos + 1))
				: std::unordered_map<std::string, std::string>{};

			auto it_err = params.find("error");
			auto it_code = params.find("code");
			auto it_state = params.find("state");

			if (it_err != params.end() && !it_err->second.empty())
			{
				oauth_err = it_err->second;
				if (auto it_desc = params.find("error_description"); it_desc != params.end() && !it_desc->second.empty())
				{
					oauth_err += ": " + it_desc->second;
				}
				send_http_html(cs, 400, "Bad Request",
					"<!DOCTYPE html><html><body style='font-family:Segoe UI,sans-serif;text-align:center;padding:48px;color:#1f2328'>"
					"<h2>BurnMail Sign-In Failed</h2><p>You can close this tab and return to BurnMail.</p></body></html>");
			}
			else if (it_code == params.end() || it_code->second.empty())
			{
				oauth_err = "OAuth callback missing authorization code";
				send_http_html(cs, 400, "Bad Request",
					"<!DOCTYPE html><html><body style='font-family:Segoe UI,sans-serif;text-align:center;padding:48px;color:#1f2328'>"
					"<h2>Invalid Callback</h2><p>Missing authorization code.</p></body></html>");
			}
			else if (it_state == params.end() || it_state->second != loopback->expected_state)
			{
				oauth_err = "OAuth state mismatch (CSRF verification failed)";
				send_http_html(cs, 400, "Bad Request",
					"<!DOCTYPE html><html><body style='font-family:Segoe UI,sans-serif;text-align:center;padding:48px;color:#1f2328'>"
					"<h2>Security Check Failed</h2><p>State parameter mismatch.</p></body></html>");
			}
			else
			{
				auth_code = it_code->second;
				send_http_html(cs, 200, "OK",
					"<!DOCTYPE html><html><body style='font-family:Segoe UI,sans-serif;text-align:center;padding:56px;background:#f8fafc;color:#1f2328'>"
					"<div style='max-width:420px;margin:0 auto;padding:28px;background:#fff;border:1px solid #d0d7de;border-radius:10px'>"
					"<h2 style='margin:0 0 10px;color:#0078d4'>Signed in to BurnMail</h2>"
					"<p style='margin:0;color:#57606a'>Authorization succeeded. You can close this tab and return to BurnMail.</p>"
					"</div></body></html>");
			}

#if defined(_WIN32)
			closesocket(cs);
#else
			::close(cs);
#endif
			break;
		}

		loopback->close_socket();

		if (!oauth_err.empty())
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_AUTH_FAILED, oauth_err));
		}

		auto tok_res = bm::oauth_exchange_code(loopback->cfg, auth_code, loopback->code_verifier, cancel);
		if (!tok_res)
		{
			return bm::set_out_error(out_error, tok_res.error());
		}

		*out_tokens = bm::to_c_oauth_tokens(tok_res.value());
		if (!*out_tokens)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
		}
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_oauth_loopback_cancel(bm_oauth_loopback_t *loopback)
	{
		if (loopback) loopback->cancelled.store(true, std::memory_order_release);
	}

BURNMAIL_API void BURNMAIL_CALL bm_oauth_loopback_free(bm_oauth_loopback_t *loopback)
	{
		delete loopback;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_resolve_client_id(
			bm_oauth_provider_t provider,
			char **             out_client_id,
			char **             out_tenant,
			bm_error_t **       out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_client_id)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "out_client_id is required"));
		}
		*out_client_id = nullptr;
		if (out_tenant) *out_tenant = nullptr;

		std::string found_id;
		std::string found_tenant = (provider == BM_OAUTH_OUTLOOK) ? "consumers" : "";

		// 1. Environment variables
		if (provider == BM_OAUTH_OUTLOOK)
		{
			if (const char *v = std::getenv("BURNMAIL_OUTLOOK_CLIENT_ID"); v && v[0]) found_id = v;
			if (const char *t = std::getenv("BURNMAIL_OUTLOOK_TENANT"); t && t[0]) found_tenant = t;
		}
		else if (provider == BM_OAUTH_GMAIL)
		{
			if (const char *v = std::getenv("BURNMAIL_GMAIL_CLIENT_ID"); v && v[0]) found_id = v;
		}

		// 2. oauth.json (user config, ./Tools/oauth.json, <exe_dir>/oauth.json)
		if (found_id.empty())
		{
			namespace fs = std::filesystem;
			std::error_code ec;
			std::vector<fs::path> candidates;
			if (auto uc = bm::oauth_user_config_path(); !uc.empty()) candidates.push_back(uc);
			if (auto cwd = fs::current_path(ec); !cwd.empty())
			{
				candidates.push_back(cwd / "Tools" / "oauth.json");
				candidates.push_back(cwd / "tools" / "oauth.json");
				candidates.push_back(cwd / "oauth.json");
			}
			if (auto ed = bm::oauth_exe_dir(); !ed.empty())
			{
				candidates.push_back(ed / "Tools" / "oauth.json");
				candidates.push_back(ed / "oauth.json");
			}

			const char *pkey = bm::provider_json_key(provider);
			for (const auto &p : candidates)
			{
				if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) continue;
				std::ifstream ifs(p);
				if (!ifs.is_open()) continue;
				try
				{
					nlohmann::json j;
					ifs >> j;
					if (j.is_object() && j.contains(pkey) && j[pkey].is_object())
					{
						const auto &obj = j[pkey];
						if (obj.contains("client_id") && obj["client_id"].is_string())
						{
							std::string cid = obj["client_id"].get<std::string>();
							if (!cid.empty())
							{
								found_id = std::move(cid);
								if (obj.contains("tenant") && obj["tenant"].is_string() && !obj["tenant"].get<std::string>().empty())
								{
									found_tenant = obj["tenant"].get<std::string>();
								}
								break;
							}
						}
					}
				}
				catch (...) {}
			}
		}

		// 3. Built-in BurnMail public native desktop client ID (PKCE, no secret, Consumer audience)
		if (found_id.empty() && provider == BM_OAUTH_OUTLOOK)
		{
			found_id = "6a3782fe-ca02-4ddb-a378-644f19993bc6";
			if (found_tenant.empty()) found_tenant = "consumers";
		}

		if (found_id.empty())
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NOT_FOUND, "No OAuth2 client_id configured for provider"));
		}
		*out_client_id = bm::dup_cstr(found_id);
		if (out_tenant && !found_tenant.empty()) *out_tenant = bm::dup_cstr(found_tenant);
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_oauth_save_client_id(
			bm_oauth_provider_t provider,
			const char *        client_id,
			const char *        tenant,
			bm_error_t **       out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client_id || client_id[0] == '\0')
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "client_id is required"));
		}
		namespace fs = std::filesystem;
		fs::path path = bm::oauth_user_config_path();
		if (path.empty())
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Could not resolve user config directory"));
		}
		std::error_code ec;
		fs::create_directories(path.parent_path(), ec);

		nlohmann::json root = nlohmann::json::object();
		if (fs::exists(path, ec))
		{
			std::ifstream ifs(path);
			if (ifs.is_open())
			{
				try { ifs >> root; } catch (...) { root = nlohmann::json::object(); }
				if (!root.is_object()) root = nlohmann::json::object();
			}
		}

		const char *pkey = bm::provider_json_key(provider);
		nlohmann::json entry = nlohmann::json::object();
		entry["client_id"] = client_id;
		if (tenant && tenant[0]) entry["tenant"] = tenant;
		else if (provider == BM_OAUTH_OUTLOOK) entry["tenant"] = "consumers";
		root[pkey] = std::move(entry);

		std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
		if (!ofs.is_open())
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Failed to write oauth.json"));
		}
		ofs << root.dump(2) << "\n";
		ofs.close();
#if !defined(_WIN32)
		::chmod(path.c_str(), 0600);
#endif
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
		delete[] tokens->account_email;
		delete[] tokens->account_name;
		delete tokens;
	}
} // extern "C"
