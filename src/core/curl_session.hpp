#pragma once

#include "core/cancel_token.hpp"
#include "core/error_util.hpp"
#include "core/proxy.hpp"

#include <curl/curl.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bm
{
	struct CurlCommonOptions
	{
		std::string   ca_bundle_path;
		int32_t       connect_timeout_ms = 15000;
		int32_t       request_timeout_ms = 60000;
		ProxySettings proxy;
	};

	class CurlEasy
	{
	public:
		CurlEasy() : handle_(curl_easy_init())
		{}

		~CurlEasy()
		{
			if (handle_)
			{
				curl_easy_cleanup(handle_);
			}
		}

		CurlEasy(const CurlEasy &) = delete;

		CurlEasy &operator=(const CurlEasy &) = delete;

		CurlEasy(CurlEasy &&other) noexcept : handle_(other.handle_)
		{
			other.handle_ = nullptr;
		}

		CurlEasy &operator=(CurlEasy &&other) noexcept
		{
			if (this != &other)
			{
				if (handle_) curl_easy_cleanup(handle_);
				handle_       = other.handle_;
				other.handle_ = nullptr;
			}
			return *this;
		}

		[[nodiscard]] CURL *get() const noexcept
		{
			return handle_;
		}

		[[nodiscard]] explicit operator bool() const noexcept
		{
			return handle_ != nullptr;
		}

	private:
		CURL *handle_ = nullptr;
	};

	struct HttpResponse
	{
		long        status_code = 0;
		std::string body;
	};

	/** Applies timeouts, TLS CA store (native Windows CA by default), proxy auto-detection, and cancellation. */
	void apply_curl_common_options(
			CURL *                   curl,
			const CurlCommonOptions &opts,
			std::string_view         target_url,
			bm_cancel_token_t *      cancel,
			char *                   error_buf /* CURL_ERROR_SIZE */
		);

	bm_status_t map_curl_status(CURLcode code);

	struct HttpBinaryResponse
	{
		long                 status_code = 0;
		std::string          content_type;
		std::vector<uint8_t> bytes;
	};

	Result<HttpResponse> http_post_form(
			std::string_view                                         url,
			const std::vector<std::pair<std::string, std::string> > &form_fields,
			const CurlCommonOptions &                                opts,
			bm_cancel_token_t *                                      cancel
		);

	Result<HttpBinaryResponse> http_get_bytes(
			std::string_view         url,
			const CurlCommonOptions &opts,
			size_t                   max_bytes,
			bm_cancel_token_t *      cancel
		);

	std::string url_encode(std::string_view input);
} // namespace bm
