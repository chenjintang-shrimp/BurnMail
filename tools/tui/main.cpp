#include "burnmail/burnmail.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#    include <windows.h>
#endif

namespace
{
	constexpr const char *kReset   = "\033[0m";
	constexpr const char *kBold    = "\033[1m";
	constexpr const char *kDim     = "\033[2m";
	constexpr const char *kCyan    = "\033[36m";
	constexpr const char *kGreen   = "\033[32m";
	constexpr const char *kYellow  = "\033[33m";
	constexpr const char *kRed     = "\033[31m";
	constexpr const char *kMagenta = "\033[35m";

	void init_console()
	{
		#if defined(_WIN32)
		SetConsoleOutputCP(CP_UTF8);
		SetConsoleCP(CP_UTF8);
		HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
		if (hOut != INVALID_HANDLE_VALUE)
		{
			DWORD mode = 0;
			if (GetConsoleMode(hOut, &mode))
			{
				SetConsoleMode(hOut, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
			}
		}
		#endif
	}

	void clear_screen()
	{
		std::cout << "\033[2J\033[H" << std::flush;
	}

	std::string prompt_line(const std::string &label, const std::string &default_val = "")
	{
		if (default_val.empty())
		{
			std::cout << kCyan << label << ": " << kReset << std::flush;
		}
		else
		{
			std::cout << kCyan << label << " [" << default_val << "]: " << kReset <<
					std::flush;
		}
		std::string line;
		if (!std::getline(std::cin, line))
		{
			return default_val;
		}
		if (!line.empty() && line.back() == '\r')
		{
			line.pop_back();
		}
		return line.empty() ? default_val : line;
	}

	uint16_t prompt_port(const std::string &label, uint16_t default_port)
	{
		std::string s = prompt_line(label, std::to_string(default_port));
		try
		{
			int v = std::stoi(s);
			if (v > 0 && v <= 65535) return static_cast<uint16_t>(v);
		} catch (...)
		{}
		return default_port;
	}

	bm_security_mode_t prompt_security(const std::string &label, bm_security_mode_t def)
	{
		std::string def_str = (def == BM_SECURITY_IMPLICIT_TLS)
			                      ? "tls"
			                      : (def == BM_SECURITY_STARTTLS ? "starttls" : "none");
		std::string s = prompt_line(label + " (tls/starttls/none)", def_str);
		for (char &c: s) c = static_cast<char>(std::tolower(
			static_cast<unsigned char>(c)));
		if (s == "starttls") return BM_SECURITY_STARTTLS;
		if (s == "none") return BM_SECURITY_NONE;
		return BM_SECURITY_IMPLICIT_TLS;
	}

	std::string format_date(int64_t ms)
	{
		if (ms <= 0) return "----/--/-- --:--";
		std::time_t t = static_cast<std::time_t>(ms / 1000);
		std::tm     lt{};
		#if defined(_WIN32)
		localtime_s(&lt, &t);
		#else
		localtime_r(&t, &lt);
		#endif
		char buf[32]{};
		std::snprintf(
			buf,
			sizeof(buf),
			"%04d-%02d-%02d %02d:%02d",
			lt.tm_year + 1900,
			lt.tm_mon + 1,
			lt.tm_mday,
			lt.tm_hour,
			lt.tm_min);
		return buf;
	}

	const char *role_name(bm_folder_role_t role)
	{
		switch (role)
		{
			case BM_FOLDER_INBOX:
				return "INBOX";
			case BM_FOLDER_SENT:
				return "SENT";
			case BM_FOLDER_DRAFTS:
				return "DRAFTS";
			case BM_FOLDER_TRASH:
				return "TRASH";
			case BM_FOLDER_JUNK:
				return "JUNK";
			case BM_FOLDER_ARCHIVE:
				return "ARCHIVE";
			case BM_FOLDER_ALL:
				return "ALL";
			default:
				return "";
		}
	}

	void print_error(const std::string &action, bm_status_t st, bm_error_t *err)
	{
		std::cout << kRed << "[ERR] " << action << " (status=" << static_cast<int>(st);
		if (err)
		{
			std::cout << ", detail=" << err->detail_code << "): " << (err->message
				? err->message
				: "");
		}
		else
		{
			std::cout << ")";
		}
		std::cout << kReset << "\n";
	}

	void BURNMAIL_CALL on_sync_progress(const bm_sync_progress_t *prog, void *)
	{
		if (!prog) return;
		std::cout << "\r" << kYellow << "Syncing... " << prog->fetched << " / " << prog->
				total << kReset << std::flush;
	}

	void BURNMAIL_CALL on_watch_event(
			const char *,
			const char *          folder_id,
			bm_watch_event_kind_t kind,
			void *
		)
	{
		const char *name = (kind == BM_WATCH_NEW_MAIL)
			                   ? "NEW_MAIL"
			                   : (kind == BM_WATCH_FLAGS_CHANGED)
				                     ? "FLAGS_CHANGED"
				                     : "DISCONNECTED";
		std::cout << "\n" << kMagenta << "[WATCH] " << (folder_id ? folder_id : "") <<
				" -> " << name << kReset << "\n";
	}

	void BURNMAIL_CALL on_token_refreshed(
		const char *account_id,
		const bm_oauth_tokens_t *,
		void *)
	{
		std::cout << kGreen << "[OAUTH] Refreshed access token for " << (
			account_id ? account_id : "") << kReset << "\n";
	}

	struct CachedMsgRef
	{
		std::string uid;
		std::string subject;
		uint32_t    flags = 0;
	};

	void print_header(
		const std::string &email,
		const std::string &folder,
		const std::string &proxy_desc)
	{
		std::cout << kBold << kCyan
				<< "========================================================================\n"
				<< "  BurnMail TUI v" << bm_version_string()
				<< "  |  " << email
				<< "  |  Folder: " << folder
				<< "  |  Proxy: " << proxy_desc << "\n"
				<< "========================================================================"
				<< kReset << "\n";
	}

	void wait_enter()
	{
		std::cout << kDim << "\nPress Enter to continue..." << kReset << std::flush;
		std::string dummy;
		std::getline(std::cin, dummy);
	}
} // namespace

int main()
{
	init_console();

	if (bm_global_init() != BM_OK)
	{
		std::cerr << "Failed to initialize BurnMail core.\n";
		return 1;
	}

	clear_screen();
	std::cout << kBold << kCyan << "BurnMail Core TUI (IMAP / SMTP / OAuth2)" << kReset <<
			"\n\n";

	// 1. Proxy configuration
	std::cout << "Proxy mode:\n"
			<< "  [1] System proxy (auto-detect, default)\n"
			<< "  [2] Direct (bypass system proxy)\n"
			<< "  [3] Manual proxy URL\n";
	std::string proxy_choice = prompt_line("Select proxy", "1");

	bm_proxy_config_t proxy_cfg{};
	std::string       manual_proxy_url;
	std::string       proxy_desc = "SYSTEM";
	if (proxy_choice == "2")
	{
		proxy_cfg.mode = BM_PROXY_DIRECT;
		proxy_desc     = "DIRECT";
	}
	else if (proxy_choice == "3")
	{
		proxy_cfg.mode   = BM_PROXY_MANUAL;
		manual_proxy_url = prompt_line(
			"Proxy URL (e.g. http://127.0.0.1:7890 or socks5h://127.0.0.1:7890)");
		proxy_cfg.proxy_url = manual_proxy_url.c_str();
		proxy_desc          = manual_proxy_url;
	}
	else
	{
		proxy_cfg.mode = BM_PROXY_SYSTEM;
	}

	std::string db_path = prompt_line("SQLite cache path", "burnmail_tui.db");

	bm_client_options_t client_opts{};
	client_opts.struct_size        = sizeof(client_opts);
	client_opts.db_path            = db_path.c_str();
	client_opts.proxy              = proxy_cfg;
	client_opts.on_token_refreshed = on_token_refreshed;

	bm_client_t *client = nullptr;
	bm_error_t * err    = nullptr;
	bm_status_t  st     = bm_client_create(&client_opts, &client, &err);
	if (st != BM_OK)
	{
		print_error("bm_client_create", st, err);
		bm_error_free(err);
		bm_global_cleanup();
		return 1;
	}

	// 2. Account setup
	std::cout << "\nAccount provider:\n"
			<< "  [1] Custom IMAP / SMTP (Password / App Password)\n"
			<< "  [2] Gmail (OAuth2 XOAUTH2)\n"
			<< "  [3] Outlook / Microsoft 365 (OAuth2 XOAUTH2)\n";
	std::string prov_choice = prompt_line("Select provider", "1");

	std::string email        = prompt_line("Email address");
	std::string display_name = prompt_line("Display name", "");
	std::string username     = prompt_line("Username", email);
	std::string password;
	std::string access_token;
	std::string refresh_token;
	int64_t     expires_at_ms = 0;

	std::string        imap_host,       smtp_host;
	uint16_t           imap_port = 993, smtp_port = 465;
	bm_security_mode_t imap_sec  = BM_SECURITY_IMPLICIT_TLS;
	bm_security_mode_t smtp_sec  = BM_SECURITY_IMPLICIT_TLS;

	bm_provider_kind_t provider  = BM_PROVIDER_IMAP_SMTP;
	bm_auth_kind_t     auth_kind = BM_AUTH_PASSWORD;

	bm_oauth_config_t oauth_cfg{};
	std::string       oauth_client_id, oauth_client_secret, oauth_redirect, oauth_tenant;
	bool              has_oauth_cfg = false;

	if (prov_choice == "2" || prov_choice == "3")
	{
		provider  = (prov_choice == "2") ? BM_PROVIDER_GMAIL : BM_PROVIDER_OUTLOOK;
		auth_kind = BM_AUTH_OAUTH2_XOAUTH2;

		std::string flow = prompt_line("Run interactive OAuth2 PKCE flow? (y/n)", "y");
		if (!flow.empty() && (flow[0] == 'y' || flow[0] == 'Y'))
		{
			oauth_client_id     = prompt_line("OAuth Client ID");
			oauth_client_secret = prompt_line("OAuth Client Secret (optional)", "");
			oauth_redirect      = prompt_line(
				"Redirect URI",
				"http://127.0.0.1:43210/callback");
			if (provider == BM_PROVIDER_OUTLOOK)
			{
				oauth_tenant = prompt_line("Outlook Tenant", "common");
			}

			oauth_cfg.struct_size = sizeof(oauth_cfg);
			oauth_cfg.provider    = (provider == BM_PROVIDER_GMAIL)
				                        ? BM_OAUTH_GMAIL
				                        : BM_OAUTH_OUTLOOK;
			oauth_cfg.client_id     = oauth_client_id.c_str();
			oauth_cfg.client_secret = oauth_client_secret.empty()
				                          ? nullptr
				                          : oauth_client_secret.c_str();
			oauth_cfg.redirect_uri = oauth_redirect.c_str();
			oauth_cfg.tenant = oauth_tenant.empty() ? nullptr : oauth_tenant.c_str();
			oauth_cfg.proxy = proxy_cfg;
			has_oauth_cfg = true;

			bm_oauth_auth_request_t *auth_req = nullptr;
			st = bm_oauth_build_auth_request(&oauth_cfg, &auth_req, &err);
			if (st != BM_OK)
			{
				print_error("bm_oauth_build_auth_request", st, err);
				bm_error_free(err);
				bm_client_destroy(client);
				bm_global_cleanup();
				return 1;
			}

			std::cout << "\n" << kYellow <<
					"Open this URL in your browser and authorize:\n" << kReset
					<< auth_req->authorize_url << "\n\n";
			std::string code = prompt_line("Paste the returned 'code' query parameter");

			bm_oauth_tokens_t *tokens = nullptr;
			st                        = bm_oauth_exchange_code(
				&oauth_cfg,
				code.c_str(),
				auth_req->code_verifier,
				nullptr,
				&tokens,
				&err);
			bm_oauth_auth_request_free(auth_req);
			if (st != BM_OK)
			{
				print_error("bm_oauth_exchange_code", st, err);
				bm_error_free(err);
				bm_client_destroy(client);
				bm_global_cleanup();
				return 1;
			}

			access_token  = tokens->access_token ? tokens->access_token : "";
			refresh_token = tokens->refresh_token ? tokens->refresh_token : "";
			expires_at_ms = tokens->expires_at_ms;
			bm_oauth_tokens_free(tokens);
			std::cout << kGreen << "[OK] OAuth2 token acquired!\n" << kReset;
		}
		else
		{
			access_token = prompt_line("Access Token");
		}
	}
	else
	{
		password  = prompt_line("Password / App Password");
		imap_host = prompt_line("IMAP Host (e.g. imap.qq.com / imap.gmail.com)");
		imap_port = prompt_port("IMAP Port", 993);
		imap_sec  = prompt_security(
			"IMAP Security",
			imap_port == 143 ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS);
		smtp_host = prompt_line("SMTP Host (e.g. smtp.qq.com / smtp.gmail.com)");
		smtp_port = prompt_port("SMTP Port", 465);
		smtp_sec  = prompt_security(
			"SMTP Security",
			smtp_port == 587 ? BM_SECURITY_STARTTLS : BM_SECURITY_IMPLICIT_TLS);
	}

	const std::string   account_id = "tui-main";
	bm_account_config_t acc_cfg{};
	acc_cfg.struct_size  = sizeof(acc_cfg);
	acc_cfg.account_id   = account_id.c_str();
	acc_cfg.email        = email.c_str();
	acc_cfg.display_name = display_name.empty() ? nullptr : display_name.c_str();
	acc_cfg.provider     = provider;
	acc_cfg.auth_kind    = auth_kind;
	if (!imap_host.empty())
	{
		acc_cfg.imap = {imap_host.c_str(), imap_port, imap_sec};
	}
	if (!smtp_host.empty())
	{
		acc_cfg.smtp = {smtp_host.c_str(), smtp_port, smtp_sec};
	}
	acc_cfg.username            = username.c_str();
	acc_cfg.password            = password.empty() ? nullptr : password.c_str();
	acc_cfg.access_token        = access_token.empty() ? nullptr : access_token.c_str();
	acc_cfg.refresh_token       = refresh_token.empty() ? nullptr : refresh_token.c_str();
	acc_cfg.token_expires_at_ms = expires_at_ms;
	acc_cfg.oauth               = has_oauth_cfg ? &oauth_cfg : nullptr;

	st = bm_account_upsert(client, &acc_cfg, &err);
	if (st != BM_OK)
	{
		print_error("bm_account_upsert", st, err);
		bm_error_free(err);
		bm_client_destroy(client);
		bm_global_cleanup();
		return 1;
	}

	std::string               active_folder = "INBOX";
	std::vector<CachedMsgRef> last_list;

	// 3. Main interactive loop
	while (true)
	{
		clear_screen();
		print_header(email, active_folder, proxy_desc);

		// Show top 15 cached messages in active folder
		last_list.clear();
		bm_message_summary_list_t *msgs = nullptr;
		if (bm_query_messages(
			client,
			account_id.c_str(),
			active_folder.c_str(),
			nullptr,
			0,
			15,
			&msgs,
			&err) == BM_OK && msgs)
		{
			if (msgs->count == 0)
			{
				std::cout << kDim << "  (No cached messages in " << active_folder <<
						". Press [s] to sync from IMAP.)\n" << kReset;
			}
			else
			{
				for (size_t i = 0; i < msgs->count; ++i)
				{
					const auto &m       = msgs->items[i];
					bool        unread  = (m.flags & BM_FLAG_SEEN) == 0;
					bool        starred = (m.flags & BM_FLAG_FLAGGED) != 0;
					std::cout << (unread ? kBold : kDim)
							<< " [" << (i + 1) << "] "
							<< (unread ? "*" : " ")
							<< (starred ? "!" : " ")
							<< " " << format_date(m.date_ms) << " | "
							<< (m.from.display_name
								    ? m.from.display_name
								    : (m.from.email ? m.from.email : ""))
							<< " | " << (m.subject ? m.subject : "(no subject)")
							<< kReset << "\n";
					last_list.push_back(
						{
							m.message_uid ? m.message_uid : "",
							m.subject ? m.subject : "",
							m.flags
						});
				}
			}
			bm_message_summary_list_free(msgs);
		}
		else
		{
			bm_error_free(err);
			err = nullptr;
		}

		std::cout << "\n" << kCyan
				<< "[t] Test IMAP+SMTP  [f] Folders  [s] Sync  [r] Read  [m] Toggle Read/Star\n"
				<< "[/] Search          [c] Compose & Send (SMTP)  [w] Watch  [q] Quit\n"
				<< kReset;
		std::string cmd = prompt_line("Command", "");
		if (cmd.empty()) continue;
		char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(cmd[0])));

		if (ch == 'q')
		{
			break;
		}
		else if (ch == 't')
		{
			std::cout << kYellow << "Testing IMAP & SMTP connection...\n" << kReset;
			st = bm_account_test_connection(client, account_id.c_str(), nullptr, &err);
			if (st == BM_OK)
			{
				std::cout << kGreen <<
						"[OK] Both IMAP and SMTP authenticated successfully!\n" << kReset;
			}
			else
			{
				print_error("bm_account_test_connection", st, err);
				bm_error_free(err);
				err = nullptr;
			}
			wait_enter();
		}
		else if (ch == 'f')
		{
			std::cout << kYellow << "Fetching remote IMAP folders...\n" << kReset;
			bm_folder_list_t *folders = nullptr;
			st                        = bm_list_folders(
				client,
				account_id.c_str(),
				true,
				nullptr,
				&folders,
				&err);
			if (st != BM_OK)
			{
				print_error("bm_list_folders", st, err);
				bm_error_free(err);
				err = nullptr;
				wait_enter();
				continue;
			}
			for (size_t i = 0; i < folders->count; ++i)
			{
				const auto &f  = folders->items[i];
				const char *rn = role_name(f.role);
				std::cout << "  [" << (i + 1) << "] " << (f.folder_id ? f.folder_id : "");
				if (rn[0] != '\0') std::cout << " " << kGreen << "[" << rn << "]" <<
						kReset;
				std::cout << "\n";
			}
			std::string pick = prompt_line("Switch to folder # (empty to cancel)", "");
			if (!pick.empty())
			{
				try
				{
					size_t idx = std::stoul(pick);
					if (idx >= 1 && idx <= folders->count && folders->items[idx - 1].
						folder_id)
					{
						active_folder = folders->items[idx - 1].folder_id;
					}
				} catch (...)
				{}
			}
			bm_folder_list_free(folders);
		}
		else if (ch == 's')
		{
			std::string limit_s   = prompt_line("Max initial messages to fetch", "20");
			uint32_t    max_fetch = 20;
			try
			{
				max_fetch = static_cast<uint32_t>(std::stoul(limit_s));
			} catch (...)
			{}
			st = bm_sync_folder(
				client,
				account_id.c_str(),
				active_folder.c_str(),
				max_fetch,
				on_sync_progress,
				nullptr,
				nullptr,
				&err);
			std::cout << "\n";
			if (st == BM_OK)
			{
				std::cout << kGreen << "[OK] Sync completed!\n" << kReset;
			}
			else
			{
				print_error("bm_sync_folder", st, err);
				bm_error_free(err);
				err = nullptr;
			}
			wait_enter();
		}
		else if (ch == 'r')
		{
			if (last_list.empty())
			{
				std::cout << kDim << "No messages in current list.\n" << kReset;
				wait_enter();
				continue;
			}
			std::string pick = prompt_line("Message # to read", "1");
			size_t      idx  = 0;
			try
			{
				idx = std::stoul(pick);
			} catch (...)
			{}
			if (idx < 1 || idx > last_list.size()) continue;

			bm_message_detail_t *detail = nullptr;
			st                          = bm_fetch_message(
				client,
				account_id.c_str(),
				active_folder.c_str(),
				last_list[idx - 1].uid.c_str(),
				nullptr,
				&detail,
				&err);
			if (st != BM_OK)
			{
				print_error("bm_fetch_message", st, err);
				bm_error_free(err);
				err = nullptr;
				wait_enter();
				continue;
			}

			clear_screen();
			std::cout << kBold << "Subject: " << kReset << (detail->summary.subject
				? detail->summary.subject
				: "") << "\n";
			std::cout << kBold << "From:    " << kReset
					<< (detail->summary.from.display_name
						    ? detail->summary.from.display_name
						    : "")
					<< " <" << (detail->summary.from.email
						            ? detail->summary.from.email
						            : "") << ">\n";
			std::cout << kBold << "Date:    " << kReset << format_date(
				detail->summary.date_ms) << "\n";
			if (detail->attachment_count > 0)
			{
				std::cout << kBold << "Attach:  " << kReset;
				for (size_t i = 0; i < detail->attachment_count; ++i)
				{
					if (i > 0) std::cout << ", ";
					std::cout << (detail->attachments[i].filename
						              ? detail->attachments[i].filename
						              : "file")
							<< " (" << detail->attachments[i].size_bytes << " B)";
				}
				std::cout << "\n";
			}
			std::cout <<
					"------------------------------------------------------------------------\n";
			if (detail->body_plain && detail->body_plain[0] != '\0')
			{
				std::cout << detail->body_plain << "\n";
			}
			else if (detail->body_html && detail->body_html[0] != '\0')
			{
				std::cout << kDim << "[HTML body]\n" << kReset << detail->body_html <<
						"\n";
			}
			else
			{
				std::cout << kDim << "(empty body)\n" << kReset;
			}
			bm_message_detail_free(detail);
			wait_enter();
		}
		else if (ch == 'm')
		{
			if (last_list.empty()) continue;
			std::string pick = prompt_line("Message #", "1");
			size_t      idx  = 0;
			try
			{
				idx = std::stoul(pick);
			} catch (...)
			{}
			if (idx < 1 || idx > last_list.size()) continue;
			std::string mode = prompt_line(
				"Action: (r)ead / (u)nread / (s)tar / (n)o-star",
				"r");
			uint32_t add_f = 0, rem_f = 0;
			if (mode == "r") add_f = BM_FLAG_SEEN;
			else if (mode == "u") rem_f = BM_FLAG_SEEN;
			else if (mode == "s") add_f = BM_FLAG_FLAGGED;
			else if (mode == "n") rem_f = BM_FLAG_FLAGGED;
			const char *uid_ptr = last_list[idx - 1].uid.c_str();
			st                  = bm_set_message_flags(
				client,
				account_id.c_str(),
				active_folder.c_str(),
				&uid_ptr,
				1,
				add_f,
				rem_f,
				nullptr,
				&err);
			if (st != BM_OK)
			{
				print_error("bm_set_message_flags", st, err);
				bm_error_free(err);
				err = nullptr;
				wait_enter();
			}
		}
		else if (ch == '/')
		{
			std::string                q   = prompt_line("Search keyword");
			bm_message_summary_list_t *res = nullptr;
			st                             = bm_query_messages(
				client,
				account_id.c_str(),
				active_folder.c_str(),
				q.c_str(),
				0,
				20,
				&res,
				&err);
			if (st == BM_OK && res)
			{
				std::cout << kGreen << "Found " << res->count << " matches:\n" << kReset;
				for (size_t i = 0; i < res->count; ++i)
				{
					const auto &m = res->items[i];
					std::cout << "  - " << format_date(m.date_ms) << " | "
							<< (m.from.email ? m.from.email : "") << " | "
							<< (m.subject ? m.subject : "") << "\n";
				}
				bm_message_summary_list_free(res);
			}
			else
			{
				print_error("bm_query_messages", st, err);
				bm_error_free(err);
				err = nullptr;
			}
			wait_enter();
		}
		else if (ch == 'c')
		{
			std::string to_email = prompt_line("To email");
			std::string subject  = prompt_line("Subject");
			std::cout << kCyan << "Body (end with a single '.' on its own line):\n" <<
					kReset;
			std::string body;
			std::string line;
			while (std::getline(std::cin, line))
			{
				if (!line.empty() && line.back() == '\r') line.pop_back();
				if (line == ".") break;
				body += line + "\r\n";
			}

			bm_address_t to_addr{nullptr, to_email.c_str()};
			bm_draft_t   draft{};
			draft.struct_size = sizeof(draft);
			draft.to          = &to_addr;
			draft.to_count    = 1;
			draft.subject     = subject.c_str();
			draft.body_plain  = body.c_str();

			std::cout << kYellow << "Sending via SMTP...\n" << kReset;
			st = bm_send_message(client, account_id.c_str(), &draft, nullptr, &err);
			if (st == BM_OK)
			{
				std::cout << kGreen << "[OK] Message sent!\n" << kReset;
			}
			else
			{
				print_error("bm_send_message", st, err);
				bm_error_free(err);
				err = nullptr;
			}
			wait_enter();
		}
		else if (ch == 'w')
		{
			bm_watch_handle_t *watch = nullptr;
			st                       = bm_folder_watch_start(
				client,
				account_id.c_str(),
				active_folder.c_str(),
				on_watch_event,
				nullptr,
				&watch,
				&err);
			if (st != BM_OK)
			{
				print_error("bm_folder_watch_start", st, err);
				bm_error_free(err);
				err = nullptr;
				wait_enter();
				continue;
			}
			std::cout << kGreen << "Watching " << active_folder <<
					"... Press Enter to stop.\n" << kReset;
			std::string dummy;
			std::getline(std::cin, dummy);
			bm_folder_watch_stop(watch);
		}
	}

	bm_client_destroy(client);
	bm_global_cleanup();
	return 0;
}
