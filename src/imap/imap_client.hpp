#pragma once

#include "burnmail/mail.h"
#include "core/account.hpp"
#include "core/curl_session.hpp"
#include "core/error_util.hpp"
#include "core/mime.hpp"
#include "storage/storage.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bm
{
	struct ImapFolderStatus
	{
		uint64_t uid_validity = 0;
		uint64_t uid_next     = 0;
		uint32_t messages     = 0;
		uint32_t unseen       = 0;
	};

	Result<void> imap_test_connection(
			const AccountData &      acc,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);

	Result<std::vector<FolderRecord> > imap_list_folders(
			const AccountData &      acc,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);

	Result<ImapFolderStatus> imap_folder_status(
			const AccountData &      acc,
			std::string_view         folder_id,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);

	Result<std::vector<uint64_t> > imap_search_uids(
			const AccountData &      acc,
			std::string_view         folder_id,
			uint64_t                 min_uid,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);

	Result<ParsedMimeMessage> imap_fetch_message(
			const AccountData &      acc,
			std::string_view         folder_id,
			std::string_view         uid,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		);

	Result<void> imap_set_flags(
			const AccountData &             acc,
			std::string_view                folder_id,
			const std::vector<std::string> &uids,
			uint32_t                        add_flags,
			uint32_t                        remove_flags,
			const CurlCommonOptions &       curl_opts,
			bm_cancel_token_t *             cancel
		);

	Result<void> imap_move_messages(
			const AccountData &             acc,
			std::string_view                src_folder_id,
			std::string_view                dst_folder_id,
			const std::vector<std::string> &uids,
			const CurlCommonOptions &       curl_opts,
			bm_cancel_token_t *             cancel
		);
} // namespace bm
