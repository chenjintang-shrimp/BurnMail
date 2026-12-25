#include "core/mime.hpp"

#include <openssl/rand.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <sstream>

namespace bm
{
	namespace
	{
		std::string trim_sv(std::string_view sv)
		{
			size_t s = 0;
			while (s < sv.size() && std::isspace(static_cast<unsigned char>(sv[s]))) ++s;
			size_t e = sv.size();
			while (e > s && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
			return std::string(sv.substr(s, e - s));
		}

		std::string to_lower_ascii(std::string_view sv)
		{
			std::string out;
			out.reserve(sv.size());
			for (unsigned char c: sv)
			{
				out.push_back(static_cast<char>(std::tolower(c)));
			}
			return out;
		}

		int hex_val(char c)
		{
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			return -1;
		}

		std::string decode_quoted_printable(
			std::string_view in,
			bool             underscore_as_space = false)
		{
			std::string out;
			out.reserve(in.size());
			for (size_t i = 0; i < in.size(); ++i)
			{
				char c = in[i];
				if (underscore_as_space && c == '_')
				{
					out.push_back(' ');
				}
				else if (c == '=' && i + 2 < in.size())
				{
					if (in[i + 1] == '\r' && in[i + 2] == '\n')
					{
						i += 2;
					}
					else
					{
						int hi = hex_val(in[i + 1]);
						int lo = hex_val(in[i + 2]);
						if (hi >= 0 && lo >= 0)
						{
							out.push_back(static_cast<char>((hi << 4) | lo));
							i += 2;
						}
						else
						{
							out.push_back(c);
						}
					}
				}
				else if (c == '=' && i + 1 < in.size() && in[i + 1] == '\n')
				{
					++i;
				}
				else
				{
					out.push_back(c);
				}
			}
			return out;
		}

		std::string decode_rfc2047(std::string_view input)
		{
			std::string out;
			size_t      pos = 0;
			while (pos < input.size())
			{
				size_t start = input.find("=?", pos);
				if (start == std::string_view::npos)
				{
					out.append(input.substr(pos));
					break;
				}
				out.append(input.substr(pos, start - pos));
				size_t q1 = input.find('?', start + 2);
				if (q1 == std::string_view::npos)
				{
					out.append(input.substr(start));
					break;
				}
				size_t q2 = input.find('?', q1 + 1);
				if (q2 == std::string_view::npos)
				{
					out.append(input.substr(start));
					break;
				}
				size_t end = input.find("?=", q2 + 1);
				if (end == std::string_view::npos)
				{
					out.append(input.substr(start));
					break;
				}
				char enc = static_cast<char>(std::toupper(
					static_cast<unsigned char>(input[q1 + 1])));
				std::string_view payload = input.substr(q2 + 1, end - (q2 + 1));
				if (enc == 'B')
				{
					auto bytes = base64_decode(payload);
					out.append(
						reinterpret_cast<const char *>(bytes.data()),
						bytes.size());
				}
				else if (enc == 'Q')
				{
					out.append(decode_quoted_printable(payload, true));
				}
				else
				{
					out.append(payload);
				}
				pos       = end + 2;
				// Skip linear whitespace between adjacent encoded-words
				size_t ws = pos;
				while (ws < input.size() && (input[ws] == ' ' || input[ws] == '\t')) ++ws;
				if (ws + 1 < input.size() && input[ws] == '=' && input[ws + 1] == '?')
				{
					pos = ws;
				}
			}
			return out;
		}

		struct HeaderMap
		{
			std::unordered_map<std::string, std::string> values;

			[[nodiscard]] std::string get(std::string_view lower_name) const
			{
				auto it = values.find(std::string(lower_name));
				return it != values.end() ? it->second : std::string{};
			}
		};

		std::pair<HeaderMap, std::string_view> split_headers_and_body(
			std::string_view raw)
		{
			size_t sep     = raw.find("\r\n\r\n");
			size_t sep_len = 4;
			if (sep == std::string_view::npos)
			{
				sep     = raw.find("\n\n");
				sep_len = 2;
			}
			std::string_view header_block = (sep == std::string_view::npos)
				                                ? raw
				                                : raw.substr(0, sep);
			std::string_view body_block = (sep == std::string_view::npos)
				                              ? std::string_view{}
				                              : raw.substr(sep + sep_len);

			HeaderMap   map;
			std::string current_name;
			std::string current_val;
			auto        flush = [&]()
			{
				if (!current_name.empty())
				{
					std::string key = to_lower_ascii(trim_sv(current_name));
					std::string val = trim_sv(current_val);
					if (!map.values.contains(key))
					{
						map.values.emplace(std::move(key), std::move(val));
					}
				}
				current_name.clear();
				current_val.clear();
			};

			size_t pos = 0;
			while (pos < header_block.size())
			{
				size_t nl = header_block.find('\n', pos);
				if (nl == std::string_view::npos) nl = header_block.size();
				std::string_view line = header_block.substr(pos, nl - pos);
				if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
				pos = (nl < header_block.size()) ? nl + 1 : nl;

				if (!line.empty() && (line[0] == ' ' || line[0] == '\t'))
				{
					if (!current_name.empty())
					{
						current_val.push_back(' ');
						current_val.append(trim_sv(line));
					}
				}
				else
				{
					flush();
					size_t colon = line.find(':');
					if (colon != std::string_view::npos)
					{
						current_name = std::string(line.substr(0, colon));
						current_val  = trim_sv(line.substr(colon + 1));
					}
				}
			}
			flush();
			return {std::move(map), body_block};
		}

		std::string extract_header_param(
			std::string_view header_val,
			std::string_view param_name)
		{
			std::string target = to_lower_ascii(param_name) + "=";
			std::string lower  = to_lower_ascii(header_val);
			size_t      pos    = lower.find(target);
			if (pos == std::string::npos) return {};
			size_t val_start = pos + target.size();
			while (val_start < header_val.size() && std::isspace(
				static_cast<unsigned char>(header_val[val_start])))
			{
				++val_start;
			}
			if (val_start >= header_val.size()) return {};
			if (header_val[val_start] == '"')
			{
				size_t end = header_val.find('"', val_start + 1);
				if (end == std::string_view::npos) end = header_val.size();
				return std::string(
					header_val.substr(val_start + 1, end - (val_start + 1)));
			}
			size_t end = header_val.find(';', val_start);
			if (end == std::string_view::npos) end = header_val.size();
			return trim_sv(header_val.substr(val_start, end - val_start));
		}

		std::string percent_decode(std::string_view s)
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
				if (s[i] == '%' && i + 2 < s.size())
				{
					int hi = hex(s[i + 1]);
					int lo = hex(s[i + 2]);
					if (hi >= 0 && lo >= 0)
					{
						out.push_back(static_cast<char>((hi << 4) | lo));
						i += 2;
						continue;
					}
				}
				out.push_back(s[i]);
			}
			return out;
		}

		std::string percent_encode_rfc2231(std::string_view s)
		{
			static constexpr char kHex[] = "0123456789ABCDEF";
			std::string out;
			out.reserve(s.size() * 2);
			for (unsigned char c : s)
			{
				bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
					|| c == '-' || c == '_' || c == '.' || c == '~';
				if (safe)
				{
					out.push_back(static_cast<char>(c));
				}
				else
				{
					out.push_back('%');
					out.push_back(kHex[(c >> 4) & 0x0F]);
					out.push_back(kHex[c & 0x0F]);
				}
			}
			return out;
		}

		std::string decode_rfc2231_value(std::string_view raw)
		{
			// Format: charset'language'percent-encoded-value (e.g. UTF-8''%E6%B5%8B%E8%AF%95.pdf)
			size_t q1 = raw.find('\'');
			if (q1 != std::string_view::npos)
			{
				size_t q2 = raw.find('\'', q1 + 1);
				if (q2 != std::string_view::npos)
				{
					return percent_decode(raw.substr(q2 + 1));
				}
			}
			return percent_decode(raw);
		}

		std::string extract_filename_param(std::string_view header_val, std::string_view base_name)
		{
			// 1. RFC 2231 single extended param: filename*=UTF-8''...
			std::string star_val = extract_header_param(header_val, std::string(base_name) + "*");
			if (!star_val.empty())
			{
				return decode_rfc2231_value(star_val);
			}

			// 2. RFC 2231 continuation params: filename*0*=...; filename*1*=... (or filename*0=...)
			std::string joined;
			bool        any_encoded = false;
			for (int idx = 0; idx < 32; ++idx)
			{
				std::string k_enc = std::string(base_name) + "*" + std::to_string(idx) + "*";
				std::string v = extract_header_param(header_val, k_enc);
				if (!v.empty())
				{
					any_encoded = true;
					joined += v;
					continue;
				}
				std::string k_plain = std::string(base_name) + "*" + std::to_string(idx);
				v = extract_header_param(header_val, k_plain);
				if (!v.empty())
				{
					joined += v;
					continue;
				}
				break;
			}
			if (!joined.empty())
			{
				return any_encoded ? decode_rfc2231_value(joined) : decode_rfc2047(joined);
			}

			// 3. Standard quoted/RFC 2047 param: filename="..."
			return decode_rfc2047(extract_header_param(header_val, base_name));
		}

		AddressRecord parse_single_address(std::string_view raw)
		{
			AddressRecord rec;
			std::string   decoded = decode_rfc2047(trim_sv(raw));
			size_t        lt      = decoded.find('<');
			size_t        gt      = decoded.find('>');
			if (lt != std::string::npos && gt != std::string::npos && gt > lt)
			{
				rec.email        = trim_sv(decoded.substr(lt + 1, gt - lt - 1));
				std::string name = trim_sv(decoded.substr(0, lt));
				if (name.size() >= 2 && name.front() == '"' && name.back() == '"')
				{
					name = name.substr(1, name.size() - 2);
				}
				rec.display_name = std::move(name);
			}
			else
			{
				rec.email = std::move(decoded);
			}
			return rec;
		}

		std::vector<AddressRecord> parse_address_list(std::string_view raw)
		{
			std::vector<AddressRecord> out;
			if (raw.empty()) return out;
			bool   in_quotes = false;
			size_t start     = 0;
			for (size_t i = 0; i <= raw.size(); ++i)
			{
				if (i < raw.size() && raw[i] == '"')
				{
					in_quotes = !in_quotes;
				}
				else if (i == raw.size() || (!in_quotes && raw[i] == ','))
				{
					std::string_view part = raw.substr(start, i - start);
					auto             addr = parse_single_address(part);
					if (!addr.email.empty())
					{
						out.push_back(std::move(addr));
					}
					start = i + 1;
				}
			}
			return out;
		}

		int64_t parse_rfc2822_date_ms(std::string_view raw)
		{
			// Minimal RFC 2822 date parser: "Tue, 24 Dec 2026 22:34:03 +0800"
			if (raw.empty()) return 0;
			static constexpr const char *kMonths[12] = {
				"jan",
				"feb",
				"mar",
				"apr",
				"may",
				"jun",
				"jul",
				"aug",
				"sep",
				"oct",
				"nov",
				"dec"
			};
			size_t           comma = raw.find(',');
			std::string_view s     = (comma != std::string_view::npos)
				                         ? raw.substr(comma + 1)
				                         : raw;
			std::istringstream iss{std::string(s)};
			int                day = 0, year = 0, hour = 0, min = 0, sec = 0;
			std::string        mon_str, time_str, tz_str;
			if (!(iss >> day >> mon_str >> year >> time_str))
			{
				return 0;
			}
			iss >> tz_str;

			int         month     = -1;
			std::string mon_lower = to_lower_ascii(mon_str);
			for (int i = 0; i < 12; ++i)
			{
				if (mon_lower.rfind(kMonths[i], 0) == 0)
				{
					month = i;
					break;
				}
			}
			if (month < 0) return 0;
			if (std::sscanf(time_str.c_str(), "%d:%d:%d", &hour, &min, &sec) < 2)
			{
				return 0;
			}

			std::tm tm_val{};
			tm_val.tm_year = year - 1900;
			tm_val.tm_mon  = month;
			tm_val.tm_mday = day;
			tm_val.tm_hour = hour;
			tm_val.tm_min  = min;
			tm_val.tm_sec  = sec;

			#if defined(_WIN32)
			std::time_t utc = _mkgmtime(&tm_val);
			#else
			std::time_t utc = timegm(&tm_val);
			#endif
			if (utc == static_cast<std::time_t>(-1)) return 0;

			int tz_offset_sec = 0;
			if (tz_str.size() >= 5 && (tz_str[0] == '+' || tz_str[0] == '-'))
			{
				int sign      = (tz_str[0] == '-') ? -1 : 1;
				int tzh       = (tz_str[1] - '0') * 10 + (tz_str[2] - '0');
				int tzm       = (tz_str[3] - '0') * 10 + (tz_str[4] - '0');
				tz_offset_sec = sign * (tzh * 3600 + tzm * 60);
			}
			return (static_cast<int64_t>(utc) - tz_offset_sec) * 1000;
		}

		std::string decode_transfer(std::string_view body, std::string_view encoding)
		{
			std::string enc = to_lower_ascii(trim_sv(encoding));
			if (enc == "base64")
			{
				auto bytes = base64_decode(body);
				return std::string(
					reinterpret_cast<const char *>(bytes.data()),
					bytes.size());
			}
			if (enc == "quoted-printable")
			{
				return decode_quoted_printable(body, false);
			}
			return std::string(body);
		}

		std::vector<uint8_t> decode_transfer_bytes(
			std::string_view body,
			std::string_view encoding)
		{
			std::string enc = to_lower_ascii(trim_sv(encoding));
			if (enc == "base64")
			{
				return base64_decode(body);
			}
			std::string decoded = (enc == "quoted-printable")
				                      ? decode_quoted_printable(body, false)
				                      : std::string(body);
			return std::vector<uint8_t>(decoded.begin(), decoded.end());
		}

		void walk_mime_part(
				const HeaderMap &  headers,
				std::string_view   body,
				const std::string &part_id,
				ParsedMimeMessage &out
			)
		{
			std::string ct_full = headers.get("content-type");
			std::string ct_main = to_lower_ascii(
				trim_sv(ct_full.substr(0, ct_full.find(';'))));
			if (ct_main.empty()) ct_main = "text/plain";

			std::string cte      = headers.get("content-transfer-encoding");
			std::string cd       = headers.get("content-disposition");
			std::string cd_lower = to_lower_ascii(cd);

			if (ct_main.rfind("multipart/", 0) == 0)
			{
				std::string boundary = extract_header_param(ct_full, "boundary");
				if (boundary.empty()) return;
				std::string delim = "--" + boundary;

				size_t pos       = body.find(delim);
				int    child_idx = 1;
				while (pos != std::string_view::npos)
				{
					pos += delim.size();
					if (pos + 2 <= body.size() && body.substr(pos, 2) == "--")
					{
						break; // closing boundary
					}
					if (pos < body.size() && body[pos] == '\r') ++pos;
					if (pos < body.size() && body[pos] == '\n') ++pos;

					size_t           next     = body.find(delim, pos);
					std::string_view part_raw = (next == std::string_view::npos)
						                            ? body.substr(pos)
						                            : body.substr(pos, next - pos);
					while (!part_raw.empty() && (part_raw.back() == '\n' || part_raw.
						back() == '\r'))
					{
						part_raw.remove_suffix(1);
					}

					auto [child_headers, child_body] = split_headers_and_body(part_raw);
					std::string child_id = part_id.empty()
						                       ? std::to_string(child_idx)
						                       : (part_id + "." + std::to_string(
							                       child_idx));
					walk_mime_part(child_headers, child_body, child_id, out);
					++child_idx;
					pos = next;
				}
				return;
			}

			std::string filename = extract_filename_param(cd, "filename");
			if (filename.empty())
			{
				filename = extract_filename_param(ct_full, "name");
			}
			bool is_attachment = cd_lower.rfind("attachment", 0) == 0 || !filename.
					empty();
			bool is_inline = cd_lower.rfind("inline", 0) == 0;

			if (!is_attachment && ct_main == "text/plain" && out.record.body_plain.
				empty())
			{
				out.record.body_plain = decode_transfer(body, cte);
			}
			else if (!is_attachment && ct_main == "text/html" && out.record.body_html.
				empty())
			{
				out.record.body_html = decode_transfer(body, cte);
			}
			else
			{
				auto                 payload = decode_transfer_bytes(body, cte);
				AttachmentMetaRecord meta;
				meta.part_id    = part_id.empty() ? "1" : part_id;
				meta.filename   = filename.empty() ? ("part-" + meta.part_id) : filename;
				meta.mime_type  = ct_main;
				meta.content_id = trim_sv(headers.get("content-id"));
				if (meta.content_id.size() >= 2 && meta.content_id.front() == '<' && meta.
					content_id.back() == '>')
				{
					meta.content_id = meta.content_id.substr(
						1,
						meta.content_id.size() - 2);
				}
				meta.size_bytes = payload.size();
				meta.is_inline  = is_inline;
				out.attachment_payloads.emplace(meta.part_id, std::move(payload));
				out.record.attachments.push_back(std::move(meta));
				out.record.has_attachments = true;
			}
		}

		std::string make_snippet(std::string_view plain, std::string_view html)
		{
			std::string src;
			if (!plain.empty())
			{
				src = std::string(plain.substr(0, 512));
			}
			else if (!html.empty())
			{
				// Strip HTML tags crudely for preview snippet
				bool in_tag = false;
				for (size_t i = 0; i < html.size() && src.size() < 256; ++i)
				{
					char c = html[i];
					if (c == '<') in_tag = true;
					else if (c == '>') in_tag = false;
					else if (!in_tag) src.push_back(c);
				}
			}
			std::string collapsed;
			bool        prev_ws = true;
			for (unsigned char c: src)
			{
				if (std::isspace(c))
				{
					if (!prev_ws)
					{
						collapsed.push_back(' ');
						prev_ws = true;
					}
				}
				else
				{
					collapsed.push_back(static_cast<char>(c));
					prev_ws = false;
				}
				if (collapsed.size() >= 180) break;
			}
			return trim_sv(collapsed);
		}

		std::string encode_header_utf8(std::string_view s)
		{
			bool needs_encoding = false;
			for (unsigned char c: s)
			{
				if (c < 0x20 || c >= 0x7F)
				{
					needs_encoding = true;
					break;
				}
			}
			if (!needs_encoding)
			{
				return std::string(s);
			}
			return "=?UTF-8?B?" + base64_encode(
				reinterpret_cast<const uint8_t *>(s.data()),
				s.size(),
				false) + "?=";
		}

		std::string format_address(const bm_address_t &addr)
		{
			std::string email = addr.email ? addr.email : "";
			if (addr.display_name && addr.display_name[0] != '\0')
			{
				return encode_header_utf8(addr.display_name) + " <" + email + ">";
			}
			return "<" + email + ">";
		}

		std::string random_hex(size_t bytes)
		{
			std::vector<uint8_t> buf(bytes);
			RAND_bytes(buf.data(), static_cast<int>(buf.size()));
			static constexpr char kHex[] = "0123456789abcdef";
			std::string           out;
			out.reserve(bytes * 2);
			for (uint8_t b: buf)
			{
				out.push_back(kHex[b >> 4]);
				out.push_back(kHex[b & 0x0F]);
			}
			return out;
		}

		std::string format_now_rfc2822()
		{
			auto        now = std::chrono::system_clock::now();
			std::time_t t   = std::chrono::system_clock::to_time_t(now);
			std::tm     gmt{};
			#if defined(_WIN32)
			gmtime_s(&gmt, &t);
			#else
			gmtime_r(&t, &gmt);
			#endif
			static constexpr const char *kDays[7] = {
				"Sun",
				"Mon",
				"Tue",
				"Wed",
				"Thu",
				"Fri",
				"Sat"
			};
			static constexpr const char *kMons[12] = {
				"Jan",
				"Feb",
				"Mar",
				"Apr",
				"May",
				"Jun",
				"Jul",
				"Aug",
				"Sep",
				"Oct",
				"Nov",
				"Dec"
			};
			char buf[64]{};
			std::snprintf(
					buf,
					sizeof(buf),
					"%s, %02d %s %04d %02d:%02d:%02d +0000",
					kDays[gmt.tm_wday % 7],
					gmt.tm_mday,
					kMons[gmt.tm_mon % 12],
					gmt.tm_year + 1900,
					gmt.tm_hour,
					gmt.tm_min,
					gmt.tm_sec
				);
			return buf;
		}
	} // namespace

	std::string base64_encode(const uint8_t *data, size_t len, bool wrap_76)
	{
		static constexpr char kTable[] =
				"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		std::string out;
		out.reserve(((len + 2) / 3) * 4 + (wrap_76 ? (len / 57) * 2 : 0));
		size_t col  = 0;
		auto   push = [&](char c)
		{
			out.push_back(c);
			if (wrap_76 && ++col == 76)
			{
				out.append("\r\n");
				col = 0;
			}
		};
		size_t i = 0;
		while (i + 3 <= len)
		{
			uint32_t v = (static_cast<uint32_t>(data[i]) << 16)
					| (static_cast<uint32_t>(data[i + 1]) << 8)
					| static_cast<uint32_t>(data[i + 2]);
			push(kTable[(v >> 18) & 0x3F]);
			push(kTable[(v >> 12) & 0x3F]);
			push(kTable[(v >> 6) & 0x3F]);
			push(kTable[v & 0x3F]);
			i += 3;
		}
		if (i < len)
		{
			uint32_t v    = static_cast<uint32_t>(data[i]) << 16;
			bool     has2 = (i + 1 < len);
			if (has2) v |= static_cast<uint32_t>(data[i + 1]) << 8;
			push(kTable[(v >> 18) & 0x3F]);
			push(kTable[(v >> 12) & 0x3F]);
			push(has2 ? kTable[(v >> 6) & 0x3F] : '=');
			push('=');
		}
		return out;
	}

	std::vector<uint8_t> base64_decode(std::string_view input)
	{
		static const auto decode_char = [](unsigned char c) -> int
		{
			if (c >= 'A' && c <= 'Z') return c - 'A';
			if (c >= 'a' && c <= 'z') return c - 'a' + 26;
			if (c >= '0' && c <= '9') return c - '0' + 52;
			if (c == '+' || c == '-') return 62;
			if (c == '/' || c == '_') return 63;
			return -1;
		};
		std::vector<uint8_t> out;
		out.reserve((input.size() * 3) / 4);
		uint32_t acc  = 0;
		int      bits = 0;
		for (unsigned char c: input)
		{
			if (c == '=') break;
			int v = decode_char(c);
			if (v < 0) continue;
			acc  = (acc << 6) | static_cast<uint32_t>(v);
			bits += 6;
			if (bits >= 8)
			{
				bits -= 8;
				out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFF));
			}
		}
		return out;
	}

	ParsedMimeMessage parse_rfc822_message(
		std::string_view raw,
		std::string_view message_uid)
	{
		ParsedMimeMessage out;
		out.record.message_uid  = std::string(message_uid);
		out.record.size_bytes   = raw.size();
		out.record.body_fetched = true;

		auto [headers, body]  = split_headers_and_body(raw);
		out.record.message_id = headers.get("message-id");
		out.record.subject    = decode_rfc2047(headers.get("subject"));
		out.record.date_ms    = parse_rfc2822_date_ms(headers.get("date"));

		std::string refs = headers.get("references");
		if (!refs.empty())
		{
			size_t sp            = refs.find_first_of(" \t");
			out.record.thread_id = (sp == std::string::npos) ? refs : refs.substr(0, sp);
		}
		else
		{
			std::string irt      = headers.get("in-reply-to");
			out.record.thread_id = irt.empty() ? out.record.message_id : irt;
		}

		auto from_list = parse_address_list(headers.get("from"));
		if (!from_list.empty())
		{
			out.record.from = std::move(from_list.front());
		}
		out.record.to       = parse_address_list(headers.get("to"));
		out.record.cc       = parse_address_list(headers.get("cc"));
		out.record.reply_to = parse_address_list(headers.get("reply-to"));

		walk_mime_part(headers, body, "", out);
		out.record.snippet = make_snippet(out.record.body_plain, out.record.body_html);
		return out;
	}

	std::string build_rfc822_draft(const AddressRecord &from, const bm_draft_t &draft)
	{
		std::string  msg;
		bm_address_t from_c{
			from.display_name.empty() ? nullptr : from.display_name.c_str(),
			from.email.c_str()
		};

		std::string domain = "burnmail.local";
		auto        at     = from.email.find('@');
		if (at != std::string::npos && at + 1 < from.email.size())
		{
			domain = from.email.substr(at + 1);
		}

		msg += "Date: " + format_now_rfc2822() + "\r\n";
		msg += "Message-ID: <" + random_hex(12) + "@" + domain + ">\r\n";
		msg += "From: " + format_address(from_c) + "\r\n";

		auto append_addr_header = [&](
			const char *        name,
			const bm_address_t *list,
			size_t              count)
		{
			if (!list || count == 0) return;
			msg += std::string(name) + ": ";
			for (size_t i = 0; i < count; ++i)
			{
				if (i > 0) msg += ", ";
				msg += format_address(list[i]);
			}
			msg += "\r\n";
		};

		append_addr_header("To", draft.to, draft.to_count);
		append_addr_header("Cc", draft.cc, draft.cc_count);
		if (draft.subject)
		{
			msg += "Subject: " + encode_header_utf8(draft.subject) + "\r\n";
		}
		if (draft.in_reply_to && draft.in_reply_to[0] != '\0')
		{
			msg += "In-Reply-To: " + std::string(draft.in_reply_to) + "\r\n";
		}
		if (draft.references && draft.references[0] != '\0')
		{
			msg += "References: " + std::string(draft.references) + "\r\n";
		}
		msg += "MIME-Version: 1.0\r\n";

		bool has_plain = draft.body_plain && draft.body_plain[0] != '\0';
		bool has_html  = draft.body_html && draft.body_html[0] != '\0';

		std::vector<size_t> inline_indices;
		std::vector<size_t> file_indices;
		if (draft.attachments && draft.attachment_count > 0)
		{
			for (size_t i = 0; i < draft.attachment_count; ++i)
			{
				const auto &att = draft.attachments[i];
				if (att.is_inline && att.content_id && att.content_id[0] != '\0' && has_html)
				{
					inline_indices.push_back(i);
				}
				else
				{
					file_indices.push_back(i);
				}
			}
		}

		auto emit_attachment_part = [&](std::string &target, const std::string &boundary, size_t idx)
		{
			const auto &att       = draft.attachments[idx];
			std::string mime_type = (att.mime_type && att.mime_type[0] != '\0')
				                        ? att.mime_type
				                        : "application/octet-stream";
			std::string raw_fname = (att.filename && att.filename[0] != '\0')
				                        ? std::string(att.filename)
				                        : ("attachment-" + std::to_string(idx + 1));
			std::string fname_hdr = encode_header_utf8(raw_fname);
			bool has_non_ascii = false;
			for (unsigned char c : raw_fname)
			{
				if (c >= 0x80 || c == '"' || c == '\\' || c == ';') { has_non_ascii = true; break; }
			}

			target += "--" + boundary + "\r\n";
			target += "Content-Type: " + mime_type + "; name=\"" + fname_hdr + "\"\r\n";
			target += "Content-Transfer-Encoding: base64\r\n";
			target += std::string("Content-Disposition: ") + (att.is_inline ? "inline" : "attachment")
					+ "; filename=\"" + fname_hdr + "\"";
			if (has_non_ascii)
			{
				target += "; filename*=UTF-8''" + percent_encode_rfc2231(raw_fname);
			}
			target += "\r\n";
			if (att.content_id && att.content_id[0] != '\0')
			{
				target += "Content-ID: <" + std::string(att.content_id) + ">\r\n";
			}
			target += "\r\n";
			if (att.data && att.data_len > 0)
			{
				target += base64_encode(att.data, att.data_len, true);
			}
			target += "\r\n";
		};

		auto emit_html_or_related = [&](std::string &target)
		{
			if (inline_indices.empty())
			{
				target +=
						"Content-Type: text/html; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
				target += base64_encode(
					reinterpret_cast<const uint8_t *>(draft.body_html),
					std::strlen(draft.body_html),
					true);
				target += "\r\n";
			}
			else
			{
				std::string rel_b = "bm_rel_" + random_hex(8);
				target += "Content-Type: multipart/related; type=\"text/html\"; boundary=\"" + rel_b + "\"\r\n\r\n";
				target += "--" + rel_b + "\r\n";
				target +=
						"Content-Type: text/html; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
				target += base64_encode(
					reinterpret_cast<const uint8_t *>(draft.body_html),
					std::strlen(draft.body_html),
					true);
				target += "\r\n";
				for (size_t idx : inline_indices)
				{
					emit_attachment_part(target, rel_b, idx);
				}
				target += "--" + rel_b + "--\r\n";
			}
		};

		auto emit_body_part = [&](std::string &target)
		{
			if (has_plain && has_html)
			{
				std::string alt_b = "bm_alt_" + random_hex(8);
				target += "Content-Type: multipart/alternative; boundary=\"" + alt_b +
						"\"\r\n\r\n";
				target += "--" + alt_b + "\r\n";
				target +=
						"Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
				target += base64_encode(
					reinterpret_cast<const uint8_t *>(draft.body_plain),
					std::strlen(draft.body_plain),
					true);
				target += "\r\n--" + alt_b + "\r\n";
				emit_html_or_related(target);
				target += "--" + alt_b + "--\r\n";
			}
			else if (has_html)
			{
				emit_html_or_related(target);
			}
			else
			{
				const char *plain = has_plain ? draft.body_plain : "";
				target            +=
						"Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
				target += base64_encode(
					reinterpret_cast<const uint8_t *>(plain),
					std::strlen(plain),
					true);
				target += "\r\n";
			}
		};

		if (file_indices.empty())
		{
			emit_body_part(msg);
		}
		else
		{
			std::string mix_b = "bm_mix_" + random_hex(8);
			msg += "Content-Type: multipart/mixed; boundary=\"" + mix_b + "\"\r\n\r\n";
			msg += "--" + mix_b + "\r\n";
			emit_body_part(msg);
			for (size_t idx : file_indices)
			{
				emit_attachment_part(msg, mix_b, idx);
			}
			msg += "--" + mix_b + "--\r\n";
		}

		return msg;
	}
} // namespace bm
