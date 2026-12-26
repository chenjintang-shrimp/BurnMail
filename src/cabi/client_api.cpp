#include "burnmail/burnmail.h"

#include "core/account.hpp"
#include "core/cancel_token.hpp"
#include "core/curl_session.hpp"
#include "core/error_util.hpp"
#include "imap/imap_client.hpp"
#include "imap/imap_idle.hpp"
#include "oauth/oauth.hpp"
#include "smtp/smtp_client.hpp"
#include "storage/storage.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

struct bm_client
{
	bm::CurlCommonOptions curl_opts;
	bm_token_refreshed_cb on_token_refreshed = nullptr;
	void *                user_data          = nullptr;

	bm::Storage                                      storage;
	std::mutex                                       accounts_mutex;
	std::unordered_map<std::string, bm::AccountData> accounts;

	// Safe lifecycle coordination so bm_client_destroy never UAFs active worker threads
	std::mutex              lifecycle_mutex;
	std::condition_variable lifecycle_cv;
	int                     active_ops = 0;
	std::atomic<bool>       closing{false};
};

namespace
{
	struct ClientOpGuard
	{
		bm_client *client = nullptr;
		bool       acquired = false;

		explicit ClientOpGuard(bm_client *c) : client(c)
		{
			if (!client) return;
			std::lock_guard<std::mutex> lock(client->lifecycle_mutex);
			if (!client->closing.load(std::memory_order_acquire))
			{
				++client->active_ops;
				acquired = true;
			}
		}

		~ClientOpGuard()
		{
			if (!acquired || !client) return;
			std::lock_guard<std::mutex> lock(client->lifecycle_mutex);
			--client->active_ops;
			if (client->active_ops == 0)
			{
				client->lifecycle_cv.notify_all();
			}
		}

		ClientOpGuard(const ClientOpGuard &) = delete;
		ClientOpGuard &operator=(const ClientOpGuard &) = delete;
	};
} // namespace

struct bm_watch_handle
{
	bm_client_t *      client = nullptr;
	std::string        account_id;
	std::string        folder_id;
	bm_watch_event_cb  on_event  = nullptr;
	void *             user_data = nullptr;
	bm_cancel_token_t *cancel    = nullptr;
	std::thread        worker;
};

namespace bm
{
	namespace
	{
		int64_t now_utc_ms()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(
				system_clock::now().time_since_epoch()).count();
		}

		Result<AccountData> get_account_with_fresh_token(
				bm_client_t *      client,
				std::string_view   account_id,
				bm_cancel_token_t *cancel
			)
		{
			if (!client)
			{
				return Error::make(BM_ERR_INVALID_ARG, "client is NULL");
			}
			if (account_id.empty())
			{
				return Error::make(BM_ERR_INVALID_ARG, "account_id is empty");
			}

			AccountData acc;
			{
				std::lock_guard<std::mutex> lock(client->accounts_mutex);
				auto it = client->accounts.find(std::string(account_id));
				if (it == client->accounts.end())
				{
					return Error::make(
						BM_ERR_NOT_FOUND,
						"Account not found: " + std::string(account_id));
				}
				acc = it->second;
			}

			// Automatically refresh OAuth2 access token if missing (e.g. imported via burnmail:// QR
			// with refresh_token only) or within 60s of expiry
			if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2
				&& !acc.refresh_token.empty()
				&& (acc.access_token.empty()
					|| (acc.token_expires_at_ms > 0 && now_utc_ms() + 60000 >= acc.token_expires_at_ms)))
			{
				OAuthConfigData oauth_cfg;
				bool has_oauth_cfg = false;
				if (acc.oauth.has_value())
				{
					oauth_cfg     = *acc.oauth;
					has_oauth_cfg = !oauth_cfg.client_id.empty();
				}
				if (!has_oauth_cfg)
				{
					bm_oauth_provider_t prov = (acc.provider == BM_PROVIDER_GMAIL)
						? BM_OAUTH_GMAIL
						: BM_OAUTH_OUTLOOK;
					char *cid = nullptr;
					char *ten = nullptr;
					if (bm_oauth_resolve_client_id(prov, &cid, &ten, nullptr) == BM_OK && cid && cid[0] != '\0')
					{
						bm_oauth_config_t raw{};
						raw.struct_size = sizeof(raw);
						raw.provider    = prov;
						raw.client_id   = cid;
						raw.tenant      = (ten && ten[0] != '\0') ? ten : "consumers";
						auto parsed = OAuthConfigData::from_c(&raw);
						if (parsed)
						{
							oauth_cfg     = std::move(parsed.value());
							has_oauth_cfg = true;
						}
					}
					bm_string_free(cid);
					bm_string_free(ten);
				}

				if (has_oauth_cfg)
				{
					if (oauth_cfg.ca_bundle_path.empty())
					{
						oauth_cfg.ca_bundle_path = client->curl_opts.ca_bundle_path;
					}
					if (oauth_cfg.proxy.mode == BM_PROXY_SYSTEM && client->curl_opts.proxy.
						mode != BM_PROXY_SYSTEM)
					{
						oauth_cfg.proxy = client->curl_opts.proxy;
					}

					auto refreshed = oauth_refresh_token(
						oauth_cfg,
						acc.refresh_token,
						cancel);
					if (!refreshed)
					{
						return refreshed.error();
					}

					acc.access_token = refreshed.value().access_token;
					if (!refreshed.value().refresh_token.empty())
					{
						acc.refresh_token = refreshed.value().refresh_token;
					}
					acc.token_expires_at_ms = refreshed.value().expires_at_ms;

					{
						std::lock_guard<std::mutex> lock(client->accounts_mutex);
						auto it = client->accounts.find(acc.account_id);
						if (it != client->accounts.end())
						{
							it->second.access_token        = acc.access_token;
							it->second.refresh_token       = acc.refresh_token;
							it->second.token_expires_at_ms = acc.token_expires_at_ms;
						}
					}

					if (client->on_token_refreshed)
					{
						bm_oauth_tokens_t *c_tokens = to_c_oauth_tokens(refreshed.value());
						if (c_tokens)
						{
							client->on_token_refreshed(
								acc.account_id.c_str(),
								c_tokens,
								client->user_data);
							bm_oauth_tokens_free(c_tokens);
						}
					}
				}
			}

			return acc;
		}

		void fill_c_address(bm_address_t &dst, const AddressRecord &src)
		{
			dst.display_name = dup_cstr_optional(src.display_name);
			dst.email        = dup_cstr(src.email);
		}

		void free_c_address(bm_address_t &addr)
		{
			delete[] const_cast<char *>(addr.display_name);
			delete[] const_cast<char *>(addr.email);
		}

		bm_address_t *alloc_c_address_array(
			const std::vector<AddressRecord> &src,
			size_t &                          out_count)
		{
			out_count = src.size();
			if (src.empty()) return nullptr;
			auto *arr = new(std::nothrow) bm_address_t[src.size()]{};
			if (!arr)
			{
				out_count = 0;
				return nullptr;
			}
			for (size_t i = 0; i < src.size(); ++i)
			{
				fill_c_address(arr[i], src[i]);
			}
			return arr;
		}

		void fill_c_summary(bm_message_summary_t &dst, const MessageRecord &src)
		{
			dst.account_id  = dup_cstr_optional(src.account_id);
			dst.folder_id   = dup_cstr_optional(src.folder_id);
			dst.message_uid = dup_cstr(src.message_uid);
			dst.message_id  = dup_cstr_optional(src.message_id);
			dst.thread_id   = dup_cstr_optional(src.thread_id);
			dst.subject     = dup_cstr_optional(src.subject);
			dst.snippet     = dup_cstr_optional(src.snippet);
			fill_c_address(dst.from, src.from);
			dst.to              = alloc_c_address_array(src.to, dst.to_count);
			dst.date_ms         = src.date_ms;
			dst.flags           = src.flags;
			dst.size_bytes      = src.size_bytes;
			dst.has_attachments = src.has_attachments;
		}

		void free_c_summary_fields(bm_message_summary_t &s)
		{
			delete[] s.account_id;
			delete[] s.folder_id;
			delete[] s.message_uid;
			delete[] s.message_id;
			delete[] s.thread_id;
			delete[] s.subject;
			delete[] s.snippet;
			free_c_address(s.from);
			if (s.to)
			{
				for (size_t i = 0; i < s.to_count; ++i) free_c_address(s.to[i]);
				delete[] s.to;
			}
		}
	} // namespace
}     // namespace bm

extern "C"
{
BURNMAIL_API bm_status_t BURNMAIL_CALL bm_client_create(
			const bm_client_options_t *options,
			bm_client_t **             out_client,
			bm_error_t **              out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_client)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "out_client is NULL"));
		}
		*out_client = nullptr;
		if (!options || options->struct_size != sizeof(bm_client_options_t))
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid bm_client_options_t"));
		}

		auto *client = new(std::nothrow) bm_client{};
		if (!client)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
		}

		if (options->ca_bundle_path) client->curl_opts.ca_bundle_path = options->
				ca_bundle_path;
		if (options->connect_timeout_ms > 0) client->curl_opts.connect_timeout_ms =
				options->connect_timeout_ms;
		if (options->request_timeout_ms > 0) client->curl_opts.request_timeout_ms =
				options->request_timeout_ms;
		client->curl_opts.proxy    = bm::ProxySettings::from_c(options->proxy);
		client->on_token_refreshed = options->on_token_refreshed;
		client->user_data          = options->user_data;

		std::string db_path = options->db_path ? options->db_path : ":memory:";
		auto        db_res  = client->storage.open(db_path);
		if (!db_res)
		{
			delete client;
			return bm::set_out_error(out_error, db_res.error());
		}

		*out_client = client;
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_client_destroy(bm_client_t *client)
	{
		if (!client) return;
		{
			std::unique_lock<std::mutex> lock(client->lifecycle_mutex);
			client->closing.store(true, std::memory_order_release);
			client->lifecycle_cv.wait_for(
				lock,
				std::chrono::seconds(10),
				[client]() { return client->active_ops == 0; });
		}
		client->storage.close();
		delete client;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_upsert(
			bm_client_t *              client,
			const bm_account_config_t *config,
			bm_error_t **              out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !config || config->struct_size != sizeof(bm_account_config_t))
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(
					BM_ERR_INVALID_ARG,
					"Invalid client or bm_account_config_t"));
		}
		if (!config->account_id || config->account_id[0] == '\0' || !config->email ||
			config->email[0] == '\0')
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "account_id and email are required"));
		}
		if (config->provider == BM_PROVIDER_JMAP)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(
					BM_ERR_UNSUPPORTED,
					"JMAP backend is not implemented yet"));
		}

		bm::AccountData acc;
		acc.account_id = config->account_id;
		acc.email      = config->email;
		if (config->display_name) acc.display_name = config->display_name;
		acc.provider  = config->provider;
		acc.auth_kind = config->auth_kind;

		if (config->imap.host) acc.imap.host = config->imap.host;
		acc.imap.port     = config->imap.port;
		acc.imap.security = config->imap.security;

		if (config->smtp.host) acc.smtp.host = config->smtp.host;
		acc.smtp.port     = config->smtp.port;
		acc.smtp.security = config->smtp.security;

		if (config->username) acc.username = config->username;
		if (config->password) acc.password = config->password;
		if (config->access_token) acc.access_token = config->access_token;
		if (config->refresh_token) acc.refresh_token = config->refresh_token;
		acc.token_expires_at_ms = config->token_expires_at_ms;

		if (config->oauth)
		{
			auto oauth_res = bm::OAuthConfigData::from_c(config->oauth);
			if (!oauth_res) return bm::set_out_error(out_error, oauth_res.error());
			acc.oauth = std::move(oauth_res.value());
		}

		acc.apply_provider_defaults();

		auto db_res = client->storage.upsert_account_meta(
				acc.account_id,
				acc.email,
				acc.display_name,
				acc.provider,
				acc.auth_kind
			);
		if (!db_res) return bm::set_out_error(out_error, db_res.error());

		{
			std::lock_guard<std::mutex> lock(client->accounts_mutex);
			client->accounts[acc.account_id] = std::move(acc);
		}
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_remove(
			bm_client_t *client,
			const char * account_id,
			bm_error_t **out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || account_id[0] == '\0')
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid client or account_id"));
		}
		{
			std::lock_guard<std::mutex> lock(client->accounts_mutex);
			client->accounts.erase(account_id);
		}
		auto db_res = client->storage.remove_account(account_id);
		if (!db_res) return bm::set_out_error(out_error, db_res.error());
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_update_tokens(
			bm_client_t *client,
			const char * account_id,
			const char * access_token,
			const char * refresh_token,
			int64_t      expires_at_ms,
			bm_error_t **out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || account_id[0] == '\0' || !access_token)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		std::lock_guard<std::mutex> lock(client->accounts_mutex);
		auto                        it = client->accounts.find(account_id);
		if (it == client->accounts.end())
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_NOT_FOUND, "Account not found"));
		}
		it->second.access_token = access_token;
		if (refresh_token) it->second.refresh_token = refresh_token;
		it->second.token_expires_at_ms = expires_at_ms;
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_account_test_connection(
			bm_client_t *      client,
			const char *       account_id,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		)
	{
		bm::clear_out_error(out_error);
		auto acc = bm::get_account_with_fresh_token(
			client,
			account_id ? account_id : "",
			cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		auto imap_res = bm::imap_test_connection(acc.value(), client->curl_opts, cancel);
		if (!imap_res) return bm::set_out_error(out_error, imap_res.error());

		auto smtp_res = bm::smtp_test_connection(acc.value(), client->curl_opts, cancel);
		if (!smtp_res) return bm::set_out_error(out_error, smtp_res.error());

		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_list_folders(
			bm_client_t *      client,
			const char *       account_id,
			bool               refresh_remote,
			bm_cancel_token_t *cancel,
			bm_folder_list_t **out_folders,
			bm_error_t **      out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!out_folders)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "out_folders is NULL"));
		}
		*out_folders = nullptr;
		ClientOpGuard guard(client);
		if (!guard.acquired)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
		}

		auto acc = bm::get_account_with_fresh_token(
			client,
			account_id ? account_id : "",
			cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		std::vector<bm::FolderRecord> folders;
		if (refresh_remote)
		{
			auto remote = bm::imap_list_folders(acc.value(), client->curl_opts, cancel);
			if (!remote) return bm::set_out_error(out_error, remote.error());
			folders   = std::move(remote.value());
			auto save = client->storage.upsert_folders(acc.value().account_id, folders);
			if (!save) return bm::set_out_error(out_error, save.error());
		}
		else
		{
			auto local = client->storage.list_folders(acc.value().account_id);
			if (!local) return bm::set_out_error(out_error, local.error());
			folders = std::move(local.value());
		}

		auto *list = new(std::nothrow) bm_folder_list_t{};
		if (!list) return bm::set_out_error(
			out_error,
			bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));

		list->count = folders.size();
		if (!folders.empty())
		{
			list->items = new(std::nothrow) bm_folder_t[folders.size()]{};
			if (!list->items)
			{
				delete list;
				return bm::set_out_error(
					out_error,
					bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
			}
			for (size_t i = 0; i < folders.size(); ++i)
			{
				list->items[i].folder_id    = bm::dup_cstr(folders[i].folder_id);
				list->items[i].display_name = bm::dup_cstr(folders[i].display_name);
				list->items[i].delimiter    = bm::dup_cstr_optional(folders[i].delimiter);
				list->items[i].role         = folders[i].role;
				list->items[i].total_count  = folders[i].total_count;
				list->items[i].unread_count = folders[i].unread_count;
				list->items[i].uid_validity = folders[i].uid_validity;
			}
		}

		*out_folders = list;
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_folder_list_free(bm_folder_list_t *list)
	{
		if (!list) return;
		if (list->items)
		{
			for (size_t i = 0; i < list->count; ++i)
			{
				delete[] list->items[i].folder_id;
				delete[] list->items[i].display_name;
				delete[] list->items[i].delimiter;
			}
			delete[] list->items;
		}
		delete list;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_sync_folder(
			bm_client_t *       client,
			const char *        account_id,
			const char *        folder_id,
			uint32_t            max_initial_fetch,
			bm_sync_progress_cb on_progress,
			void *              user_data,
			bm_cancel_token_t * cancel,
			bm_error_t **       out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!folder_id || folder_id[0] == '\0')
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "folder_id is required"));
		}
		ClientOpGuard guard(client);
		if (!guard.acquired)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
		}

		auto acc = bm::get_account_with_fresh_token(
			client,
			account_id ? account_id : "",
			cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		auto st_res = bm::imap_folder_status(
			acc.value(),
			folder_id,
			client->curl_opts,
			cancel);
		if (!st_res) return bm::set_out_error(out_error, st_res.error());

		uint64_t last_uid = 0;
		auto local_folder = client->storage.get_folder(acc.value().account_id, folder_id);
		if (local_folder && local_folder.value().has_value())
		{
			if (local_folder.value()->uid_validity == st_res.value().uid_validity)
			{
				last_uid = local_folder.value()->last_synced_uid;
			}
		}

		auto uids_res = bm::imap_search_uids(
			acc.value(),
			folder_id,
			last_uid > 0 ? last_uid + 1 : 0,
			client->curl_opts,
			cancel);
		if (!uids_res) return bm::set_out_error(out_error, uids_res.error());

		auto &uids = uids_res.value();
		if (last_uid == 0 && max_initial_fetch > 0 && uids.size() > max_initial_fetch)
		{
			uids.erase(
				uids.begin(),
				uids.end() - static_cast<ptrdiff_t>(max_initial_fetch));
		}

		uint32_t total       = static_cast<uint32_t>(uids.size());
		uint32_t fetched     = 0;
		uint64_t highest_uid = last_uid;

		for (uint64_t uid: uids)
		{
			if (bm::is_cancelled(cancel) || client->closing.load(std::memory_order_acquire))
			{
				return bm::set_out_error(
					out_error,
					bm::Error::make(BM_ERR_CANCELLED, "Sync cancelled"));
			}
			auto msg_res = bm::imap_fetch_message(
				acc.value(),
				folder_id,
				std::to_string(uid),
				client->curl_opts,
				cancel);
			if (!msg_res) return bm::set_out_error(out_error, msg_res.error());

			auto up = client->storage.upsert_message(
				acc.value().account_id,
				folder_id,
				msg_res.value().record);
			if (!up) return bm::set_out_error(out_error, up.error());

			if (uid > highest_uid) highest_uid = uid;
			++fetched;
			if (on_progress)
			{
				bm_sync_progress_t prog{fetched, total};
				on_progress(&prog, user_data);
			}
		}

		auto save_st = client->storage.update_folder_sync_state(
				acc.value().account_id,
				folder_id,
				st_res.value().uid_validity,
				highest_uid
			);
		if (!save_st) return bm::set_out_error(out_error, save_st.error());
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_query_messages(
			bm_client_t *               client,
			const char *                account_id,
			const char *                folder_id,
			const char *                search_query,
			uint32_t                    offset,
			uint32_t                    limit,
			bm_message_summary_list_t **out_messages,
			bm_error_t **               out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !folder_id || !out_messages)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		*out_messages = nullptr;

		auto res = client->storage.query_messages(
				account_id,
				folder_id,
				search_query ? search_query : "",
				offset,
				limit
			);
		if (!res) return bm::set_out_error(out_error, res.error());

		auto *list = new(std::nothrow) bm_message_summary_list_t{};
		if (!list) return bm::set_out_error(
			out_error,
			bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));

		list->count = res.value().size();
		if (!res.value().empty())
		{
			list->items = new(std::nothrow) bm_message_summary_t[res.value().size()]{};
			if (!list->items)
			{
				delete list;
				return bm::set_out_error(
					out_error,
					bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
			}
			for (size_t i = 0; i < res.value().size(); ++i)
			{
				bm::fill_c_summary(list->items[i], res.value()[i]);
			}
		}
		*out_messages = list;
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_query_unified_messages(
			bm_client_t *               client,
			bm_folder_role_t            role,
			const char *                search_query,
			uint32_t                    offset,
			uint32_t                    limit,
			bm_message_summary_list_t **out_messages,
			bm_error_t **               out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !out_messages)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		*out_messages = nullptr;

		auto res = client->storage.query_unified_messages(
				role,
				search_query ? search_query : "",
				offset,
				limit
			);
		if (!res) return bm::set_out_error(out_error, res.error());

		auto *list = new(std::nothrow) bm_message_summary_list_t{};
		if (!list) return bm::set_out_error(
			out_error,
			bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));

		list->count = res.value().size();
		if (!res.value().empty())
		{
			list->items = new(std::nothrow) bm_message_summary_t[res.value().size()]{};
			if (!list->items)
			{
				delete list;
				return bm::set_out_error(
					out_error,
					bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
			}
			for (size_t i = 0; i < res.value().size(); ++i)
			{
				bm::fill_c_summary(list->items[i], res.value()[i]);
			}
		}
		*out_messages = list;
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_message_summary_list_free(
		bm_message_summary_list_t *list)
	{
		if (!list) return;
		if (list->items)
		{
			for (size_t i = 0; i < list->count; ++i)
			{
				bm::free_c_summary_fields(list->items[i]);
			}
			delete[] list->items;
		}
		delete list;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_fetch_message(
			bm_client_t *         client,
			const char *          account_id,
			const char *          folder_id,
			const char *          message_uid,
			bm_cancel_token_t *   cancel,
			bm_message_detail_t **out_detail,
			bm_error_t **         out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !folder_id || !message_uid || !out_detail)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		*out_detail = nullptr;
		ClientOpGuard guard(client);
		if (!guard.acquired)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
		}

		bm::MessageRecord rec;
		bool have_local = false;
		auto local = client->storage.get_message(account_id, folder_id, message_uid);
		if (local && local.value().has_value() && local.value()->body_fetched)
		{
			rec        = std::move(*local.value());
			have_local = true;
		}

		if (!have_local)
		{
			auto acc = bm::get_account_with_fresh_token(client, account_id, cancel);
			if (!acc) return bm::set_out_error(out_error, acc.error());

			auto remote = bm::imap_fetch_message(
				acc.value(),
				folder_id,
				message_uid,
				client->curl_opts,
				cancel);
			if (!remote) return bm::set_out_error(out_error, remote.error());
			rec = std::move(remote.value().record);
			(void) client->storage.upsert_message(account_id, folder_id, rec);
		}

		auto *detail = new(std::nothrow) bm_message_detail_t{};
		if (!detail) return bm::set_out_error(
			out_error,
			bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));

		bm::fill_c_summary(detail->summary, rec);
		detail->cc       = bm::alloc_c_address_array(rec.cc, detail->cc_count);
		detail->reply_to = bm::alloc_c_address_array(
			rec.reply_to,
			detail->reply_to_count);
		detail->body_plain       = bm::dup_cstr_optional(rec.body_plain);
		detail->body_html        = bm::dup_cstr_optional(rec.body_html);
		detail->attachment_count = rec.attachments.size();
		if (!rec.attachments.empty())
		{
			detail->attachments = new(std::nothrow) bm_attachment_meta_t[rec.attachments.
				size()]{};
			if (detail->attachments)
			{
				for (size_t i = 0; i < rec.attachments.size(); ++i)
				{
					detail->attachments[i].part_id = bm::dup_cstr(
						rec.attachments[i].part_id);
					detail->attachments[i].filename = bm::dup_cstr(
						rec.attachments[i].filename);
					detail->attachments[i].mime_type = bm::dup_cstr(
						rec.attachments[i].mime_type);
					detail->attachments[i].content_id = bm::dup_cstr_optional(
						rec.attachments[i].content_id);
					detail->attachments[i].size_bytes = rec.attachments[i].size_bytes;
					detail->attachments[i].is_inline  = rec.attachments[i].is_inline;
				}
			}
			else
			{
				detail->attachment_count = 0;
			}
		}

		*out_detail = detail;
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_message_detail_free(bm_message_detail_t *detail)
	{
		if (!detail) return;
		bm::free_c_summary_fields(detail->summary);
		if (detail->cc)
		{
			for (size_t i = 0; i < detail->cc_count; ++i) bm::free_c_address(
				detail->cc[i]);
			delete[] detail->cc;
		}
		if (detail->reply_to)
		{
			for (size_t i = 0; i < detail->reply_to_count; ++i) bm::free_c_address(
				detail->reply_to[i]);
			delete[] detail->reply_to;
		}
		delete[] detail->body_plain;
		delete[] detail->body_html;
		if (detail->attachments)
		{
			for (size_t i = 0; i < detail->attachment_count; ++i)
			{
				delete[] detail->attachments[i].part_id;
				delete[] detail->attachments[i].filename;
				delete[] detail->attachments[i].mime_type;
				delete[] detail->attachments[i].content_id;
			}
			delete[] detail->attachments;
		}
		delete detail;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_fetch_attachment(
			bm_client_t *      client,
			const char *       account_id,
			const char *       folder_id,
			const char *       message_uid,
			const char *       part_id,
			bm_cancel_token_t *cancel,
			uint8_t **         out_bytes,
			size_t *           out_len,
			bm_error_t **      out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !folder_id || !message_uid || !part_id || !out_bytes
			|| !out_len)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		*out_bytes = nullptr;
		*out_len   = 0;
		ClientOpGuard guard(client);
		if (!guard.acquired)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
		}

		auto acc = bm::get_account_with_fresh_token(client, account_id, cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		auto remote = bm::imap_fetch_message(
			acc.value(),
			folder_id,
			message_uid,
			client->curl_opts,
			cancel);
		if (!remote) return bm::set_out_error(out_error, remote.error());

		auto it = remote.value().attachment_payloads.find(part_id);
		if (it == remote.value().attachment_payloads.end())
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_NOT_FOUND, "Attachment part not found"));
		}

		const auto &bytes = it->second;
		if (!bytes.empty())
		{
			auto *buf = new(std::nothrow) uint8_t[bytes.size()];
			if (!buf) return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));
			std::memcpy(buf, bytes.data(), bytes.size());
			*out_bytes = buf;
			*out_len   = bytes.size();
		}
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_set_message_flags(
			bm_client_t *      client,
			const char *       account_id,
			const char *       folder_id,
			const char *const* message_uids,
			size_t             uid_count,
			uint32_t           add_flags,
			uint32_t           remove_flags,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !folder_id || (!message_uids && uid_count > 0))
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}

		auto acc = bm::get_account_with_fresh_token(client, account_id, cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		std::vector<std::string> uids;
		uids.reserve(uid_count);
		for (size_t i = 0; i < uid_count; ++i)
		{
			if (message_uids[i]) uids.emplace_back(message_uids[i]);
		}

		auto res = bm::imap_set_flags(
			acc.value(),
			folder_id,
			uids,
			add_flags,
			remove_flags,
			client->curl_opts,
			cancel);
		if (!res) return bm::set_out_error(out_error, res.error());

		(void) client->storage.update_message_flags(
			account_id,
			folder_id,
			uids,
			add_flags,
			remove_flags);
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_move_messages(
			bm_client_t *      client,
			const char *       account_id,
			const char *       src_folder_id,
			const char *       dst_folder_id,
			const char *const* message_uids,
			size_t             uid_count,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !src_folder_id || !dst_folder_id || (!message_uids
			&& uid_count > 0))
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}

		auto acc = bm::get_account_with_fresh_token(client, account_id, cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		std::vector<std::string> uids;
		uids.reserve(uid_count);
		for (size_t i = 0; i < uid_count; ++i)
		{
			if (message_uids[i]) uids.emplace_back(message_uids[i]);
		}

		auto res = bm::imap_move_messages(
			acc.value(),
			src_folder_id,
			dst_folder_id,
			uids,
			client->curl_opts,
			cancel);
		if (!res) return bm::set_out_error(out_error, res.error());

		(void) client->storage.delete_messages(account_id, src_folder_id, uids);
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_send_message(
			bm_client_t *      client,
			const char *       account_id,
			const bm_draft_t * draft,
			bm_cancel_token_t *cancel,
			bm_error_t **      out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !draft || draft->struct_size != sizeof(bm_draft_t))
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		ClientOpGuard guard(client);
		if (!guard.acquired)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
		}

		auto acc = bm::get_account_with_fresh_token(client, account_id, cancel);
		if (!acc) return bm::set_out_error(out_error, acc.error());

		auto res = bm::smtp_send_message(acc.value(), *draft, client->curl_opts, cancel);
		if (!res) return bm::set_out_error(out_error, res.error());
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_folder_watch_start(
			bm_client_t *       client,
			const char *        account_id,
			const char *        folder_id,
			bm_watch_event_cb   on_event,
			void *              user_data,
			bm_watch_handle_t **out_watch,
			bm_error_t **       out_error
		)
	{
		bm::clear_out_error(out_error);
		if (!client || !account_id || !folder_id || !on_event || !out_watch)
		{
			return bm::set_out_error(
				out_error,
				bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
		}
		*out_watch = nullptr;

		auto *watch = new(std::nothrow) bm_watch_handle{};
		if (!watch) return bm::set_out_error(
			out_error,
			bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory"));

		watch->client     = client;
		watch->account_id = account_id;
		watch->folder_id  = folder_id;
		watch->on_event   = on_event;
		watch->user_data  = user_data;
		watch->cancel     = bm_cancel_token_create();

		watch->worker = std::thread(
			[watch]()
			{
				ClientOpGuard guard(watch->client);
				if (!guard.acquired) return;

				bm::IdleWatchState idle_state{};
				bool               idle_unsupported    = false;
				bool               notified_disconnect = false;
				int                backoff_sec         = 2;

				auto sleep_cancelable = [&](int total_ms)
				{
					int elapsed = 0;
					while (elapsed < total_ms && !bm::is_cancelled(watch->cancel))
					{
						int step = (total_ms - elapsed > 200) ? 200 : (total_ms - elapsed);
						std::this_thread::sleep_for(std::chrono::milliseconds(step));
						elapsed += step;
					}
				};

				auto emit = [&](bm_watch_event_kind_t kind)
				{
					if (!bm::is_cancelled(watch->cancel) && watch->on_event)
					{
						watch->on_event(
							watch->account_id.c_str(),
							watch->folder_id.c_str(),
							kind,
							watch->user_data);
					}
				};

				while (!bm::is_cancelled(watch->cancel))
				{
					auto acc = bm::get_account_with_fresh_token(
						watch->client,
						watch->account_id,
						watch->cancel);
					if (!acc)
					{
						if (!notified_disconnect)
						{
							emit(BM_WATCH_DISCONNECTED);
							notified_disconnect = true;
						}
						sleep_cancelable(backoff_sec * 1000);
						backoff_sec = (backoff_sec < 30) ? (backoff_sec * 2) : 30;
						continue;
					}

					if (!idle_unsupported)
					{
						auto start_tp = std::chrono::steady_clock::now();
						auto outcome  = bm::imap_idle_run_session(
							acc.value(),
							watch->folder_id,
							watch->client->curl_opts,
							watch->cancel,
							idle_state,
							[&](bm_watch_event_kind_t kind)
							{
								notified_disconnect = false;
								backoff_sec         = 2;
								emit(kind);
							});

						auto lived_sec = std::chrono::duration_cast<std::chrono::seconds>(
							std::chrono::steady_clock::now() - start_tp).count();
						if (lived_sec >= 10)
						{
							backoff_sec         = 2;
							notified_disconnect = false;
						}

						if (outcome == bm::IdleSessionOutcome::Cancelled)
						{
							break;
						}
						if (outcome == bm::IdleSessionOutcome::TokenExpiring)
						{
							// Immediate reconnect with fresh OAuth2 token
							continue;
						}
						if (outcome == bm::IdleSessionOutcome::Unsupported)
						{
							idle_unsupported = true;
							continue;
						}

						// Disconnected or AuthFailed -> notify once and backoff reconnect
						if (!notified_disconnect)
						{
							emit(BM_WATCH_DISCONNECTED);
							notified_disconnect = true;
						}
						sleep_cancelable(backoff_sec * 1000);
						backoff_sec = (backoff_sec < 30) ? (backoff_sec * 2) : 30;
						continue;
					}

					// Fallback for legacy IMAP servers without RFC 2177 IDLE capability: STATUS polling
					auto st = bm::imap_folder_status(
						acc.value(),
						watch->folder_id,
						watch->client->curl_opts,
						watch->cancel);
					if (!st)
					{
						if (!notified_disconnect)
						{
							emit(BM_WATCH_DISCONNECTED);
							notified_disconnect = true;
						}
					}
					else
					{
						notified_disconnect = false;
						if (!idle_state.initialized)
						{
							idle_state.last_uid_next = st.value().uid_next;
							idle_state.last_exists   = st.value().messages;
							idle_state.initialized   = true;
						}
						else if (st.value().uid_next > idle_state.last_uid_next ||
						         st.value().messages > idle_state.last_exists)
						{
							idle_state.last_uid_next = st.value().uid_next;
							idle_state.last_exists   = st.value().messages;
							emit(BM_WATCH_NEW_MAIL);
						}
						else if (st.value().messages != idle_state.last_exists)
						{
							idle_state.last_exists = st.value().messages;
							emit(BM_WATCH_FLAGS_CHANGED);
						}
					}

					sleep_cancelable(15000);
				}
			});

		*out_watch = watch;
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_folder_watch_stop(bm_watch_handle_t *watch)
	{
		if (!watch) return;
		bm_cancel_token_cancel(watch->cancel);
		if (watch->worker.joinable())
		{
			watch->worker.join();
		}
		bm_cancel_token_destroy(watch->cancel);
		delete watch;
	}

	namespace
	{
		void fill_c_local_draft(bm_local_draft_t &dst, const bm::LocalDraftRecord &src, bool include_attachments)
		{
			dst.draft_id         = bm::dup_cstr_optional(src.draft_id);
			dst.account_id       = bm::dup_cstr_optional(src.account_id);
			dst.to               = bm::dup_cstr_optional(src.to_raw);
			dst.cc               = bm::dup_cstr_optional(src.cc_raw);
			dst.bcc              = bm::dup_cstr_optional(src.bcc_raw);
			dst.subject          = bm::dup_cstr_optional(src.subject);
			dst.body             = bm::dup_cstr_optional(src.body_text);
			dst.format           = bm::dup_cstr_optional(src.format.empty() ? "markdown" : src.format);
			dst.in_reply_to      = bm::dup_cstr_optional(src.in_reply_to);
			dst.references       = bm::dup_cstr_optional(src.references_hdr);
			dst.updated_ms       = src.updated_ms;
			dst.attachment_count = src.attachment_count;
			dst.attachments      = nullptr;

			if (include_attachments && !src.attachments.empty())
			{
				auto *arr = new(std::nothrow) bm_local_draft_attachment_t[src.attachments.size()]{};
				if (arr)
				{
					for (size_t i = 0; i < src.attachments.size(); ++i)
					{
						const auto &a = src.attachments[i];
						arr[i].filename  = bm::dup_cstr_optional(a.filename);
						arr[i].mime_type = bm::dup_cstr_optional(a.mime_type);
						arr[i].data_len  = a.data.size();
						if (!a.data.empty())
						{
							arr[i].data = new(std::nothrow) uint8_t[a.data.size()];
							if (arr[i].data)
							{
								std::memcpy(arr[i].data, a.data.data(), a.data.size());
							}
							else
							{
								arr[i].data_len = 0;
							}
						}
					}
					dst.attachments      = arr;
					dst.attachment_count = src.attachments.size();
				}
			}
		}

		void free_c_local_draft_fields(bm_local_draft_t &d)
		{
			delete[] d.draft_id;
			delete[] d.account_id;
			delete[] d.to;
			delete[] d.cc;
			delete[] d.bcc;
			delete[] d.subject;
			delete[] d.body;
			delete[] d.format;
			delete[] d.in_reply_to;
			delete[] d.references;
			if (d.attachments)
			{
				for (size_t i = 0; i < d.attachment_count; ++i)
				{
					delete[] d.attachments[i].filename;
					delete[] d.attachments[i].mime_type;
					delete[] d.attachments[i].data;
				}
				delete[] d.attachments;
			}
			d = {};
		}
	} // namespace

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_save(
			bm_client_t *           client,
			const bm_local_draft_t *draft,
			char **                 out_draft_id,
			bm_error_t **           out_error
		)
	{
		if (out_draft_id) *out_draft_id = nullptr;
		if (out_error) *out_error = nullptr;
		if (!client || !draft)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "client or draft is NULL"));
			return BM_ERR_INVALID_ARG;
		}
		ClientOpGuard op(client);
		if (!op.acquired)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
			return BM_ERR_CANCELLED;
		}

		bm::LocalDraftRecord rec;
		if (draft->draft_id)    rec.draft_id       = draft->draft_id;
		if (draft->account_id)  rec.account_id     = draft->account_id;
		if (draft->to)          rec.to_raw         = draft->to;
		if (draft->cc)          rec.cc_raw         = draft->cc;
		if (draft->bcc)         rec.bcc_raw        = draft->bcc;
		if (draft->subject)     rec.subject        = draft->subject;
		if (draft->body)        rec.body_text      = draft->body;
		if (draft->format)      rec.format         = draft->format;
		if (draft->in_reply_to) rec.in_reply_to    = draft->in_reply_to;
		if (draft->references)  rec.references_hdr = draft->references;
		rec.updated_ms = draft->updated_ms;

		if (draft->attachments && draft->attachment_count > 0)
		{
			rec.attachments.reserve(draft->attachment_count);
			for (size_t i = 0; i < draft->attachment_count; ++i)
			{
				const auto &in = draft->attachments[i];
				bm::LocalDraftAttachmentRecord att;
				att.filename  = in.filename ? in.filename : "attachment.bin";
				att.mime_type = in.mime_type ? in.mime_type : "application/octet-stream";
				if (in.data && in.data_len > 0)
				{
					att.data.assign(in.data, in.data + in.data_len);
				}
				rec.attachments.push_back(std::move(att));
			}
		}

		auto res = client->storage.save_local_draft(rec);
		if (!res)
		{
			bm::set_out_error(out_error, res.error());
			return res.error().code;
		}
		if (out_draft_id)
		{
			*out_draft_id = bm::dup_cstr(res.value());
		}
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_list(
			bm_client_t *            client,
			const char *             account_id_or_null,
			bm_local_draft_list_t ** out_list,
			bm_error_t **            out_error
		)
	{
		if (out_list) *out_list = nullptr;
		if (out_error) *out_error = nullptr;
		if (!client || !out_list)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "client or out_list is NULL"));
			return BM_ERR_INVALID_ARG;
		}
		ClientOpGuard op(client);
		if (!op.acquired)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
			return BM_ERR_CANCELLED;
		}

		auto res = client->storage.list_local_drafts(account_id_or_null ? account_id_or_null : "");
		if (!res)
		{
			bm::set_out_error(out_error, res.error());
			return res.error().code;
		}

		auto *list = new(std::nothrow) bm_local_draft_list_t{};
		if (!list)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Out of memory"));
			return BM_ERR_INTERNAL;
		}
		if (!res.value().empty())
		{
			list->items = new(std::nothrow) bm_local_draft_t[res.value().size()]{};
			if (!list->items)
			{
				delete list;
				bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Out of memory"));
				return BM_ERR_INTERNAL;
			}
			list->count = res.value().size();
			for (size_t i = 0; i < res.value().size(); ++i)
			{
				fill_c_local_draft(list->items[i], res.value()[i], false);
			}
		}
		*out_list = list;
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_get(
			bm_client_t *       client,
			const char *        draft_id,
			bm_local_draft_t ** out_draft,
			bm_error_t **       out_error
		)
	{
		if (out_draft) *out_draft = nullptr;
		if (out_error) *out_error = nullptr;
		if (!client || !draft_id || !draft_id[0] || !out_draft)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
			return BM_ERR_INVALID_ARG;
		}
		ClientOpGuard op(client);
		if (!op.acquired)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
			return BM_ERR_CANCELLED;
		}

		auto res = client->storage.get_local_draft(draft_id);
		if (!res)
		{
			bm::set_out_error(out_error, res.error());
			return res.error().code;
		}
		if (!res.value().has_value())
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_NOT_FOUND, "Draft not found"));
			return BM_ERR_NOT_FOUND;
		}

		auto *d = new(std::nothrow) bm_local_draft_t{};
		if (!d)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Out of memory"));
			return BM_ERR_INTERNAL;
		}
		fill_c_local_draft(*d, *res.value(), true);
		*out_draft = d;
		return BM_OK;
	}

BURNMAIL_API bm_status_t BURNMAIL_CALL bm_local_draft_delete(
			bm_client_t *client,
			const char * draft_id,
			bm_error_t **out_error
		)
	{
		if (out_error) *out_error = nullptr;
		if (!client || !draft_id || !draft_id[0])
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid arguments"));
			return BM_ERR_INVALID_ARG;
		}
		ClientOpGuard op(client);
		if (!op.acquired)
		{
			bm::set_out_error(out_error, bm::Error::make(BM_ERR_CANCELLED, "Client is closing"));
			return BM_ERR_CANCELLED;
		}

		auto res = client->storage.delete_local_draft(draft_id);
		if (!res)
		{
			bm::set_out_error(out_error, res.error());
			return res.error().code;
		}
		return BM_OK;
	}

BURNMAIL_API void BURNMAIL_CALL bm_local_draft_free(bm_local_draft_t *draft)
	{
		if (!draft) return;
		free_c_local_draft_fields(*draft);
		delete draft;
	}

BURNMAIL_API void BURNMAIL_CALL bm_local_draft_list_free(bm_local_draft_list_t *list)
	{
		if (!list) return;
		if (list->items)
		{
			for (size_t i = 0; i < list->count; ++i)
			{
				free_c_local_draft_fields(list->items[i]);
			}
			delete[] list->items;
		}
		delete list;
	}
} // extern "C"
