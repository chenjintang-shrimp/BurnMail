#include "smtp/smtp_client.hpp"

#include "core/mime.hpp"

#include <cstring>
#include <string>

namespace bm
{
	namespace
	{
		struct UploadState
		{
			const std::string *data   = nullptr;
			size_t             offset = 0;
		};

		size_t smtp_read_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
		{
			auto * st        = static_cast<UploadState *>(userdata);
			size_t max_bytes = size * nmemb;
			if (st->offset >= st->data->size())
			{
				return 0;
			}
			size_t remaining = st->data->size() - st->offset;
			size_t to_copy   = remaining < max_bytes ? remaining : max_bytes;
			std::memcpy(ptr, st->data->data() + st->offset, to_copy);
			st->offset += to_copy;
			return to_copy;
		}

		std::string build_smtp_url(const EndpointData &ep)
		{
			std::string scheme = (ep.security == BM_SECURITY_IMPLICIT_TLS)
				                     ? "smtps"
				                     : "smtp";
			return scheme + "://" + ep.host + ":" + std::to_string(ep.port);
		}
	} // namespace

	Result<void> smtp_test_connection(
			const AccountData &      acc,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		if (acc.smtp.host.empty())
		{
			return Error::make(BM_ERR_INVALID_ARG, "SMTP host is empty");
		}
		CurlEasy easy;
		if (!easy)
		{
			return Error::make(BM_ERR_OUT_OF_MEMORY, "Failed to initialize CURL handle");
		}

		std::string url = build_smtp_url(acc.smtp);
		char        errbuf[CURL_ERROR_SIZE]{};
		apply_curl_common_options(easy.get(), curl_opts, url, cancel, errbuf);
		apply_mail_auth(easy.get(), acc, acc.smtp.security);

		curl_easy_setopt(easy.get(), CURLOPT_URL, url.c_str());
		curl_easy_setopt(easy.get(), CURLOPT_CUSTOMREQUEST, "NOOP");

		CURLcode res = curl_easy_perform(easy.get());
		if (res != CURLE_OK)
		{
			std::string msg = errbuf[0] != '\0'
				                  ? std::string(errbuf)
				                  : std::string(curl_easy_strerror(res));
			return Error::make(
				map_curl_status(res),
				"SMTP connection test failed: " + msg,
				static_cast<int32_t>(res));
		}
		return {};
	}

	Result<void> smtp_send_message(
			const AccountData &      acc,
			const bm_draft_t &       draft,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		if (acc.smtp.host.empty())
		{
			return Error::make(BM_ERR_INVALID_ARG, "SMTP host is empty");
		}
		if ((!draft.to || draft.to_count == 0) && (!draft.cc || draft.cc_count == 0) && (!
			draft.bcc || draft.bcc_count == 0))
		{
			return Error::make(
				BM_ERR_INVALID_ARG,
				"At least one recipient (to/cc/bcc) is required");
		}

		CurlEasy easy;
		if (!easy)
		{
			return Error::make(BM_ERR_OUT_OF_MEMORY, "Failed to initialize CURL handle");
		}

		AddressRecord from{acc.display_name, acc.email};
		std::string   payload = build_rfc822_draft(from, draft);

		std::string url = build_smtp_url(acc.smtp);
		char        errbuf[CURL_ERROR_SIZE]{};
		apply_curl_common_options(easy.get(), curl_opts, url, cancel, errbuf);
		apply_mail_auth(easy.get(), acc, acc.smtp.security);

		std::string mail_from  = "<" + acc.email + ">";
		curl_slist *recipients = nullptr;
		auto        add_rcpts  = [&](const bm_address_t *list, size_t count)
		{
			if (!list) return;
			for (size_t i = 0; i < count; ++i)
			{
				if (list[i].email && list[i].email[0] != '\0')
				{
					std::string r = "<" + std::string(list[i].email) + ">";
					recipients    = curl_slist_append(recipients, r.c_str());
				}
			}
		};
		add_rcpts(draft.to, draft.to_count);
		add_rcpts(draft.cc, draft.cc_count);
		add_rcpts(draft.bcc, draft.bcc_count);

		UploadState upload{&payload, 0};

		curl_easy_setopt(easy.get(), CURLOPT_URL, url.c_str());
		curl_easy_setopt(easy.get(), CURLOPT_MAIL_FROM, mail_from.c_str());
		curl_easy_setopt(easy.get(), CURLOPT_MAIL_RCPT, recipients);
		curl_easy_setopt(easy.get(), CURLOPT_READFUNCTION, smtp_read_cb);
		curl_easy_setopt(easy.get(), CURLOPT_READDATA, &upload);
		curl_easy_setopt(easy.get(), CURLOPT_UPLOAD, 1L);

		CURLcode res = curl_easy_perform(easy.get());
		curl_slist_free_all(recipients);

		if (res != CURLE_OK)
		{
			std::string msg = errbuf[0] != '\0'
				                  ? std::string(errbuf)
				                  : std::string(curl_easy_strerror(res));
			return Error::make(
				map_curl_status(res),
				"SMTP send failed: " + msg,
				static_cast<int32_t>(res));
		}
		return {};
	}
} // namespace bm
