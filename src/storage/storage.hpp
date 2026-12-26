#pragma once

#include "burnmail/client.h"
#include "burnmail/mail.h"
#include "core/error_util.hpp"

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;

namespace bm
{
	struct AddressRecord
	{
		std::string display_name;
		std::string email;
	};

	struct AttachmentMetaRecord
	{
		std::string part_id;
		std::string filename;
		std::string mime_type;
		std::string content_id;
		uint64_t    size_bytes = 0;
		bool        is_inline  = false;
	};

	struct FolderRecord
	{
		std::string      folder_id;
		std::string      display_name;
		std::string      delimiter;
		bm_folder_role_t role            = BM_FOLDER_CUSTOM;
		uint32_t         total_count     = 0;
		uint32_t         unread_count    = 0;
		uint64_t         uid_validity    = 0;
		uint64_t         last_synced_uid = 0;
	};

	struct MessageRecord
	{
		std::string                       account_id;
		std::string                       folder_id;
		std::string                       message_uid;
		std::string                       message_id;
		std::string                       thread_id;
		std::string                       subject;
		std::string                       snippet;
		AddressRecord                     from;
		std::vector<AddressRecord>        to;
		std::vector<AddressRecord>        cc;
		std::vector<AddressRecord>        reply_to;
		int64_t                           date_ms         = 0;
		uint32_t                          flags           = 0;
		uint64_t                          size_bytes      = 0;
		bool                              has_attachments = false;
		std::string                       body_plain;
		std::string                       body_html;
		std::vector<AttachmentMetaRecord> attachments;
		bool                              body_fetched = false;
	};

	struct LocalDraftAttachmentRecord
	{
		std::string          filename;
		std::string          mime_type;
		std::vector<uint8_t> data;
	};

	struct LocalDraftRecord
	{
		std::string                             draft_id;
		std::string                             account_id;
		std::string                             to_raw;
		std::string                             cc_raw;
		std::string                             bcc_raw;
		std::string                             subject;
		std::string                             body_text;
		std::string                             format = "markdown";
		std::string                             in_reply_to;
		std::string                             references_hdr;
		int64_t                                 updated_ms       = 0;
		size_t                                  attachment_count = 0;
		std::vector<LocalDraftAttachmentRecord> attachments;
	};

	class Storage
	{
	public:
		Storage() = default;

		~Storage();

		Storage(const Storage &) = delete;

		Storage &operator=(const Storage &) = delete;

		Result<void> open(std::string_view db_path);

		void close();

		Result<void> upsert_account_meta(
				std::string_view   account_id,
				std::string_view   email,
				std::string_view   display_name,
				bm_provider_kind_t provider,
				bm_auth_kind_t     auth_kind
			);

		Result<void> remove_account(std::string_view account_id);

		Result<void> upsert_folders(
			std::string_view                 account_id,
			const std::vector<FolderRecord> &folders);

		Result<std::vector<FolderRecord> > list_folders(std::string_view account_id);

		Result<std::optional<FolderRecord> > get_folder(
			std::string_view account_id,
			std::string_view folder_id);

		Result<void> update_folder_sync_state(
				std::string_view account_id,
				std::string_view folder_id,
				uint64_t         uid_validity,
				uint64_t         last_synced_uid
			);

		Result<void> upsert_message(
			std::string_view     account_id,
			std::string_view     folder_id,
			const MessageRecord &msg);

		Result<std::vector<MessageRecord> > query_messages(
				std::string_view account_id,
				std::string_view folder_id,
				std::string_view search_query,
				uint32_t         offset,
				uint32_t         limit
			);

		Result<std::vector<MessageRecord> > query_unified_messages(
				bm_folder_role_t role,
				std::string_view search_query,
				uint32_t         offset,
				uint32_t         limit
			);

		Result<std::optional<MessageRecord> > get_message(
				std::string_view account_id,
				std::string_view folder_id,
				std::string_view message_uid
			);

		Result<void> update_message_flags(
				std::string_view                account_id,
				std::string_view                folder_id,
				const std::vector<std::string> &uids,
				uint32_t                        add_flags,
				uint32_t                        remove_flags
			);

		Result<void> delete_messages(
				std::string_view                account_id,
				std::string_view                folder_id,
				const std::vector<std::string> &uids
			);

		/* Offline local drafts (SQLite-persisted, independent of remote sync) */
		Result<std::string> save_local_draft(const LocalDraftRecord &draft);

		Result<std::vector<LocalDraftRecord> > list_local_drafts(std::string_view account_id);

		Result<std::optional<LocalDraftRecord> > get_local_draft(std::string_view draft_id);

		Result<void> delete_local_draft(std::string_view draft_id);

	private:
		Result<void> exec_sql(const char *sql);

		Error last_sqlite_error(std::string_view context) const;

		mutable std::mutex mutex_;
		sqlite3 *          db_ = nullptr;
	};
} // namespace bm
