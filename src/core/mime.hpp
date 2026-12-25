#pragma once

#include "burnmail/mail.h"
#include "storage/storage.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bm
{
	struct ParsedMimeMessage
	{
		MessageRecord                                          record;
		std::unordered_map<std::string, std::vector<uint8_t> > attachment_payloads;
	};

	ParsedMimeMessage parse_rfc822_message(
		std::string_view raw,
		std::string_view message_uid);

	std::string build_rfc822_draft(const AddressRecord &from, const bm_draft_t &draft);

	std::string base64_encode(const uint8_t *data, size_t len, bool wrap_76 = false);

	std::vector<uint8_t> base64_decode(std::string_view input);
} // namespace bm
