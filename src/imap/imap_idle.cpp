#include "imap/imap_idle.hpp"

#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
#  include <wincrypt.h>
#else
#  include <cerrno>
#  include <poll.h>
#  include <sys/socket.h>
#  include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <thread>
#include <vector>

namespace bm
{
	namespace
	{
		using SteadyClock = std::chrono::steady_clock;

		int64_t now_utc_ms_idle()
		{
			using namespace std::chrono;
			return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
		}

		std::string to_upper_ascii(std::string_view sv)
		{
			std::string out;
			out.reserve(sv.size());
			for (unsigned char c : sv)
			{
				out.push_back(static_cast<char>(std::toupper(c)));
			}
			return out;
		}

		std::string quote_imap(std::string_view s)
		{
			std::string out;
			out.reserve(s.size() + 2);
			out.push_back('"');
			for (char c : s)
			{
				if (c == '\\' || c == '"') out.push_back('\\');
				out.push_back(c);
			}
			out.push_back('"');
			return out;
		}

		std::string base64_encode(std::string_view in)
		{
			static constexpr char kTab[] =
				"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
			std::string out;
			out.reserve(((in.size() + 2) / 3) * 4);
			for (size_t i = 0; i < in.size(); i += 3)
			{
				uint32_t v = static_cast<uint8_t>(in[i]) << 16;
				if (i + 1 < in.size()) v |= static_cast<uint8_t>(in[i + 1]) << 8;
				if (i + 2 < in.size()) v |= static_cast<uint8_t>(in[i + 2]);
				out.push_back(kTab[(v >> 18) & 63]);
				out.push_back(kTab[(v >> 12) & 63]);
				out.push_back((i + 1 < in.size()) ? kTab[(v >> 6) & 63] : '=');
				out.push_back((i + 2 < in.size()) ? kTab[v & 63] : '=');
			}
			return out;
		}

		bool is_loopback_host(std::string_view host)
		{
			return host == "127.0.0.1" || host == "::1" || host == "localhost";
		}

#if defined(_WIN32)
		void load_windows_root_certs_to_ssl_ctx(SSL_CTX *ctx)
		{
			if (!ctx) return;
			X509_STORE *store = SSL_CTX_get_cert_store(ctx);
			if (!store) return;
			HCERTSTORE hStore = CertOpenSystemStoreA(0, "ROOT");
			if (!hStore) return;
			PCCERT_CONTEXT pCert = nullptr;
			while ((pCert = CertEnumCertificatesInStore(hStore, pCert)) != nullptr)
			{
				const unsigned char *data = pCert->pbCertEncoded;
				X509 *x509 = d2i_X509(nullptr, &data, static_cast<long>(pCert->cbCertEncoded));
				if (x509)
				{
					X509_STORE_add_cert(store, x509);
					X509_free(x509);
				}
			}
			CertCloseStore(hStore, 0);
		}
#endif

		// Wait for socket readability/writability up to `timeout_ms`
		// Returns: 1 = ready, 0 = timeout, -1 = error
		int wait_socket(curl_socket_t sock, bool for_write, int timeout_ms)
		{
			if (sock == CURL_SOCKET_BAD) return -1;
			if (timeout_ms < 0) timeout_ms = 0;
#if defined(_WIN32)
			fd_set fds;
			FD_ZERO(&fds);
			FD_SET(sock, &fds);
			timeval tv{};
			tv.tv_sec  = timeout_ms / 1000;
			tv.tv_usec = (timeout_ms % 1000) * 1000;
			int r = ::select(0, for_write ? nullptr : &fds, for_write ? &fds : nullptr, nullptr, &tv);
			return (r > 0) ? 1 : (r == 0 ? 0 : -1);
#else
			pollfd pfd{};
			pfd.fd     = sock;
			pfd.events = for_write ? POLLOUT : POLLIN;
			int r = ::poll(&pfd, 1, timeout_ms);
			if (r > 0)
			{
				if (pfd.revents & (POLLERR | POLLNVAL)) return -1;
				return 1;
			}
			if (r == 0) return 0;
			if (errno == EINTR) return 0;
			return -1;
#endif
		}

		class IdleStream
		{
		public:
			~IdleStream()
			{
				close();
			}

			bool connect(
				const EndpointData &     ep,
				const CurlCommonOptions &curl_opts,
				bm_cancel_token_t *      cancel
			)
			{
				close();
				if (ep.host.empty() || ep.port == 0) return false;
				host_           = ep.host;
				ca_bundle_path_ = curl_opts.ca_bundle_path;

				easy_ = CurlEasy{};
				if (!easy_) return false;

				const bool implicit_tls = (ep.security == BM_SECURITY_IMPLICIT_TLS);
				std::string url = std::string(implicit_tls ? "https://" : "http://") +
				                  ep.host + ":" + std::to_string(ep.port);

				CurlCommonOptions eff_opts = curl_opts;
				eff_opts.request_timeout_ms = 0; // CONNECT_ONLY should not impose an overall transfer timeout
				if (is_loopback_host(ep.host))
				{
					eff_opts.proxy.mode = BM_PROXY_DIRECT;
				}

				char errbuf[CURL_ERROR_SIZE]{};
				apply_curl_common_options(easy_.get(), eff_opts, url, cancel, errbuf);
				curl_easy_setopt(easy_.get(), CURLOPT_TIMEOUT_MS, 0L);
				curl_easy_setopt(easy_.get(), CURLOPT_URL, url.c_str());
				curl_easy_setopt(easy_.get(), CURLOPT_CONNECT_ONLY, 1L);
				// Avoid sending HTTP ALPN (h2/http1.1) to strict IMAPS servers
				curl_easy_setopt(easy_.get(), CURLOPT_SSL_ENABLE_ALPN, 0L);
				// Ensure STARTTLS/plain connections tunnel cleanly if an HTTP proxy is active
				if (!implicit_tls && eff_opts.proxy.mode != BM_PROXY_DIRECT)
				{
					ResolvedProxy rp = resolve_proxy(eff_opts.proxy, url);
					if (rp.use_proxy && !rp.force_direct)
					{
						curl_easy_setopt(easy_.get(), CURLOPT_HTTPPROXYTUNNEL, 1L);
					}
				}

				CURLcode rc = curl_easy_perform(easy_.get());
				if (rc != CURLE_OK)
				{
					close();
					return false;
				}

				curl_socket_t s = CURL_SOCKET_BAD;
				if (curl_easy_getinfo(easy_.get(), CURLINFO_ACTIVESOCKET, &s) != CURLE_OK || s == CURL_SOCKET_BAD)
				{
					close();
					return false;
				}
				sock_ = s;
				return true;
			}

			bool upgrade_starttls(bm_cancel_token_t *cancel, int timeout_ms)
			{
				if (sock_ == CURL_SOCKET_BAD || ssl_) return false;
				ssl_ctx_ = SSL_CTX_new(TLS_client_method());
				if (!ssl_ctx_) return false;

				SSL_CTX_set_min_proto_version(ssl_ctx_, TLS1_2_VERSION);
				SSL_CTX_set_verify(ssl_ctx_, SSL_VERIFY_PEER, nullptr);
				if (!ca_bundle_path_.empty())
				{
					SSL_CTX_load_verify_locations(ssl_ctx_, ca_bundle_path_.c_str(), nullptr);
				}
				else
				{
					SSL_CTX_set_default_verify_paths(ssl_ctx_);
#if defined(_WIN32)
					load_windows_root_certs_to_ssl_ctx(ssl_ctx_);
#endif
				}

				ssl_ = SSL_new(ssl_ctx_);
				if (!ssl_)
				{
					close_ssl();
					return false;
				}
				SSL_set_tlsext_host_name(ssl_, host_.c_str());
				X509_VERIFY_PARAM *param = SSL_get0_param(ssl_);
				if (param)
				{
					X509_VERIFY_PARAM_set1_host(param, host_.c_str(), host_.size());
				}
				SSL_set_fd(ssl_, static_cast<int>(sock_));

				auto deadline = SteadyClock::now() + std::chrono::milliseconds(timeout_ms);
				while (!is_cancelled(cancel))
				{
					int r = SSL_connect(ssl_);
					if (r == 1) return true;
					int err = SSL_get_error(ssl_, r);
					if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE)
					{
						auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
							deadline - SteadyClock::now()).count();
						if (rem <= 0) break;
						int slice = static_cast<int>(std::min<int64_t>(rem, 200));
						if (wait_socket(sock_, err == SSL_ERROR_WANT_WRITE, slice) < 0) break;
						continue;
					}
					break;
				}
				close_ssl();
				return false;
			}

			bool send_all(std::string_view data, bm_cancel_token_t *cancel, int timeout_ms)
			{
				if (!easy_ || sock_ == CURL_SOCKET_BAD) return false;
				auto   deadline = SteadyClock::now() + std::chrono::milliseconds(timeout_ms);
				size_t off      = 0;
				while (off < data.size())
				{
					if (is_cancelled(cancel)) return false;
					if (ssl_)
					{
						int n = SSL_write(ssl_, data.data() + off, static_cast<int>(data.size() - off));
						if (n > 0)
						{
							off += static_cast<size_t>(n);
							continue;
						}
						int err = SSL_get_error(ssl_, n);
						if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE)
						{
							auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
								deadline - SteadyClock::now()).count();
							if (rem <= 0) return false;
							if (wait_socket(sock_, err == SSL_ERROR_WANT_WRITE, static_cast<int>(std::min<int64_t>(rem, 200))) < 0)
								return false;
							continue;
						}
						return false;
					}
					else
					{
						size_t   sent = 0;
						CURLcode rc   = curl_easy_send(easy_.get(), data.data() + off, data.size() - off, &sent);
						if (rc == CURLE_OK)
						{
							off += sent;
							continue;
						}
						if (rc == CURLE_AGAIN)
						{
							auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
								deadline - SteadyClock::now()).count();
							if (rem <= 0) return false;
							if (wait_socket(sock_, true, static_cast<int>(std::min<int64_t>(rem, 200))) < 0)
								return false;
							continue;
						}
						return false;
					}
				}
				return true;
			}

			enum class ReadStatus { Ok, Timeout, Cancelled, Error };

			// Reads a single CRLF-terminated IMAP line (strips trailing \r\n).
			ReadStatus read_line(std::string &out_line, bm_cancel_token_t *cancel, int timeout_ms)
			{
				auto deadline = SteadyClock::now() + std::chrono::milliseconds(timeout_ms);
				while (true)
				{
					size_t nl = recv_buf_.find('\n');
					if (nl != std::string::npos)
					{
						out_line = recv_buf_.substr(0, nl);
						if (!out_line.empty() && out_line.back() == '\r') out_line.pop_back();
						recv_buf_.erase(0, nl + 1);
						return ReadStatus::Ok;
					}
					if (is_cancelled(cancel)) return ReadStatus::Cancelled;

					char   tmp[4096];
					bool   need_wait = false;
					bool   wait_write = false;

					if (ssl_)
					{
						int n = SSL_read(ssl_, tmp, sizeof(tmp));
						if (n > 0)
						{
							recv_buf_.append(tmp, static_cast<size_t>(n));
							if (recv_buf_.size() > 512 * 1024) return ReadStatus::Error;
							continue;
						}
						int err = SSL_get_error(ssl_, n);
						if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE)
						{
							need_wait  = true;
							wait_write = (err == SSL_ERROR_WANT_WRITE);
						}
						else
						{
							return ReadStatus::Error;
						}
					}
					else
					{
						size_t   got = 0;
						CURLcode rc  = curl_easy_recv(easy_.get(), tmp, sizeof(tmp), &got);
						if (rc == CURLE_OK)
						{
							if (got == 0) return ReadStatus::Error; // Peer closed cleanly
							recv_buf_.append(tmp, got);
							if (recv_buf_.size() > 512 * 1024) return ReadStatus::Error;
							continue;
						}
						if (rc == CURLE_AGAIN)
						{
							need_wait = true;
						}
						else
						{
							return ReadStatus::Error;
						}
					}

					if (need_wait)
					{
						auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
							deadline - SteadyClock::now()).count();
						if (rem <= 0) return ReadStatus::Timeout;
						int slice = static_cast<int>(std::min<int64_t>(rem, 200));
						int wr    = wait_socket(sock_, wait_write, slice);
						if (wr < 0) return ReadStatus::Error;
					}
				}
			}

			void close()
			{
				close_ssl();
				sock_ = CURL_SOCKET_BAD;
				easy_ = CurlEasy{};
				recv_buf_.clear();
			}

		private:
			void close_ssl()
			{
				if (ssl_)
				{
					SSL_shutdown(ssl_);
					SSL_free(ssl_);
					ssl_ = nullptr;
				}
				if (ssl_ctx_)
				{
					SSL_CTX_free(ssl_ctx_);
					ssl_ctx_ = nullptr;
				}
			}

			CurlEasy      easy_;
			curl_socket_t sock_    = CURL_SOCKET_BAD;
			SSL_CTX *     ssl_ctx_ = nullptr;
			SSL *         ssl_     = nullptr;
			std::string   host_;
			std::string   ca_bundle_path_;
			std::string   recv_buf_;
		};

		// Parse `* <N> EXISTS`, `* <N> RECENT`, `* <N> EXPUNGE`, `* <N> FETCH (...)`,
		// `* OK [UIDNEXT <U>]`, `* OK [UIDVALIDITY <V>]`, `* CAPABILITY ...`, `* BYE ...`
		struct ParsedLineFlags
		{
			bool     has_exists       = false;
			uint32_t exists           = 0;
			bool     has_recent       = false;
			uint32_t recent           = 0;
			bool     has_expunge      = false;
			bool     has_fetch_flags  = false;
			bool     has_uid_next     = false;
			uint64_t uid_next         = 0;
			bool     has_uid_validity = false;
			uint64_t uid_validity     = 0;
			bool     is_bye           = false;
			bool     cap_idle         = false;
			bool     cap_xoauth2      = false;
			bool     saw_capability   = false;
		};

		void scan_capabilities(std::string_view text, ParsedLineFlags &out)
		{
			std::string upper = to_upper_ascii(text);
			std::istringstream iss(upper);
			std::string tok;
			while (iss >> tok)
			{
				while (!tok.empty() && (tok.front() == '[' || tok.front() == '(')) tok.erase(tok.begin());
				while (!tok.empty() && (tok.back() == ']' || tok.back() == ')')) tok.pop_back();
				if (tok == "IDLE") out.cap_idle = true;
				if (tok == "AUTH=XOAUTH2") out.cap_xoauth2 = true;
			}
		}

		ParsedLineFlags parse_untagged_line(std::string_view line)
		{
			ParsedLineFlags pf;
			if (line.size() < 2 || line[0] != '*' || line[1] != ' ') return pf;
			std::string upper = to_upper_ascii(line);

			if (upper.rfind("* BYE", 0) == 0)
			{
				pf.is_bye = true;
				return pf;
			}

			if (upper.rfind("* CAPABILITY ", 0) == 0)
			{
				pf.saw_capability = true;
				scan_capabilities(line.substr(13), pf);
			}
			else if (size_t cp = upper.find("[CAPABILITY "); cp != std::string::npos)
			{
				size_t end = upper.find(']', cp);
				if (end != std::string::npos)
				{
					pf.saw_capability = true;
					scan_capabilities(line.substr(cp + 12, end - (cp + 12)), pf);
				}
			}

			if (size_t un = upper.find("[UIDNEXT "); un != std::string::npos)
			{
				char *endp = nullptr;
				unsigned long long v = std::strtoull(upper.c_str() + un + 9, &endp, 10);
				if (endp && endp != upper.c_str() + un + 9)
				{
					pf.has_uid_next = true;
					pf.uid_next     = static_cast<uint64_t>(v);
				}
			}

			if (size_t uv = upper.find("[UIDVALIDITY "); uv != std::string::npos)
			{
				char *endp = nullptr;
				unsigned long long v = std::strtoull(upper.c_str() + uv + 13, &endp, 10);
				if (endp && endp != upper.c_str() + uv + 13)
				{
					pf.has_uid_validity = true;
					pf.uid_validity     = static_cast<uint64_t>(v);
				}
			}

			// Check numeric untagged responses: `* <num> <KEYWORD>`
			size_t p = 2;
			while (p < upper.size() && upper[p] == ' ') ++p;
			if (p < upper.size() && std::isdigit(static_cast<unsigned char>(upper[p])))
			{
				char *endp = nullptr;
				unsigned long long num = std::strtoull(upper.c_str() + p, &endp, 10);
				size_t after_num = static_cast<size_t>(endp - upper.c_str());
				while (after_num < upper.size() && upper[after_num] == ' ') ++after_num;
				std::string_view rest = std::string_view(upper).substr(after_num);
				if (rest == "EXISTS" || rest.rfind("EXISTS ", 0) == 0)
				{
					pf.has_exists = true;
					pf.exists     = static_cast<uint32_t>(num);
				}
				else if (rest == "RECENT" || rest.rfind("RECENT ", 0) == 0)
				{
					pf.has_recent = true;
					pf.recent     = static_cast<uint32_t>(num);
				}
				else if (rest == "EXPUNGE" || rest.rfind("EXPUNGE ", 0) == 0)
				{
					pf.has_expunge = true;
				}
				else if (rest.rfind("FETCH", 0) == 0)
				{
					pf.has_fetch_flags = true;
				}
			}
			return pf;
		}

		bool is_tagged_response(std::string_view line, std::string_view tag, bool &out_ok)
		{
			if (line.size() < tag.size() + 3) return false;
			if (line.substr(0, tag.size()) != tag || line[tag.size()] != ' ') return false;
			std::string status = to_upper_ascii(line.substr(tag.size() + 1, 3));
			if (status.rfind("OK", 0) == 0)
			{
				out_ok = true;
				return true;
			}
			if (status.rfind("NO", 0) == 0 || status.rfind("BAD", 0) == 0)
			{
				out_ok = false;
				return true;
			}
			return false;
		}
	} // namespace

	IdleSessionOutcome imap_idle_run_session(
			const AccountData &                             acc,
			std::string_view                                folder_id,
			const CurlCommonOptions &                       curl_opts,
			bm_cancel_token_t *                             cancel,
			IdleWatchState &                                state,
			const std::function<void(bm_watch_event_kind_t)> &on_event,
			const IdleSessionOptions &                      opts
		)
	{
		if (is_cancelled(cancel)) return IdleSessionOutcome::Cancelled;

		const int cmd_to = (opts.command_timeout_ms > 0) ? opts.command_timeout_ms : 15000;
		const int idle_sec = (opts.idle_refresh_sec > 0) ? opts.idle_refresh_sec : 600;

		IdleStream stream;
		if (!stream.connect(acc.imap, curl_opts, cancel))
		{
			return is_cancelled(cancel) ? IdleSessionOutcome::Cancelled : IdleSessionOutcome::Disconnected;
		}

		int  tag_seq = 1;
		auto next_tag = [&]() -> std::string
		{
			char buf[16];
			std::snprintf(buf, sizeof(buf), "B%04d", tag_seq++);
			return buf;
		};

		auto send_cmd_and_read = [&](
			const std::string &                  cmd_body,
			std::vector<std::string> &           untagged_out,
			std::string &                        tagged_line_out,
			bool &                               ok_out
		) -> IdleStream::ReadStatus
		{
			untagged_out.clear();
			tagged_line_out.clear();
			ok_out = false;
			std::string tag = next_tag();
			std::string wire = tag + " " + cmd_body + "\r\n";
			if (!stream.send_all(wire, cancel, cmd_to))
			{
				return is_cancelled(cancel) ? IdleStream::ReadStatus::Cancelled : IdleStream::ReadStatus::Error;
			}
			std::string line;
			while (true)
			{
				auto rs = stream.read_line(line, cancel, cmd_to);
				if (rs != IdleStream::ReadStatus::Ok) return rs;
				if (is_tagged_response(line, tag, ok_out))
				{
					tagged_line_out = line;
					return IdleStream::ReadStatus::Ok;
				}
				untagged_out.push_back(line);
			}
		};

		// 1. Read server greeting
		std::string greeting;
		{
			auto rs = stream.read_line(greeting, cancel, cmd_to);
			if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
			if (rs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
		}
		std::string greeting_upper = to_upper_ascii(greeting);
		bool        preauth        = (greeting_upper.rfind("* PREAUTH", 0) == 0);
		bool        has_idle_cap   = false;
		{
			auto pf = parse_untagged_line(greeting);
			if (pf.is_bye) return IdleSessionOutcome::Disconnected;
			if (pf.saw_capability)
			{
				has_idle_cap = pf.cap_idle;
			}
		}

		std::vector<std::string> untagged;
		std::string              tagged_line;
		bool                     cmd_ok = false;

		// 2. STARTTLS upgrade if configured
		if (acc.imap.security == BM_SECURITY_STARTTLS)
		{
			auto rs = send_cmd_and_read("STARTTLS", untagged, tagged_line, cmd_ok);
			if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
			if (rs != IdleStream::ReadStatus::Ok || !cmd_ok) return IdleSessionOutcome::Disconnected;
			if (!stream.upgrade_starttls(cancel, cmd_to))
			{
				return is_cancelled(cancel) ? IdleSessionOutcome::Cancelled : IdleSessionOutcome::Disconnected;
			}
			// Must re-fetch capabilities after STARTTLS per RFC 3501
			has_idle_cap = false;
		}

		// 3. Authenticate (XOAUTH2 or LOGIN) unless PREAUTH
		if (!preauth)
		{
			if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2)
			{
				std::string raw_sasl = "user=" + acc.effective_username() +
				                       "\x01" + "auth=Bearer " + acc.access_token + "\x01\x01";
				std::string b64 = base64_encode(raw_sasl);
				std::string tag = next_tag();
				std::string wire = tag + " AUTHENTICATE XOAUTH2 " + b64 + "\r\n";
				if (!stream.send_all(wire, cancel, cmd_to))
				{
					return is_cancelled(cancel) ? IdleSessionOutcome::Cancelled : IdleSessionOutcome::Disconnected;
				}
				std::string line;
				bool        auth_ok = false;
				while (true)
				{
					auto rs = stream.read_line(line, cancel, cmd_to);
					if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
					if (rs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
					if (!line.empty() && line[0] == '+')
					{
						// Server sent SASL error challenge or requested empty continuation -> send CRLF to get tagged NO
						if (!stream.send_all("\r\n", cancel, cmd_to))
							return IdleSessionOutcome::Disconnected;
						continue;
					}
					if (is_tagged_response(line, tag, auth_ok))
					{
						tagged_line = line;
						break;
					}
					auto pf = parse_untagged_line(line);
					if (pf.saw_capability)
					{
						has_idle_cap = has_idle_cap || pf.cap_idle;
					}
				}
				if (!auth_ok) return IdleSessionOutcome::AuthFailed;
				// Check inline [CAPABILITY ...] inside tagged OK response
				std::string tl_up = to_upper_ascii(tagged_line);
				if (tl_up.find("[CAPABILITY ") != std::string::npos)
				{
					ParsedLineFlags pf;
					scan_capabilities(tagged_line, pf);
					has_idle_cap = has_idle_cap || pf.cap_idle;
				}
			}
			else
			{
				std::string cmd = "LOGIN " + quote_imap(acc.effective_username()) + " " + quote_imap(acc.password);
				auto rs = send_cmd_and_read(cmd, untagged, tagged_line, cmd_ok);
				if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
				if (rs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
				if (!cmd_ok) return IdleSessionOutcome::AuthFailed;
				for (const auto &u : untagged)
				{
					auto pf = parse_untagged_line(u);
					if (pf.saw_capability) { has_idle_cap = has_idle_cap || pf.cap_idle; }
				}
				std::string tl_up = to_upper_ascii(tagged_line);
				if (tl_up.find("[CAPABILITY ") != std::string::npos)
				{
					ParsedLineFlags pf;
					scan_capabilities(tagged_line, pf);
					has_idle_cap = has_idle_cap || pf.cap_idle;
				}
			}
		}

		// 4. Query CAPABILITY post-auth if IDLE was not yet confirmed
		if (!has_idle_cap)
		{
			auto rs = send_cmd_and_read("CAPABILITY", untagged, tagged_line, cmd_ok);
			if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
			if (rs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
			for (const auto &u : untagged)
			{
				auto pf = parse_untagged_line(u);
				if (pf.saw_capability) { has_idle_cap = has_idle_cap || pf.cap_idle; }
			}
			if (!has_idle_cap)
			{
				stream.send_all(next_tag() + " LOGOUT\r\n", cancel, 2000);
				return IdleSessionOutcome::Unsupported;
			}
		}

		// 5. EXAMINE mailbox (read-only so \Recent and \Seen flags remain untouched); fallback to SELECT
		std::string qfolder = quote_imap(folder_id.empty() ? "INBOX" : folder_id);
		auto rs = send_cmd_and_read("EXAMINE " + qfolder, untagged, tagged_line, cmd_ok);
		if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
		if (rs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
		if (!cmd_ok)
		{
			rs = send_cmd_and_read("SELECT " + qfolder, untagged, tagged_line, cmd_ok);
			if (rs == IdleStream::ReadStatus::Cancelled) return IdleSessionOutcome::Cancelled;
			if (rs != IdleStream::ReadStatus::Ok || !cmd_ok) return IdleSessionOutcome::Disconnected;
		}

		uint32_t cur_exists       = state.last_exists;
		uint64_t cur_uid_next     = state.last_uid_next;
		uint64_t cur_uid_validity = state.last_uid_validity;
		bool     saw_exists       = false;
		bool     saw_uid_next     = false;
		bool     saw_uid_validity = false;
		for (const auto &u : untagged)
		{
			auto pf = parse_untagged_line(u);
			if (pf.has_exists) { cur_exists = pf.exists; saw_exists = true; }
			if (pf.has_uid_next) { cur_uid_next = pf.uid_next; saw_uid_next = true; }
			if (pf.has_uid_validity) { cur_uid_validity = pf.uid_validity; saw_uid_validity = true; }
		}

		if (!state.initialized)
		{
			if (saw_exists) state.last_exists = cur_exists;
			if (saw_uid_next) state.last_uid_next = cur_uid_next;
			if (saw_uid_validity) state.last_uid_validity = cur_uid_validity;
			state.initialized = true;
		}
		else
		{
			bool new_mail = (saw_uid_next && cur_uid_next > state.last_uid_next) ||
			                (saw_exists && cur_exists > state.last_exists) ||
			                (saw_uid_validity && state.last_uid_validity != 0 && cur_uid_validity != state.last_uid_validity);
			bool flags_or_expunge = !new_mail && saw_exists && cur_exists != state.last_exists;
			if (saw_exists) state.last_exists = cur_exists;
			if (saw_uid_next) state.last_uid_next = cur_uid_next;
			if (saw_uid_validity) state.last_uid_validity = cur_uid_validity;

			if (new_mail && on_event) on_event(BM_WATCH_NEW_MAIL);
			else if (flags_or_expunge && on_event) on_event(BM_WATCH_FLAGS_CHANGED);
		}

		// 6. Persistent RFC 2177 IDLE loop
		while (!is_cancelled(cancel))
		{
			// Proactively rotate connection before OAuth2 access token expires
			if (acc.auth_kind == BM_AUTH_OAUTH2_XOAUTH2 &&
			    acc.token_expires_at_ms > 0 &&
			    now_utc_ms_idle() + 120000 >= acc.token_expires_at_ms)
			{
				stream.send_all(next_tag() + " LOGOUT\r\n", cancel, 2000);
				return IdleSessionOutcome::TokenExpiring;
			}

			std::string idle_tag = next_tag();
			if (!stream.send_all(idle_tag + " IDLE\r\n", cancel, cmd_to))
			{
				return is_cancelled(cancel) ? IdleSessionOutcome::Cancelled : IdleSessionOutcome::Disconnected;
			}

			bool pending_new_mail = false;
			bool pending_flags    = false;
			bool entered_idle     = false;
			bool server_ended     = false;
			bool idle_ok          = false;

			auto process_untagged = [&](const std::string &line) -> bool
			{
				auto pf = parse_untagged_line(line);
				if (pf.is_bye) return false;
				if (pf.has_exists)
				{
					if (pf.exists > state.last_exists) pending_new_mail = true;
					else if (pf.exists != state.last_exists) pending_flags = true;
					state.last_exists = pf.exists;
				}
				if (pf.has_recent && pf.recent > 0)
				{
					pending_new_mail = true;
				}
				if (pf.has_expunge)
				{
					if (state.last_exists > 0) --state.last_exists;
					pending_flags = true;
				}
				if (pf.has_fetch_flags)
				{
					pending_flags = true;
				}
				return true;
			};

			// Wait for `+ idling` continuation
			std::string line;
			while (!entered_idle)
			{
				auto irs = stream.read_line(line, cancel, cmd_to);
				if (irs == IdleStream::ReadStatus::Cancelled)
				{
					stream.send_all("DONE\r\n", nullptr, 1500);
					return IdleSessionOutcome::Cancelled;
				}
				if (irs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
				if (!line.empty() && line[0] == '+')
				{
					entered_idle = true;
					break;
				}
				if (is_tagged_response(line, idle_tag, idle_ok))
				{
					// Server rejected IDLE command cleanly
					if (!idle_ok) return IdleSessionOutcome::Unsupported;
					server_ended = true;
					break;
				}
				if (!process_untagged(line)) return IdleSessionOutcome::Disconnected;
			}

			// Wait inside IDLE until server pushes an event, keepalive timeout expires, or cancelled
			if (entered_idle && !server_ended)
			{
				auto idle_deadline = SteadyClock::now() + std::chrono::seconds(idle_sec);
				while (!pending_new_mail && !pending_flags && !is_cancelled(cancel))
				{
					auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
						idle_deadline - SteadyClock::now()).count();
					if (rem_ms <= 0) break;

					int wait_ms = static_cast<int>(std::min<int64_t>(rem_ms, 5000));
					auto irs = stream.read_line(line, cancel, wait_ms);
					if (irs == IdleStream::ReadStatus::Timeout)
					{
						continue;
					}
					if (irs == IdleStream::ReadStatus::Cancelled)
					{
						stream.send_all("DONE\r\n", nullptr, 1500);
						stream.send_all(next_tag() + " LOGOUT\r\n", nullptr, 1500);
						return IdleSessionOutcome::Cancelled;
					}
					if (irs != IdleStream::ReadStatus::Ok)
					{
						return IdleSessionOutcome::Disconnected;
					}
					if (is_tagged_response(line, idle_tag, idle_ok))
					{
						server_ended = true;
						break;
					}
					if (!process_untagged(line))
					{
						return IdleSessionOutcome::Disconnected;
					}
				}

				// Exit IDLE cleanly with `DONE`
				if (!server_ended)
				{
					if (!stream.send_all("DONE\r\n", cancel, cmd_to))
					{
						return is_cancelled(cancel) ? IdleSessionOutcome::Cancelled : IdleSessionOutcome::Disconnected;
					}
					while (true)
					{
						auto drs = stream.read_line(line, cancel, cmd_to);
						if (drs == IdleStream::ReadStatus::Cancelled)
						{
							stream.send_all(next_tag() + " LOGOUT\r\n", nullptr, 1500);
							return IdleSessionOutcome::Cancelled;
						}
						if (drs != IdleStream::ReadStatus::Ok) return IdleSessionOutcome::Disconnected;
						if (is_tagged_response(line, idle_tag, idle_ok)) break;
						if (!process_untagged(line)) return IdleSessionOutcome::Disconnected;
					}
					if (!idle_ok) return IdleSessionOutcome::Disconnected;
				}
			}

			// Emit event immediately after cleanly closing the IDLE cycle
			if (pending_new_mail && on_event)
			{
				on_event(BM_WATCH_NEW_MAIL);
			}
			else if (pending_flags && on_event)
			{
				on_event(BM_WATCH_FLAGS_CHANGED);
			}
		}

		stream.send_all(next_tag() + " LOGOUT\r\n", nullptr, 1500);
		return IdleSessionOutcome::Cancelled;
	}
} // namespace bm
