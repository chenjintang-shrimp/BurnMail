#include "imap/imap_client.hpp"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace bm
{
	namespace
	{
		size_t imap_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
		{
			auto * out   = static_cast<std::string *>(userdata);
			size_t total = size * nmemb;
			out->append(ptr, total);
			return total;
		}

		std::string build_imap_base_url(const EndpointData &ep)
		{
			std::string scheme = (ep.security == BM_SECURITY_IMPLICIT_TLS)
				                     ? "imaps"
				                     : "imap";
			return scheme + "://" + ep.host + ":" + std::to_string(ep.port);
		}

		std::string quote_imap_string(std::string_view s)
		{
			std::string out;
			out.reserve(s.size() + 2);
			out.push_back('"');
			for (char c: s)
			{
				if (c == '\\' || c == '"')
				{
					out.push_back('\\');
				}
				out.push_back(c);
			}
			out.push_back('"');
			return out;
		}

		std::string encode_mailbox_path(std::string_view folder_id)
		{
			// Percent-encode folder name while keeping '/' separators for libcurl IMAP URLs
			std::string out;
			size_t      start = 0;
			while (start <= folder_id.size())
			{
				size_t slash = folder_id.find('/', start);
				if (slash == std::string_view::npos) slash = folder_id.size();
				if (start > 0) out.push_back('/');
				out += url_encode(folder_id.substr(start, slash - start));
				if (slash == folder_id.size()) break;
				start = slash + 1;
			}
			return out;
		}

		Result<std::string> run_imap_command(
				const AccountData &      acc,
				const std::string &      url,
				const std::string &      custom_request,
				const CurlCommonOptions &curl_opts,
				bm_cancel_token_t *      cancel
			)
		{
			if (is_cancelled(cancel))
			{
				return Error::make(BM_ERR_CANCELLED, "Operation cancelled");
			}
			if (acc.imap.host.empty())
			{
				return Error::make(BM_ERR_INVALID_ARG, "IMAP host is empty");
			}

			CurlEasy easy;
			if (!easy)
			{
				return Error::make(
					BM_ERR_OUT_OF_MEMORY,
					"Failed to initialize CURL handle");
			}

			char errbuf[CURL_ERROR_SIZE]{};
			apply_curl_common_options(easy.get(), curl_opts, url, cancel, errbuf);
			apply_mail_auth(easy.get(), acc, acc.imap.security);

			std::string response;
			curl_easy_setopt(easy.get(), CURLOPT_URL, url.c_str());
			if (!custom_request.empty())
			{
				curl_easy_setopt(
					easy.get(),
					CURLOPT_CUSTOMREQUEST,
					custom_request.c_str());
			}
			curl_easy_setopt(easy.get(), CURLOPT_WRITEFUNCTION, imap_write_cb);
			curl_easy_setopt(easy.get(), CURLOPT_WRITEDATA, &response);

			CURLcode res = curl_easy_perform(easy.get());
			if (res != CURLE_OK)
			{
				std::string msg = errbuf[0] != '\0'
					                  ? std::string(errbuf)
					                  : std::string(curl_easy_strerror(res));
				return Error::make(
					map_curl_status(res),
					"IMAP command failed: " + msg,
					static_cast<int32_t>(res));
			}
			return response;
		}

		std::string to_lower_str(std::string_view sv)
		{
			std::string out;
			out.reserve(sv.size());
			for (unsigned char c: sv) out.push_back(static_cast<char>(std::tolower(c)));
			return out;
		}

		void append_utf8(std::string &out, uint32_t cp)
		{
			if (cp <= 0x7Fu)
			{
				out.push_back(static_cast<char>(cp));
			}
			else if (cp <= 0x7FFu)
			{
				out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
				out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
			}
			else if (cp <= 0xFFFFu)
			{
				out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
				out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
				out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
			}
			else
			{
				out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
				out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
				out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
				out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
			}
		}

		// RFC 3501 Section 5.1.3 Modified UTF-7 mailbox name decoder
		std::string decode_modified_utf7(std::string_view input)
		{
			auto b64_val = [](unsigned char c) -> int
			{
				if (c >= 'A' && c <= 'Z') return c - 'A';
				if (c >= 'a' && c <= 'z') return c - 'a' + 26;
				if (c >= '0' && c <= '9') return c - '0' + 52;
				if (c == '+') return 62;
				if (c == ',') return 63;
				return -1;
			};

			std::string out;
			out.reserve(input.size());
			for (size_t i = 0; i < input.size();)
			{
				if (input[i] != '&')
				{
					out.push_back(input[i++]);
					continue;
				}
				++i;
				if (i < input.size() && input[i] == '-')
				{
					out.push_back('&');
					++i;
					continue;
				}
				size_t end = input.find('-', i);
				if (end == std::string_view::npos)
				{
					out.push_back('&');
					out.append(input.substr(i));
					break;
				}
				std::string_view chunk = input.substr(i, end - i);
				i = end + 1;

				std::vector<uint8_t> bytes;
				uint32_t acc = 0;
				int bits = 0;
				for (unsigned char c: chunk)
				{
					int v = b64_val(c);
					if (v < 0) continue;
					acc = (acc << 6) | static_cast<uint32_t>(v);
					bits += 6;
					if (bits >= 8)
					{
						bits -= 8;
						bytes.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
					}
				}
				for (size_t b = 0; b + 1 < bytes.size(); b += 2)
				{
					uint16_t u1 = static_cast<uint16_t>((bytes[b] << 8) | bytes[b + 1]);
					if (u1 >= 0xD800u && u1 <= 0xDBFFu && b + 3 < bytes.size())
					{
						uint16_t u2 = static_cast<uint16_t>((bytes[b + 2] << 8) | bytes[b + 3]);
						if (u2 >= 0xDC00u && u2 <= 0xDFFFu)
						{
							uint32_t cp = 0x10000u + ((static_cast<uint32_t>(u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
							append_utf8(out, cp);
							b += 2;
							continue;
						}
					}
					append_utf8(out, u1);
				}
			}
			return out;
		}

		bm_folder_role_t detect_folder_role(std::string_view attrs, std::string_view name)
		{
			std::string a = to_lower_str(attrs);
			std::string n = to_lower_str(name);
			if (a.find("\\inbox") != std::string::npos || n == "inbox") return
					BM_FOLDER_INBOX;
			if (a.find("\\sent") != std::string::npos) return BM_FOLDER_SENT;
			if (a.find("\\drafts") != std::string::npos) return BM_FOLDER_DRAFTS;
			if (a.find("\\trash") != std::string::npos) return BM_FOLDER_TRASH;
			if (a.find("\\junk") != std::string::npos || a.find("\\spam") !=
				std::string::npos) return BM_FOLDER_JUNK;
			if (a.find("\\archive") != std::string::npos) return BM_FOLDER_ARCHIVE;
			if (a.find("\\all") != std::string::npos) return BM_FOLDER_ALL;
			return BM_FOLDER_CUSTOM;
		}

		uint32_t parse_imap_flags(std::string_view raw)
		{
			std::string lower = to_lower_str(raw);
			uint32_t    flags = BM_FLAG_NONE;
			if (lower.find("\\seen") != std::string::npos) flags |= BM_FLAG_SEEN;
			if (lower.find("\\flagged") != std::string::npos) flags |= BM_FLAG_FLAGGED;
			if (lower.find("\\answered") != std::string::npos) flags |= BM_FLAG_ANSWERED;
			if (lower.find("\\draft") != std::string::npos) flags |= BM_FLAG_DRAFT;
			if (lower.find("\\deleted") != std::string::npos) flags |= BM_FLAG_DELETED;
			return flags;
		}

		std::string format_imap_flags(uint32_t flags)
		{
			std::string out;
			auto        add = [&](const char *f)
			{
				if (!out.empty()) out.push_back(' ');
				out += f;
			};
			if (flags & BM_FLAG_SEEN) add("\\Seen");
			if (flags & BM_FLAG_FLAGGED) add("\\Flagged");
			if (flags & BM_FLAG_ANSWERED) add("\\Answered");
			if (flags & BM_FLAG_DRAFT) add("\\Draft");
			if (flags & BM_FLAG_DELETED) add("\\Deleted");
			return "(" + out + ")";
		}

		std::string join_uids(const std::vector<std::string> &uids)
		{
			std::string out;
			for (size_t i = 0; i < uids.size(); ++i)
			{
				if (i > 0) out.push_back(',');
				out += uids[i];
			}
			return out;
		}
	} // namespace

	Result<void> imap_test_connection(
			const AccountData &      acc,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		std::string url = build_imap_base_url(acc.imap) + "/";
		auto        res = run_imap_command(acc, url, "NOOP", curl_opts, cancel);
		if (!res) return res.error();
		return {};
	}

	Result<std::vector<FolderRecord> > imap_list_folders(
			const AccountData &      acc,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		std::string url = build_imap_base_url(acc.imap) + "/";
		auto res = run_imap_command(acc, url, "LIST \"\" \"*\"", curl_opts, cancel);
		if (!res) return res.error();

		std::vector<FolderRecord> folders;
		std::istringstream        iss(res.value());
		std::string               line;
		while (std::getline(iss, line))
		{
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.rfind("* LIST ", 0) != 0) continue;

			size_t lp = line.find('(');
			size_t rp = line.find(')', lp);
			if (lp == std::string::npos || rp == std::string::npos) continue;
			std::string attrs = line.substr(lp + 1, rp - lp - 1);
			if (to_lower_str(attrs).find("\\noselect") != std::string::npos)
			{
				continue;
			}

			size_t pos = rp + 1;
			while (pos < line.size() && line[pos] == ' ') ++pos;

			// Parse hierarchy delimiter ("/" or NIL)
			std::string delim = "/";
			if (pos < line.size() && line[pos] == '"')
			{
				size_t end_q = line.find('"', pos + 1);
				if (end_q != std::string::npos)
				{
					delim = line.substr(pos + 1, end_q - pos - 1);
					pos   = end_q + 1;
				}
			}
			else if (line.substr(pos, 3) == "NIL")
			{
				delim.clear();
				pos += 3;
			}

			while (pos < line.size() && line[pos] == ' ') ++pos;
			if (pos >= line.size()) continue;

			std::string name = line.substr(pos);
			if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
			{
				name = name.substr(1, name.size() - 2);
			}
			if (name.empty()) continue;

			FolderRecord rec;
			rec.folder_id = name;
			rec.delimiter = delim;
			rec.role      = detect_folder_role(attrs, name);

			std::string leaf = name;
			if (!delim.empty())
			{
				size_t last_sep = name.rfind(delim);
				if (last_sep != std::string::npos)
				{
					leaf = name.substr(last_sep + delim.size());
				}
			}
			rec.display_name = decode_modified_utf7(leaf);
			folders.push_back(std::move(rec));
		}

		return folders;
	}

	Result<ImapFolderStatus> imap_folder_status(
			const AccountData &      acc,
			std::string_view         folder_id,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		std::string url = build_imap_base_url(acc.imap) + "/";
		std::string cmd = "STATUS " + quote_imap_string(folder_id) +
				" (MESSAGES UNSEEN UIDVALIDITY UIDNEXT)";
		auto res = run_imap_command(acc, url, cmd, curl_opts, cancel);
		if (!res) return res.error();

		ImapFolderStatus st{};
		size_t           lp = res.value().find('(');
		size_t           rp = res.value().rfind(')');
		if (lp != std::string::npos && rp != std::string::npos && rp > lp)
		{
			std::istringstream iss(res.value().substr(lp + 1, rp - lp - 1));
			std::string        key;
			uint64_t           val = 0;
			while (iss >> key >> val)
			{
				std::string k = to_lower_str(key);
				if (k == "messages") st.messages = static_cast<uint32_t>(val);
				else if (k == "unseen") st.unseen = static_cast<uint32_t>(val);
				else if (k == "uidvalidity") st.uid_validity = val;
				else if (k == "uidnext") st.uid_next = val;
			}
		}
		return st;
	}

	Result<std::vector<uint64_t> > imap_search_uids(
			const AccountData &      acc,
			std::string_view         folder_id,
			uint64_t                 min_uid,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		std::string url = build_imap_base_url(acc.imap) + "/" + encode_mailbox_path(
			folder_id);
		std::string cmd = (min_uid > 0)
			                  ? ("UID SEARCH UID " + std::to_string(min_uid) + ":*")
			                  : "UID SEARCH ALL";
		auto res = run_imap_command(acc, url, cmd, curl_opts, cancel);
		if (!res) return res.error();

		std::vector<uint64_t> uids;
		std::istringstream    iss(res.value());
		std::string           line;
		while (std::getline(iss, line))
		{
			if (line.rfind("* SEARCH", 0) != 0) continue;
			std::istringstream ls(line.substr(8));
			uint64_t           uid = 0;
			while (ls >> uid)
			{
				if (uid >= min_uid)
				{
					uids.push_back(uid);
				}
			}
		}
		std::sort(uids.begin(), uids.end());
		return uids;
	}

	Result<ParsedMimeMessage> imap_fetch_message(
			const AccountData &      acc,
			std::string_view         folder_id,
			std::string_view         uid,
			const CurlCommonOptions &curl_opts,
			bm_cancel_token_t *      cancel
		)
	{
		// 1. Fetch flags
		std::string folder_url = build_imap_base_url(acc.imap) + "/" +
				encode_mailbox_path(folder_id);
		auto flags_res = run_imap_command(
			acc,
			folder_url,
			"UID FETCH " + std::string(uid) + " (FLAGS)",
			curl_opts,
			cancel);
		uint32_t flags = BM_FLAG_NONE;
		if (flags_res)
		{
			flags = parse_imap_flags(flags_res.value());
		}

		// 2. Fetch raw RFC822 message via libcurl native IMAP UID URL
		std::string msg_url = folder_url + "/;UID=" + std::string(uid);
		auto        raw_res = run_imap_command(acc, msg_url, "", curl_opts, cancel);
		if (!raw_res) return raw_res.error();

		auto parsed         = parse_rfc822_message(raw_res.value(), uid);
		parsed.record.flags = flags;
		return parsed;
	}

	Result<void> imap_set_flags(
			const AccountData &             acc,
			std::string_view                folder_id,
			const std::vector<std::string> &uids,
			uint32_t                        add_flags,
			uint32_t                        remove_flags,
			const CurlCommonOptions &       curl_opts,
			bm_cancel_token_t *             cancel
		)
	{
		if (uids.empty()) return {};
		std::string folder_url = build_imap_base_url(acc.imap) + "/" +
				encode_mailbox_path(folder_id);
		std::string uid_set = join_uids(uids);

		if (add_flags != BM_FLAG_NONE)
		{
			std::string cmd = "UID STORE " + uid_set + " +FLAGS.SILENT " +
					format_imap_flags(add_flags);
			auto res = run_imap_command(acc, folder_url, cmd, curl_opts, cancel);
			if (!res) return res.error();
		}
		if (remove_flags != BM_FLAG_NONE)
		{
			std::string cmd = "UID STORE " + uid_set + " -FLAGS.SILENT " +
					format_imap_flags(remove_flags);
			auto res = run_imap_command(acc, folder_url, cmd, curl_opts, cancel);
			if (!res) return res.error();
		}
		return {};
	}

	Result<void> imap_move_messages(
			const AccountData &             acc,
			std::string_view                src_folder_id,
			std::string_view                dst_folder_id,
			const std::vector<std::string> &uids,
			const CurlCommonOptions &       curl_opts,
			bm_cancel_token_t *             cancel
		)
	{
		if (uids.empty()) return {};
		std::string folder_url = build_imap_base_url(acc.imap) + "/" +
				encode_mailbox_path(src_folder_id);
		std::string uid_set    = join_uids(uids);
		std::string quoted_dst = quote_imap_string(dst_folder_id);

		// Try RFC 6851 UID MOVE first
		auto move_res = run_imap_command(
			acc,
			folder_url,
			"UID MOVE " + uid_set + " " + quoted_dst,
			curl_opts,
			cancel);
		if (move_res) return {};

		// Fallback: UID COPY + mark \Deleted + EXPUNGE
		auto copy_res = run_imap_command(
			acc,
			folder_url,
			"UID COPY " + uid_set + " " + quoted_dst,
			curl_opts,
			cancel);
		if (!copy_res) return copy_res.error();

		auto del_res = imap_set_flags(
			acc,
			src_folder_id,
			uids,
			BM_FLAG_DELETED,
			BM_FLAG_NONE,
			curl_opts,
			cancel);
		if (!del_res) return del_res.error();

		auto exp_res = run_imap_command(acc, folder_url, "EXPUNGE", curl_opts, cancel);
		if (!exp_res) return exp_res.error();
		return {};
	}
} // namespace bm
