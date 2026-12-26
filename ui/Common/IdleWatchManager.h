#pragma once

#include "burnmail/burnmail.h"

#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace BurnMail::UiCommon
{
	/**
	 * Lightweight cross-platform supervisor managing RFC 2177 IMAP IDLE
	 * (`bm_folder_watch_start` / `bm_folder_watch_stop`) for every connected
	 * account's INBOX across Windows (Fluent2/Fluent1/Aero/Metro) and Linux
	 * (QtBreeze/GnomeAdwaita) native UIs.
	 *
	 * Safe to destroy before `bm_client_destroy`; callbacks fire on background
	 * worker threads so UI consumers should post/dispatch to their UI loop.
	 */
	class IdleWatchManager
	{
	public:
		using EventCallback = std::function<void(
			const std::string &account_id,
			const std::string &folder_id,
			bm_watch_event_kind_t kind)>;

		IdleWatchManager() = default;
		~IdleWatchManager() { StopAll(); }

		IdleWatchManager(const IdleWatchManager &) = delete;
		IdleWatchManager &operator=(const IdleWatchManager &) = delete;

		void SetCallback(EventCallback cb)
		{
			std::lock_guard<std::mutex> lk(mu_);
			callback_ = std::move(cb);
		}

		void SyncAccounts(bm_client_t *client, const std::vector<std::string> &account_ids)
		{
			{
				std::lock_guard<std::mutex> lk(mu_);
				if (client_ == client && watched_ids_ == account_ids)
				{
					return;
				}
			}
			RestartForAccounts(client, account_ids);
		}

		void RestartForAccounts(bm_client_t *client, const std::vector<std::string> &account_ids)
		{
			StopAll();
			if (!client) return;

			std::vector<std::string> active_ids;
			for (const auto &acc_id : account_ids)
			{
				if (acc_id.empty()) continue;
				bm_watch_handle_t *wh  = nullptr;
				bm_error_t *       err = nullptr;
				bm_status_t        st  = bm_folder_watch_start(
					client,
					acc_id.c_str(),
					"INBOX",
					&IdleWatchManager::Trampoline,
					this,
					&wh,
					&err);
				bm_error_free(err);
				if (st == BM_OK && wh)
				{
					std::lock_guard<std::mutex> lk(mu_);
					watches_.emplace_back(wh);
					active_ids.push_back(acc_id);
				}
			}
			std::lock_guard<std::mutex> lk(mu_);
			client_      = client;
			watched_ids_ = std::move(active_ids);
		}

		void StopAll()
		{
			std::vector<bm_watch_handle_t *> to_stop;
			{
				std::lock_guard<std::mutex> lk(mu_);
				to_stop.swap(watches_);
				client_ = nullptr;
				watched_ids_.clear();
			}
			for (bm_watch_handle_t *wh : to_stop)
			{
				bm_folder_watch_stop(wh);
			}
		}

		[[nodiscard]] size_t ActiveCount() const
		{
			std::lock_guard<std::mutex> lk(mu_);
			return watches_.size();
		}

	private:
		static void BURNMAIL_CALL Trampoline(
			const char *          account_id,
			const char *          folder_id,
			bm_watch_event_kind_t event_kind,
			void *                user_data)
		{
			auto *self = static_cast<IdleWatchManager *>(user_data);
			if (!self || !account_id || !folder_id) return;

			EventCallback cb;
			{
				std::lock_guard<std::mutex> lk(self->mu_);
				// Coalesce rapid burst events (e.g., 5 messages arriving together) within 400ms
				auto now = std::chrono::steady_clock::now();
				std::string key = std::string(account_id) + ":" + std::to_string(static_cast<int>(event_kind));
				auto it = self->last_emit_.find(key);
				if (it != self->last_emit_.end() &&
				    std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count() < 400)
				{
					return;
				}
				self->last_emit_[key] = now;
				cb = self->callback_;
			}
			if (cb) cb(account_id, folder_id, event_kind);
		}

		mutable std::mutex                                              mu_;
		EventCallback                                                   callback_;
		bm_client_t *                                                   client_ = nullptr;
		std::vector<std::string>                                        watched_ids_;
		std::vector<bm_watch_handle_t *>                                watches_;
		std::unordered_map<std::string, std::chrono::steady_clock::time_point> last_emit_;
	};
} // namespace BurnMail::UiCommon
