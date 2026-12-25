#include "core/curl_session.hpp"

#include "burnmail/export.h"

#include <atomic>
#include <mutex>

namespace bm
{
	namespace
	{
		std::mutex g_init_mutex;
		int        g_init_count = 0;

		int curl_xferinfo_cb(
			void *clientp,
			curl_off_t,
			curl_off_t,
			curl_off_t,
			curl_off_t)
		{
			auto *cancel = static_cast<bm_cancel_token_t *>(clientp);
			return is_cancelled(cancel) ? 1 : 0;
		}

		size_t curl_write_string_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
		{
			auto * out   = static_cast<std::string *>(userdata);
			size_t total = size * nmemb;
			out->append(ptr, total);
			return total;
		}

		bool starts_with_ci(std::string_view s, std::string_view prefix)
		{
			if (s.size() < prefix.size()) return false;
			for (size_t i = 0; i < prefix.size(); ++i)
			{
				char a = s[i];
				char b = prefix[i];
				if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
				if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
				if (a != b) return false;
			}
			return true;
		}
	} // namespace

	void apply_curl_common_options(
			CURL *                   curl,
			const CurlCommonOptions &opts,
			std::string_view         target_url,
			bm_cancel_token_t *      cancel,
			char *                   error_buf
		)
	{
		curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
		curl_easy_setopt(
			curl,
			CURLOPT_CONNECTTIMEOUT_MS,
			static_cast<long>(opts.connect_timeout_ms > 0
				                  ? opts.connect_timeout_ms
				                  : 15000));
		curl_easy_setopt(
			curl,
			CURLOPT_TIMEOUT_MS,
			static_cast<long>(opts.request_timeout_ms > 0
				                  ? opts.request_timeout_ms
				                  : 60000));
		curl_easy_setopt(curl, CURLOPT_USERAGENT, "BurnMail/0.1");

		if (error_buf)
		{
			error_buf[0] = '\0';
			curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, error_buf);
		}

		// TLS verification & CA store
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
		curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
		if (!opts.ca_bundle_path.empty())
		{
			curl_easy_setopt(curl, CURLOPT_CAINFO, opts.ca_bundle_path.c_str());
		}
		else
		{
			#if defined(_WIN32)
			// Use Windows system root certificate store with OpenSSL 3 (works on Win7 SP1 ~ Win11)
			curl_easy_setopt(
				curl,
				CURLOPT_SSL_OPTIONS,
				static_cast<long>(CURLSSLOPT_NATIVE_CA));
			#endif
		}

		// Proxy resolution (auto-detect OS proxy by default unless BM_PROXY_DIRECT)
		ResolvedProxy resolved = resolve_proxy(opts.proxy, target_url);
		if (resolved.force_direct)
		{
			curl_easy_setopt(curl, CURLOPT_PROXY, "");
			curl_easy_setopt(curl, CURLOPT_NOPROXY, "*");
		}
		else if (resolved.use_proxy)
		{
			curl_easy_setopt(curl, CURLOPT_PROXY, resolved.proxy_url.c_str());
			if (!resolved.no_proxy.empty())
			{
				curl_easy_setopt(curl, CURLOPT_NOPROXY, resolved.no_proxy.c_str());
			}
			// Tunnel non-HTTP protocols (IMAP/IMAPS/SMTP/SMTPS) through HTTP CONNECT proxies
			bool is_http_target = starts_with_ci(target_url, "http://") || starts_with_ci(
				target_url,
				"https://");
			bool is_http_proxy = starts_with_ci(resolved.proxy_url, "http://") ||
					starts_with_ci(resolved.proxy_url, "https://");
			if (!is_http_target && is_http_proxy)
			{
				curl_easy_setopt(curl, CURLOPT_HTTPPROXYTUNNEL, 1L);
			}
		}

		if (cancel)
		{
			curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
			curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xferinfo_cb);
			curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancel);
		}
	}

	bm_status_t map_curl_status(CURLcode code)
	{
		switch (code)
		{
			case CURLE_OK:
				return BM_OK;
			case CURLE_ABORTED_BY_CALLBACK:
				return BM_ERR_CANCELLED;
			case CURLE_OPERATION_TIMEDOUT:
				return BM_ERR_TIMEOUT;
			case CURLE_LOGIN_DENIED:
				return BM_ERR_AUTH_FAILED;
			case CURLE_SSL_CONNECT_ERROR:
			case CURLE_PEER_FAILED_VERIFICATION:
			case CURLE_SSL_CERTPROBLEM:
			case CURLE_SSL_CIPHER:
			case CURLE_SSL_CACERT_BADFILE:
			case CURLE_SSL_ISSUER_ERROR:
			case CURLE_SSL_PINNEDPUBKEYNOTMATCH:
			case CURLE_SSL_INVALIDCERTSTATUS:
				return BM_ERR_TLS;
			case CURLE_COULDNT_RESOLVE_PROXY:
			case CURLE_COULDNT_RESOLVE_HOST:
			case CURLE_COULDNT_CONNECT:
			case CURLE_RECV_ERROR:
			case CURLE_SEND_ERROR:
			case CURLE_GOT_NOTHING:
			case CURLE_PROXY:
				return BM_ERR_NETWORK;
			case CURLE_OUT_OF_MEMORY:
				return BM_ERR_OUT_OF_MEMORY;
			default:
				return BM_ERR_PROTOCOL;
		}
	}

	std::string url_encode(std::string_view input)
	{
		CurlEasy easy;
		if (!easy)
		{
			return std::string(input);
		}
		char *escaped = curl_easy_escape(
			easy.get(),
			input.data(),
			static_cast<int>(input.size()));
		if (!escaped)
		{
			return std::string(input);
		}
		std::string result(escaped);
		curl_free(escaped);
		return result;
	}

	Result<HttpResponse> http_post_form(
			std::string_view                                         url,
			const std::vector<std::pair<std::string, std::string> > &form_fields,
			const CurlCommonOptions &                                opts,
			bm_cancel_token_t *                                      cancel
		)
	{
		if (is_cancelled(cancel))
		{
			return Error::make(BM_ERR_CANCELLED, "Operation cancelled");
		}

		CurlEasy easy;
		if (!easy)
		{
			return Error::make(BM_ERR_OUT_OF_MEMORY, "Failed to initialize CURL handle");
		}

		std::string body_encoded;
		for (size_t i = 0; i < form_fields.size(); ++i)
		{
			if (i > 0) body_encoded.push_back('&');
			body_encoded += url_encode(form_fields[i].first);
			body_encoded.push_back('=');
			body_encoded += url_encode(form_fields[i].second);
		}

		std::string url_str(url);
		char        errbuf[CURL_ERROR_SIZE]{};
		apply_curl_common_options(easy.get(), opts, url_str, cancel, errbuf);

		std::string response_body;
		curl_slist *headers = nullptr;
		headers             = curl_slist_append(
			headers,
			"Content-Type: application/x-www-form-urlencoded");
		headers = curl_slist_append(headers, "Accept: application/json");

		curl_easy_setopt(easy.get(), CURLOPT_URL, url_str.c_str());
		curl_easy_setopt(easy.get(), CURLOPT_HTTPHEADER, headers);
		curl_easy_setopt(easy.get(), CURLOPT_POST, 1L);
		curl_easy_setopt(easy.get(), CURLOPT_POSTFIELDS, body_encoded.data());
		curl_easy_setopt(
			easy.get(),
			CURLOPT_POSTFIELDSIZE,
			static_cast<long>(body_encoded.size()));
		curl_easy_setopt(easy.get(), CURLOPT_WRITEFUNCTION, curl_write_string_cb);
		curl_easy_setopt(easy.get(), CURLOPT_WRITEDATA, &response_body);

		CURLcode res         = curl_easy_perform(easy.get());
		long     status_code = 0;
		curl_easy_getinfo(easy.get(), CURLINFO_RESPONSE_CODE, &status_code);
		curl_slist_free_all(headers);

		if (res != CURLE_OK)
		{
			std::string msg = errbuf[0] != '\0'
				                  ? std::string(errbuf)
				                  : std::string(curl_easy_strerror(res));
			return Error::make(
				map_curl_status(res),
				std::move(msg),
				static_cast<int32_t>(res));
		}

		return HttpResponse{status_code, std::move(response_body)};
	}
} // namespace bm

extern "C"
{
BURNMAIL_API int32_t BURNMAIL_CALL bm_global_init(void)
	{
		std::lock_guard<std::mutex> lock(bm::g_init_mutex);
		if (bm::g_init_count == 0)
		{
			CURLcode rc = curl_global_init(CURL_GLOBAL_DEFAULT);
			if (rc != CURLE_OK)
			{
				return static_cast<int32_t>(BM_ERR_INTERNAL);
			}
		}
		++bm::g_init_count;
		return static_cast<int32_t>(BM_OK);
	}

BURNMAIL_API void BURNMAIL_CALL bm_global_cleanup(void)
	{
		std::lock_guard<std::mutex> lock(bm::g_init_mutex);
		if (bm::g_init_count > 0)
		{
			--bm::g_init_count;
			if (bm::g_init_count == 0)
			{
				curl_global_cleanup();
			}
		}
	}
} // extern "C"
