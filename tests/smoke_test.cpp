#include "burnmail/burnmail.h"
#include "../ui/Common/BurnMailUriHelper.h"
#include "../ui/Common/QrCodeHelper.h"
#include "../ui/Common/AttachmentHelper.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                                            \
        }                                                                        \
    } while (0)

namespace {

void send_mock_lsp(const std::string &body)
{
	std::string frame = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
	std::fwrite(frame.data(), 1, frame.size(), stdout);
	std::fflush(stdout);
}

int run_mock_lsp_server()
{
#ifdef _WIN32
	_setmode(_fileno(stdin), _O_BINARY);
	_setmode(_fileno(stdout), _O_BINARY);
#endif
	for (;;)
	{
		std::string line;
		size_t      cl = 0;
		int         ch = 0;
		bool        got = false;
		while ((ch = std::fgetc(stdin)) != EOF)
		{
			if (ch == '\r') continue;
			if (ch == '\n')
			{
				if (line.empty()) { if (got) break; continue; }
				got = true;
				if (line.rfind("Content-Length:", 0) == 0)
					cl = static_cast<size_t>(std::strtoull(line.c_str() + 15, nullptr, 10));
				line.clear();
			}
			else line.push_back(static_cast<char>(ch));
		}
		if (!got || cl == 0) break;
		std::string body(cl, '\0');
		if (std::fread(body.data(), 1, cl, stdin) != cl) break;

		auto extract_id = [&]() -> std::string {
			auto p = body.find("\"id\":");
			if (p == std::string::npos) return "null";
			p += 5;
			while (p < body.size() && (body[p] == ' ' || body[p] == '\t')) ++p;
			size_t e = p;
			while (e < body.size() && body[e] >= '0' && body[e] <= '9') ++e;
			return body.substr(p, e - p);
		};

		if (body.find("\"method\":\"initialize\"") != std::string::npos)
		{
			send_mock_lsp("{\"jsonrpc\":\"2.0\",\"id\":" + extract_id() + ",\"result\":{\"capabilities\":{\"textDocumentSync\":1,\"hoverProvider\":true,\"completionProvider\":{}}}}");
		}
		else if (body.find("\"method\":\"textDocument/didOpen\"") != std::string::npos)
		{
			send_mock_lsp("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":\"file:///draft.typ\",\"diagnostics\":[{\"range\":{\"start\":{\"line\":0,\"character\":2},\"end\":{\"line\":0,\"character\":8}},\"severity\":2,\"code\":\"W01\",\"message\":\"Mock Typst warning\"}]}}");
		}
		else if (body.find("\"method\":\"textDocument/completion\"") != std::string::npos)
		{
			send_mock_lsp("{\"jsonrpc\":\"2.0\",\"id\":" + extract_id() + ",\"result\":{\"isIncomplete\":false,\"items\":[{\"label\":\"#heading\",\"kind\":3,\"detail\":\"Typst heading\",\"insertText\":\"#heading[\"}]}}");
		}
		else if (body.find("\"method\":\"textDocument/hover\"") != std::string::npos)
		{
			send_mock_lsp("{\"jsonrpc\":\"2.0\",\"id\":" + extract_id() + ",\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":\"**#heading** renders a section heading\"}}}");
		}
		else if (body.find("\"method\":\"tinymist/exportPdf\"") != std::string::npos)
		{
			send_mock_lsp("{\"jsonrpc\":\"2.0\",\"id\":" + extract_id() + ",\"result\":{\"exported\":true}}");
		}
		else if (body.find("\"method\":\"shutdown\"") != std::string::npos)
		{
			send_mock_lsp("{\"jsonrpc\":\"2.0\",\"id\":" + extract_id() + ",\"result\":null}");
		}
		else if (body.find("\"method\":\"exit\"") != std::string::npos)
		{
			break;
		}
	}
	return 0;
}

} // namespace

int main(int argc, char **argv)
{
	if (argc > 1 && std::strcmp(argv[1], "--mock-lsp") == 0)
	{
		return run_mock_lsp_server();
	}
	CHECK(bm_abi_version() == BURNMAIL_ABI_VERSION);
	CHECK(std::strcmp(bm_version_string(), "0.1.0") == 0);
	CHECK(bm_global_init() == BM_OK);

	// 1. Test Gmail OAuth2 + PKCE URL generation
	{
		bm_oauth_config_t cfg{};
		cfg.struct_size  = sizeof(cfg);
		cfg.provider     = BM_OAUTH_GMAIL;
		cfg.client_id    = "test-gmail-client-id";
		cfg.redirect_uri = "http://127.0.0.1:43210/callback";

		bm_oauth_auth_request_t *req = nullptr;
		bm_error_t *             err = nullptr;
		CHECK(bm_oauth_build_auth_request(&cfg, &req, &err) == BM_OK);
		CHECK(err == nullptr);
		CHECK(req != nullptr);
		CHECK(std::strstr(req->authorize_url, "accounts.google.com") != nullptr);
		CHECK(std::strstr(req->authorize_url, "code_challenge_method=S256") != nullptr);
		CHECK(std::strstr(req->authorize_url, "access_type=offline") != nullptr);
		CHECK(req->state && std::strlen(req->state) > 16);
		CHECK(req->code_verifier && std::strlen(req->code_verifier) > 32);
		bm_oauth_auth_request_free(req);
	}

	// 2. Test Outlook OAuth2 + PKCE URL generation
	{
		bm_oauth_config_t cfg{};
		cfg.struct_size  = sizeof(cfg);
		cfg.provider     = BM_OAUTH_OUTLOOK;
		cfg.client_id    = "test-outlook-client-id";
		cfg.redirect_uri = "http://127.0.0.1:43210/callback";

		bm_oauth_auth_request_t *req = nullptr;
		bm_error_t *             err = nullptr;
		CHECK(bm_oauth_build_auth_request(&cfg, &req, &err) == BM_OK);
		CHECK(err == nullptr);
		CHECK(req != nullptr);
		CHECK(
			std::strstr(req->authorize_url, "login.microsoftonline.com/consumers") !=
			nullptr);
		CHECK(std::strstr(req->authorize_url, "IMAP.AccessAsUser.All") != nullptr);
		bm_oauth_auth_request_free(req);
	}

	// 3. Test Client creation (in-memory SQLite, default BM_PROXY_SYSTEM) & Account CRUD
	{
		bm_client_options_t opts{};
		opts.struct_size = sizeof(opts);
		opts.db_path     = ":memory:";
		CHECK(opts.proxy.mode == BM_PROXY_SYSTEM);

		bm_client_t *client = nullptr;
		bm_error_t * err    = nullptr;
		CHECK(bm_client_create(&opts, &client, &err) == BM_OK);
		CHECK(err == nullptr);
		CHECK(client != nullptr);

		bm_account_config_t acc{};
		acc.struct_size  = sizeof(acc);
		acc.account_id   = "acc-1";
		acc.email        = "alice@gmail.com";
		acc.display_name = "Alice";
		acc.provider     = BM_PROVIDER_GMAIL;
		acc.auth_kind    = BM_AUTH_OAUTH2_XOAUTH2;
		acc.access_token = "dummy-token";

		CHECK(bm_account_upsert(client, &acc, &err) == BM_OK);
		CHECK(err == nullptr);

		// Local cached folder list should succeed (empty)
		bm_folder_list_t *folders = nullptr;
		CHECK(bm_list_folders(client, "acc-1", false, nullptr, &folders, &err) == BM_OK);
		CHECK(folders != nullptr);
		CHECK(folders->count == 0);
		bm_folder_list_free(folders);

		// Unified inbox query across all accounts should succeed (empty)
		bm_message_summary_list_t *unified = nullptr;
		CHECK(bm_query_unified_messages(client, BM_FOLDER_INBOX, nullptr, 0, 50, &unified, &err) == BM_OK);
		CHECK(unified != nullptr);
		CHECK(unified->count == 0);
		bm_message_summary_list_free(unified);

		// JMAP should cleanly return BM_ERR_UNSUPPORTED
		bm_account_config_t jmap_acc{};
		jmap_acc.struct_size = sizeof(jmap_acc);
		jmap_acc.account_id  = "acc-jmap";
		jmap_acc.email       = "bob@fastmail.com";
		jmap_acc.provider    = BM_PROVIDER_JMAP;
		CHECK(bm_account_upsert(client, &jmap_acc, &err) == BM_ERR_UNSUPPORTED);
		CHECK(err != nullptr);
		bm_error_free(err);
		err = nullptr;

		CHECK(bm_account_remove(client, "acc-1", &err) == BM_OK);
		bm_client_destroy(client);
	}

	// 4. Test cooperative cancellation token
	{
		bm_cancel_token_t *tok = bm_cancel_token_create();
		CHECK(tok != nullptr);
		CHECK(!bm_cancel_token_is_cancelled(tok));
		bm_cancel_token_cancel(tok);
		CHECK(bm_cancel_token_is_cancelled(tok));
		bm_cancel_token_destroy(tok);
	}

	// 5. Test litehtml HTML renderer draw commands & link hit-test
	{
		const char *html =
				"<html><body style='margin:0;padding:8px;background:#ffffff'>"
				"<div style='background:#eef6ff;border:1px solid #3366cc;padding:8px'>"
				"<a href='https://example.com/welcome'>Click BurnMail</a>"
				"</div></body></html>";

		bm_html_doc_t *doc = nullptr;
		bm_error_t *   err = nullptr;
		CHECK(bm_html_doc_create(html, nullptr, nullptr, &doc, &err) == BM_OK);
		CHECK(err == nullptr);
		CHECK(doc != nullptr);

		float content_w = 0.0f, content_h = 0.0f;
		CHECK(bm_html_doc_layout(doc, 600.0f, &content_w, &content_h) == BM_OK);
		CHECK(content_w > 0.0f && content_h > 0.0f);

		bm_draw_list_t *draw_list = nullptr;
		CHECK(bm_html_doc_paint(doc, 0.0f, 0.0f, nullptr, &draw_list, &err) == BM_OK);
		CHECK(draw_list != nullptr);
		CHECK(draw_list->count > 0);

		bool  saw_fill   = false;
		bool  saw_text   = false;
		bool  saw_border = false;
		float link_x     = 0.0f, link_y = 0.0f;
		for (size_t i = 0; i < draw_list->count; ++i)
		{
			const auto &c = draw_list->commands[i];
			if (c.kind == BM_DRAW_FILL_RECT) saw_fill = true;
			if (c.kind == BM_DRAW_BORDER) saw_border = true;
			if (c.kind == BM_DRAW_TEXT && c.text && std::strstr(c.text, "Click") !=
				nullptr)
			{
				saw_text = true;
				link_x   = c.rect.x + c.rect.width * 0.5f;
				link_y   = c.rect.y + c.rect.height * 0.5f;
			}
		}
		CHECK(saw_fill);
		CHECK(saw_border);
		CHECK(saw_text);

		char *hit_url = bm_html_doc_hit_test_link(doc, link_x, link_y);
		CHECK(hit_url != nullptr);
		CHECK(std::strcmp(hit_url, "https://example.com/welcome") == 0);
		bm_string_free(hit_url);

		bm_draw_list_free(draw_list);
		bm_html_doc_destroy(doc);
	}

	// 6. Test GFM + GitHub Alerts + LaTeX fallback & pluggable math PNG callback
	{
		const char *md =
			"# BurnMail Release\n\n"
			"> [!NOTE]\n"
			"> Supports **GFM**, ~~strikethrough~~, and $E = mc^2$!\n\n"
			"- [x] Multi-account unified inbox\n"
			"- [ ] Tinymist LSP bridge\n\n"
			"| Engine | Status |\n"
			"| :--- | ---: |\n"
			"| md4c | Ready |\n\n"
			"$$\\sum_{i=1}^{n} \\frac{\\alpha_i}{2}$$\n";

		bm_compiled_markdown_t *compiled = nullptr;
		bm_error_t *            err      = nullptr;
		CHECK(bm_markdown_compile(md, std::strlen(md), nullptr, &compiled, &err) == BM_OK);
		CHECK(err == nullptr);
		CHECK(compiled != nullptr);
		CHECK(compiled->html != nullptr);
		CHECK(compiled->plain_text != nullptr);
		CHECK(std::strstr(compiled->html, "<table") != nullptr);
		CHECK(std::strstr(compiled->html, "<del>strikethrough</del>") != nullptr);
		CHECK(std::strstr(compiled->html, "☑") != nullptr);
		CHECK(std::strstr(compiled->html, "☐") != nullptr);
		CHECK(std::strstr(compiled->html, "Note") != nullptr);
		CHECK(std::strstr(compiled->html, "mc<sup") != nullptr);
		CHECK(std::strstr(compiled->html, "∑") != nullptr);
		CHECK(compiled->inline_asset_count == 0);
		bm_compiled_markdown_free(compiled);

		// Now test pluggable math-to-PNG callback producing inline CID assets
		auto fake_math_cb = [](const char *, size_t, bool, bm_math_render_output_t *out, void *) -> bool
		{
			static const uint8_t kStubPng[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
			out->png_bytes = static_cast<uint8_t *>(std::malloc(sizeof(kStubPng)));
			std::memcpy(out->png_bytes, kStubPng, sizeof(kStubPng));
			out->png_len = sizeof(kStubPng);
			out->display_height = 18.0f;
			return true;
		};

		bm_markdown_options_t mopts{};
		mopts.struct_size = sizeof(mopts);
		mopts.math_renderer = fake_math_cb;
		bm_compiled_markdown_t *with_png = nullptr;
		CHECK(bm_markdown_compile(md, std::strlen(md), &mopts, &with_png, &err) == BM_OK);
		CHECK(with_png != nullptr);
		CHECK(with_png->inline_asset_count == 2);
		CHECK(std::strcmp(with_png->inline_assets[0].content_id, "math-1@burnmail") == 0);
		CHECK(std::strcmp(with_png->inline_assets[1].content_id, "math-2@burnmail") == 0);
		CHECK(std::strstr(with_png->html, "cid:math-1@burnmail") != nullptr);
		CHECK(std::strstr(with_png->html, "cid:math-2@burnmail") != nullptr);
		bm_compiled_markdown_free(with_png);
	}

	// 7. Test generic stdio JSON-RPC LSP bridge end-to-end (self re-exec --mock-lsp)
	{
		const char *mock_args[1] = {"--mock-lsp"};
		bm_lsp_options_t lopts{};
		lopts.struct_size     = sizeof(lopts);
		lopts.command         = argv[0];
		lopts.args            = mock_args;
		lopts.arg_count       = 1;
		lopts.init_timeout_ms = 3000;

		bm_lsp_session_t *lsp = nullptr;
		bm_error_t       *err = nullptr;
		CHECK(bm_lsp_session_start(&lopts, &lsp, &err) == BM_OK);
		CHECK(err == nullptr);
		CHECK(lsp != nullptr);
		CHECK(bm_lsp_session_is_alive(lsp));

		CHECK(bm_lsp_did_open(lsp, "file:///draft.typ", "typst", 1, "= Hello\n#hea", &err) == BM_OK);
		CHECK(bm_lsp_did_change(lsp, "file:///draft.typ", 2, "= Hello\n#head", &err) == BM_OK);

		// Wait briefly for async publishDiagnostics notification to arrive
		bm_lsp_diagnostic_list_t *diags = nullptr;
		for (int attempt = 0; attempt < 20; ++attempt)
		{
			CHECK(bm_lsp_poll_diagnostics(lsp, "file:///draft.typ", &diags, &err) == BM_OK);
			if (diags && diags->count > 0) break;
			bm_lsp_diagnostic_list_free(diags);
			diags = nullptr;
			std::this_thread::sleep_for(std::chrono::milliseconds(25));
		}
		CHECK(diags != nullptr && diags->count == 1);
		CHECK(diags->items[0].severity == 2);
		CHECK(std::strcmp(diags->items[0].code, "W01") == 0);
		CHECK(std::strcmp(diags->items[0].message, "Mock Typst warning") == 0);
		bm_lsp_diagnostic_list_free(diags);

		bm_lsp_completion_list_t *comp = nullptr;
		CHECK(bm_lsp_complete(lsp, "file:///draft.typ", 1, 5, 2000, &comp, &err) == BM_OK);
		CHECK(comp != nullptr && comp->count == 1);
		CHECK(std::strcmp(comp->items[0].label, "#heading") == 0);
		CHECK(std::strcmp(comp->items[0].insert_text, "#heading[") == 0);
		bm_lsp_completion_list_free(comp);

		bm_lsp_hover_t *hover = nullptr;
		CHECK(bm_lsp_hover(lsp, "file:///draft.typ", 1, 2, 2000, &hover, &err) == BM_OK);
		CHECK(hover != nullptr && hover->contents != nullptr);
		CHECK(std::strstr(hover->contents, "#heading") != nullptr);
		bm_lsp_hover_free(hover);

		char *raw_res = nullptr;
		CHECK(bm_lsp_raw_request(lsp, "tinymist/exportPdf", "{\"uri\":\"file:///draft.typ\"}", 2000, &raw_res, &err) == BM_OK);
		CHECK(raw_res != nullptr && std::strstr(raw_res, "\"exported\":true") != nullptr);
		bm_string_free(raw_res);

		CHECK(bm_lsp_did_close(lsp, "file:///draft.typ", &err) == BM_OK);
		bm_lsp_session_stop(lsp);
	}

	// 8. Test Typst compiler with cross-workspace external template #import (when typst CLI is installed)
	{
		if (bm_typst_is_available(nullptr))
		{
			namespace fs = std::filesystem;
			std::error_code ec;
			fs::path base_tmp = fs::temp_directory_path(ec);
			fs::path ext_tpl_dir = base_tmp / "burnmail_ext_tpl_ws";
			fs::path draft_ws    = base_tmp / "burnmail_draft_ws";
			fs::create_directories(ext_tpl_dir, ec);
			fs::create_directories(draft_ws, ec);

			fs::path tpl_file = ext_tpl_dir / "letter_tpl.typ";
			{
				std::ofstream ofs(tpl_file, std::ios::binary | std::ios::trunc);
				ofs << "#let greet(who) = [*Hello, #who!*]\n";
			}

			// Reference external template from a completely separate workspace directory via relative `../` path!
			const std::string typ_src =
				"#import \"../burnmail_ext_tpl_ws/letter_tpl.typ\": greet\n"
				"= BurnMail Typst Cross-Workspace Test\n"
				"#greet[BurnMail]\n"
				"$ -2/4 = -1/2, quad sum_(k=1)^oo 1/k^2 = pi^2/6 $\n";

			bm_typst_options_t topts{};
			topts.struct_size = sizeof(topts);
			topts.flags       = BM_TYPST_DEFAULT; // Cross-workspace templates enabled by default
			std::string wd    = draft_ws.string();
			topts.working_dir = wd.c_str();

			bm_compiled_markdown_t *res = nullptr;
			bm_error_t             *err = nullptr;
			CHECK(bm_typst_compile(typ_src.c_str(), typ_src.size(), &topts, &res, &err) == BM_OK);
			CHECK(err == nullptr);
			CHECK(res != nullptr);
			CHECK(res->html != nullptr);
			// Prose & template output MUST be real selectable HTML, NOT a full-page screenshot!
			CHECK(std::strstr(res->html, "BurnMail Typst Cross-Workspace Test") != nullptr);
			CHECK(std::strstr(res->html, "<strong>Hello, BurnMail!</strong>") != nullptr);
			// ONLY the math equation is embedded as a crisp PNG with protective white matte for dark-mode clients!
			CHECK(res->inline_asset_count == 1);
			CHECK(std::strcmp(res->inline_assets[0].content_id, "typst-math-1@burnmail") == 0);
			CHECK(res->inline_assets[0].data_len > 64);
			CHECK(res->inline_assets[0].data[0] == 0x89 && res->inline_assets[0].data[1] == 'P');
			CHECK(std::strstr(res->html, "cid:typst-math-1@burnmail") != nullptr);
			CHECK(std::strstr(res->html, "background:#ffffff") != nullptr);
			bm_compiled_markdown_free(res);

			fs::remove_all(ext_tpl_dir, ec);
			fs::remove_all(draft_ws, ec);
		}
	}

	// 9. Live Tinymist LSP integration test (when `tinymist` is installed in PATH)
	{
		char *tm_path = nullptr;
		bm_error_t *err = nullptr;
		if (bm_lsp_find_server("tinymist", &tm_path, &err) == BM_OK && tm_path && tm_path[0])
		{
			const char *tm_args[1] = {"lsp"};
			bm_lsp_options_t lopts{};
			lopts.struct_size       = sizeof(lopts);
			lopts.command           = tm_path;
			lopts.args              = tm_args;
			lopts.arg_count         = 1;
			lopts.init_options_json = "{\"exportPdf\":\"never\"}";
			lopts.init_timeout_ms   = 5000;

			bm_lsp_session_t *lsp = nullptr;
			CHECK(bm_lsp_session_start(&lopts, &lsp, &err) == BM_OK);
			CHECK(lsp != nullptr && bm_lsp_session_is_alive(lsp));

			namespace fs = std::filesystem;
			std::error_code ec;
			fs::path p = fs::temp_directory_path(ec) / "burnmail_tinymist_live.typ";
			std::string uri = p.generic_string();
			if (!uri.empty() && uri[0] != '/') uri = "file:///" + uri;
			else uri = "file://" + uri;

			CHECK(bm_lsp_did_open(lsp, uri.c_str(), "typst", 1, "= Hello\n#hea", &err) == BM_OK);
			bm_lsp_completion_list_t *comp = nullptr;
			CHECK(bm_lsp_complete(lsp, uri.c_str(), 1, 4, 4000, &comp, &err) == BM_OK);
			CHECK(comp != nullptr && comp->count > 0);
			bm_lsp_completion_list_free(comp);

			CHECK(bm_lsp_did_close(lsp, uri.c_str(), &err) == BM_OK);
			bm_lsp_session_stop(lsp);
		}
		bm_string_free(tm_path);
		bm_error_free(err);
	}

	// 10. Test bundled ./Tools/lsp/* discovery, custom search dir, direct path, and explicit override
	{
		namespace fs = std::filesystem;
		std::error_code ec;
		fs::path orig_cwd = fs::current_path(ec);
		fs::path sandbox  = fs::temp_directory_path(ec) / "burnmail_lsp_discovery_test";
		fs::remove_all(sandbox, ec);

		fs::path tools_lsp   = sandbox / "Tools" / "lsp";
		fs::path sub_dir     = tools_lsp / "my-bundled";
		fs::path custom_dir  = sandbox / "custom_bins";
		fs::create_directories(sub_dir, ec);
		fs::create_directories(custom_dir, ec);

#ifdef _WIN32
		fs::path bundled_bin  = sub_dir / "bm_fake_lsp.exe";
		fs::path prefixed_bin = tools_lsp / "bm_prefixed_lsp-windows-x64.exe";
		fs::path override_bin = custom_dir / "custom_tinymist.exe";
#else
		fs::path bundled_bin  = sub_dir / "bm_fake_lsp";
		fs::path prefixed_bin = tools_lsp / "bm_prefixed_lsp-linux-x86_64";
		fs::path override_bin = custom_dir / "custom_tinymist";
#endif
		auto touch_exec = [&](const fs::path &p)
		{
			{
				std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
				ofs << "#!/bin/sh\n";
			}
#ifndef _WIN32
			fs::permissions(p, fs::perms::owner_all | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::replace, ec);
#endif
		};
		touch_exec(bundled_bin);
		touch_exec(prefixed_bin);
		touch_exec(override_bin);

		fs::current_path(sandbox, ec);
		bm_lsp_clear_search_overrides();

		// 10a. Fallback to ./Tools/lsp/*/<exe>
		char *found = nullptr;
		bm_error_t *err = nullptr;
		CHECK(bm_lsp_find_server("bm_fake_lsp", &found, &err) == BM_OK);
		CHECK(found != nullptr && std::strstr(found, "bm_fake_lsp") != nullptr);
		bm_string_free(found); found = nullptr;
		bm_error_free(err); err = nullptr;

		// 10b. Platform-suffixed release binary inside ./Tools/lsp/
		CHECK(bm_lsp_find_server("bm_prefixed_lsp", &found, &err) == BM_OK);
		CHECK(found != nullptr && std::strstr(found, "bm_prefixed_lsp-") != nullptr);
		bm_string_free(found); found = nullptr;
		bm_error_free(err); err = nullptr;

		// 10c. Explicit runtime override takes highest priority
		std::string ov_str = override_bin.string();
		CHECK(bm_lsp_set_server_path("bm_fake_lsp", ov_str.c_str(), &err) == BM_OK);
		CHECK(bm_lsp_find_server("bm_fake_lsp", &found, &err) == BM_OK);
		CHECK(found != nullptr && std::strstr(found, "custom_tinymist") != nullptr);
		bm_string_free(found); found = nullptr;
		bm_error_free(err); err = nullptr;

		// 10d. Clear override + custom search dir
		bm_lsp_clear_search_overrides();
		std::string cdir_str = custom_dir.string();
		CHECK(bm_lsp_add_search_dir(cdir_str.c_str(), &err) == BM_OK);
		CHECK(bm_lsp_find_server("custom_tinymist", &found, &err) == BM_OK);
		CHECK(found != nullptr && std::strstr(found, "custom_tinymist") != nullptr);
		bm_string_free(found); found = nullptr;
		bm_error_free(err); err = nullptr;

		// 10e. Direct path lookup
		CHECK(bm_lsp_find_server(ov_str.c_str(), &found, &err) == BM_OK);
		CHECK(found != nullptr && std::strstr(found, "custom_tinymist") != nullptr);
		bm_string_free(found); found = nullptr;
		bm_error_free(err); err = nullptr;

		// 10f. lsp.json explicit mapping inside ./Tools/lsp/lsp.json
		bm_lsp_clear_search_overrides();
		{
			std::ofstream ofs(tools_lsp / "lsp.json", std::ios::binary | std::ios::trunc);
			ofs << "{\"servers\":{\"bm_json_lsp\":\"../../custom_bins/custom_tinymist\"}}\n";
		}
		CHECK(bm_lsp_find_server("bm_json_lsp", &found, &err) == BM_OK);
		CHECK(found != nullptr && std::strstr(found, "custom_tinymist") != nullptr);
		bm_string_free(found); found = nullptr;
		bm_error_free(err); err = nullptr;

		bm_lsp_clear_search_overrides();

		// 10g. Test bundled ./Tools/typst/* discovery via bm_typst_find_binary()
		{
			fs::path tools_typst = sandbox / "Tools" / "typst" / "bundled";
			fs::create_directories(tools_typst, ec);
#ifdef _WIN32
			fs::path fake_typst = tools_typst / "typst.exe";
#else
			fs::path fake_typst = tools_typst / "typst";
#endif
			touch_exec(fake_typst);
			std::string td = tools_typst.string();
			char *tpath = nullptr;
			CHECK(bm_typst_find_binary(td.c_str(), &tpath, &err) == BM_OK);
			CHECK(tpath != nullptr && std::strstr(tpath, "typst") != nullptr);
			bm_string_free(tpath); tpath = nullptr;
			bm_error_free(err); err = nullptr;

			// Also verify default auto-discovery resolves either PATH typst or bundled ./Tools/typst/*
			CHECK(bm_typst_find_binary(nullptr, &tpath, &err) == BM_OK);
			CHECK(tpath != nullptr && tpath[0] != '\0');
			bm_string_free(tpath); tpath = nullptr;
			bm_error_free(err); err = nullptr;
		}

		fs::current_path(orig_cwd, ec);
		fs::remove_all(sandbox, ec);
	}

	// 11. Test Outlook default client_id resolution + RFC 8252 Loopback OAuth2 start/cancel
	{
		char *cid = nullptr;
		char *tenant = nullptr;
		bm_error_t *err = nullptr;
		CHECK(bm_oauth_resolve_client_id(BM_OAUTH_OUTLOOK, &cid, &tenant, &err) == BM_OK);
		CHECK(cid != nullptr && std::strlen(cid) >= 16);
		CHECK(tenant != nullptr && std::strcmp(tenant, "consumers") == 0);

		bm_oauth_config_t ocfg{};
		ocfg.struct_size = sizeof(ocfg);
		ocfg.provider    = BM_OAUTH_OUTLOOK;
		ocfg.client_id   = cid;
		ocfg.tenant      = tenant;

		bm_oauth_loopback_t *lb = nullptr;
		char *auth_url = nullptr;
		CHECK(bm_oauth_loopback_start(&ocfg, 0, &lb, &auth_url, &err) == BM_OK);
		CHECK(lb != nullptr && auth_url != nullptr);
		CHECK(bm_oauth_loopback_port(lb) > 0);
		CHECK(std::strstr(auth_url, "login.microsoftonline.com/consumers/oauth2/v2.0/authorize") != nullptr);
		CHECK(std::strstr(auth_url, "IMAP.AccessAsUser.All") != nullptr);
		CHECK(std::strstr(auth_url, "SMTP.Send") != nullptr);
		CHECK(std::strstr(auth_url, "openid") != nullptr);
		CHECK(std::strstr(auth_url, "code_challenge_method=S256") != nullptr);

		// Cancel loopback immediately so finish returns BM_ERR_CANCELLED cleanly
		bm_oauth_loopback_cancel(lb);
		bm_oauth_tokens_t *tok = nullptr;
		CHECK(bm_oauth_loopback_finish(lb, 2000, nullptr, &tok, &err) == BM_ERR_CANCELLED);
		CHECK(tok == nullptr);
		bm_error_free(err); err = nullptr;

		bm_oauth_loopback_free(lb);
		bm_string_free(auth_url);
		bm_string_free(cid);
		bm_string_free(tenant);
	}

	// 12. Test cross-platform AttachmentHelper (UTF-8 filenames, MIME guessing, size formatting,
	//     file read/write round-trip, inline vs visible attachment filtering) & C ABI attachment guard
	{
		using namespace BurnMail::UiCommon;
		CHECK(FormatByteSize(512) == "512 B");
		CHECK(FormatByteSize(2048) == "2.0 KB");
		CHECK(FormatByteSize(3u * 1024u * 1024u) == "3.00 MB");
		CHECK(SanitizeAttachmentFilename("../dir/report:2026?.pdf") == "_dir_report_2026_.pdf");
		CHECK(SanitizeAttachmentFilename("...") == "attachment.bin");
		CHECK(GuessMimeTypeFromFilename("photo.PNG") == "image/png");
		CHECK(GuessMimeTypeFromFilename("spec.pdf") == "application/pdf");
		CHECK(GuessMimeTypeFromFilename("archive.zip") == "application/zip");
		CHECK(GuessMimeTypeFromFilename("unknown.xyz") == "application/octet-stream");

		namespace fs = std::filesystem;
		std::error_code ec;
		fs::path tmp_dir = fs::temp_directory_path(ec) / "burnmail_att_test";
		fs::remove_all(tmp_dir, ec);
		fs::create_directories(tmp_dir, ec);

		std::string src_path = PathToUtf8(tmp_dir) + "/烧信测试_BurnMail.txt";
		std::string dst_path = PathToUtf8(tmp_dir) + "/saved_烧信测试.txt";
		const std::string payload = "Hello BurnMail attachment bytes \x01\x02\x03 UTF-8 附件测试!";
		std::string io_err;
		CHECK(WriteBytesToFile(src_path, reinterpret_cast<const uint8_t *>(payload.data()), payload.size(), io_err));

		DraftAttachment da;
		CHECK(ReadFileToDraftAttachment(src_path, da, io_err));
		CHECK(da.filename == "烧信测试_BurnMail.txt");
		CHECK(da.mime_type == "text/plain");
		CHECK(da.bytes.size() == payload.size());
		CHECK(std::memcmp(da.bytes.data(), payload.data(), payload.size()) == 0);

		// Enforce size limit rejection
		DraftAttachment too_big;
		CHECK(!ReadFileToDraftAttachment(src_path, too_big, io_err, 8));
		CHECK(!io_err.empty());

		CHECK(WriteBytesToFile(dst_path, da.bytes.data(), da.bytes.size(), io_err));
		DraftAttachment roundtrip;
		CHECK(ReadFileToDraftAttachment(dst_path, roundtrip, io_err));
		CHECK(roundtrip.bytes == da.bytes);

		// ExtractVisibleAttachments should skip inline CID images and keep normal attachments
		bm_attachment_meta_t metas[2]{};
		metas[0].part_id    = const_cast<char *>("1.2");
		metas[0].filename   = const_cast<char *>("math.png");
		metas[0].mime_type  = const_cast<char *>("image/png");
		metas[0].content_id = const_cast<char *>("math-1@burnmail");
		metas[0].size_bytes = 128;
		metas[0].is_inline  = true;

		metas[1].part_id    = const_cast<char *>("2");
		metas[1].filename   = const_cast<char *>("烧信测试_BurnMail.pdf");
		metas[1].mime_type  = const_cast<char *>("application/pdf");
		metas[1].content_id = const_cast<char *>("");
		metas[1].size_bytes = 4096;
		metas[1].is_inline  = false;

		bm_message_detail_t detail{};
		detail.attachments      = metas;
		detail.attachment_count = 2;
		auto visible = ExtractVisibleAttachments(&detail);
		CHECK(visible.size() == 1);
		CHECK(visible[0].part_id == "2");
		CHECK(visible[0].filename == "烧信测试_BurnMail.pdf");
		CHECK(visible[0].size_bytes == 4096);

		// C ABI bm_fetch_attachment invalid-arg & missing-account guards
		bm_client_options_t copts{};
		copts.struct_size = sizeof(copts);
		copts.db_path     = ":memory:";
		bm_client_t *cli  = nullptr;
		bm_error_t  *err  = nullptr;
		CHECK(bm_client_create(&copts, &cli, &err) == BM_OK);
		uint8_t *att_bytes = nullptr;
		size_t   att_len   = 0;
		CHECK(bm_fetch_attachment(cli, "missing", "INBOX", "1", "2", nullptr, &att_bytes, &att_len, &err) != BM_OK);
		CHECK(att_bytes == nullptr && att_len == 0);
		bm_error_free(err);
		bm_client_destroy(cli);

		fs::remove_all(tmp_dir, ec);
	}

	// 13. End-to-end RFC 2177 IMAP IDLE test against real loopback mock IMAP server
	{
#ifdef _WIN32
		using SockT = SOCKET;
		constexpr SockT kBadSock = INVALID_SOCKET;
		auto close_sock = [](SockT s) { if (s != INVALID_SOCKET) closesocket(s); };
		WSADATA wsa{};
		WSAStartup(MAKEWORD(2, 2), &wsa);
#else
		using SockT = int;
		constexpr SockT kBadSock = -1;
		auto close_sock = [](SockT s) { if (s >= 0) close(s); };
#endif
		SockT listen_fd = ::socket(AF_INET, SOCK_STREAM, 0);
		CHECK(listen_fd != kBadSock);
		int one = 1;
		::setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&one), sizeof(one));

		sockaddr_in addr{};
		addr.sin_family      = AF_INET;
		addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		addr.sin_port        = 0;
		CHECK(::bind(listen_fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0);
		CHECK(::listen(listen_fd, 4) == 0);

		sockaddr_in bound{};
#ifdef _WIN32
		int bound_len = sizeof(bound);
#else
		socklen_t bound_len = sizeof(bound);
#endif
		CHECK(::getsockname(listen_fd, reinterpret_cast<sockaddr *>(&bound), &bound_len) == 0);
		uint16_t port = ntohs(bound.sin_port);
		CHECK(port > 0);

		std::atomic<int> idle_entries{0};
		std::atomic<int> done_received{0};
		std::atomic<bool> stop_server{false};

		std::thread mock_server([&]() {
			auto send_str = [&](SockT c, const std::string &s) {
				::send(c, s.data(), static_cast<int>(s.size()), 0);
			};
			auto read_line = [&](SockT c, std::string &buf, std::string &line) -> bool {
				while (!stop_server.load()) {
					size_t nl = buf.find('\n');
					if (nl != std::string::npos) {
						line = buf.substr(0, nl);
						if (!line.empty() && line.back() == '\r') line.pop_back();
						buf.erase(0, nl + 1);
						return true;
					}
					char tmp[512];
					int n = ::recv(c, tmp, sizeof(tmp), 0);
					if (n <= 0) return false;
					buf.append(tmp, static_cast<size_t>(n));
				}
				return false;
			};

			SockT client_fd = ::accept(listen_fd, nullptr, nullptr);
			if (client_fd == kBadSock) return;

			send_str(client_fd, "* OK [CAPABILITY IMAP4rev1 IDLE AUTH=PLAIN] Mock BurnMail IMAP ready\r\n");
			std::string buf, line;
			while (read_line(client_fd, buf, line)) {
				size_t sp = line.find(' ');
				if (sp == std::string::npos) continue;
				std::string tag = line.substr(0, sp);
				std::string cmd = line.substr(sp + 1);
				if (cmd.rfind("LOGIN ", 0) == 0) {
					send_str(client_fd, tag + " OK LOGIN completed\r\n");
				} else if (cmd.rfind("CAPABILITY", 0) == 0) {
					send_str(client_fd, "* CAPABILITY IMAP4rev1 IDLE\r\n" + tag + " OK CAPABILITY completed\r\n");
				} else if (cmd.rfind("EXAMINE ", 0) == 0 || cmd.rfind("SELECT ", 0) == 0) {
					send_str(client_fd, "* 5 EXISTS\r\n* OK [UIDVALIDITY 42] ok\r\n* OK [UIDNEXT 100] ok\r\n" + tag + " OK [READ-ONLY] EXAMINE completed\r\n");
				} else if (cmd == "IDLE") {
					int n = ++idle_entries;
					send_str(client_fd, "+ idling\r\n");
					if (n == 1) {
						std::this_thread::sleep_for(std::chrono::milliseconds(60));
						send_str(client_fd, "* 6 EXISTS\r\n");
					} else if (n == 2) {
						std::this_thread::sleep_for(std::chrono::milliseconds(60));
						send_str(client_fd, "* 2 EXPUNGE\r\n");
					}
					std::string done_line;
					if (!read_line(client_fd, buf, done_line)) break;
					if (done_line == "DONE") {
						++done_received;
						send_str(client_fd, tag + " OK IDLE terminated\r\n");
					}
				} else if (cmd == "LOGOUT") {
					send_str(client_fd, "* BYE logging out\r\n" + tag + " OK LOGOUT completed\r\n");
					break;
				} else {
					send_str(client_fd, tag + " OK\r\n");
				}
			}
			close_sock(client_fd);
		});

		struct IdleTestCtx {
			std::mutex                     mu;
			std::condition_variable        cv;
			std::vector<bm_watch_event_kind_t> events;
		} ctx;

		auto watch_cb = [](const char *, const char *, bm_watch_event_kind_t kind, void *ud) {
			auto *c = static_cast<IdleTestCtx *>(ud);
			std::lock_guard<std::mutex> lk(c->mu);
			c->events.push_back(kind);
			c->cv.notify_all();
		};

		bm_client_options_t copts{};
		copts.struct_size = sizeof(copts);
		copts.db_path     = ":memory:";
		copts.proxy.mode  = BM_PROXY_DIRECT;
		bm_client_t *cli  = nullptr;
		bm_error_t  *err  = nullptr;
		CHECK(bm_client_create(&copts, &cli, &err) == BM_OK);

		bm_account_config_t acc{};
		acc.struct_size   = sizeof(acc);
		acc.account_id    = "idle-acc";
		acc.email         = "idle@example.com";
		acc.provider      = BM_PROVIDER_IMAP_SMTP;
		acc.auth_kind     = BM_AUTH_PASSWORD;
		acc.password      = "secret";
		acc.imap.host     = "127.0.0.1";
		acc.imap.port     = port;
		acc.imap.security = BM_SECURITY_NONE;
		CHECK(bm_account_upsert(cli, &acc, &err) == BM_OK);

		bm_watch_handle_t *watch = nullptr;
		CHECK(bm_folder_watch_start(cli, "idle-acc", "INBOX", watch_cb, &ctx, &watch, &err) == BM_OK);
		CHECK(watch != nullptr);

		{
			std::unique_lock<std::mutex> lk(ctx.mu);
			bool got_both = ctx.cv.wait_for(lk, std::chrono::seconds(5), [&]() {
				return ctx.events.size() >= 2;
			});
			CHECK(got_both);
			CHECK(ctx.events[0] == BM_WATCH_NEW_MAIL);
			CHECK(ctx.events[1] == BM_WATCH_FLAGS_CHANGED);
		}

		// Wait briefly for 3rd IDLE entry, then verify responsive bm_folder_watch_stop()
		auto stop_t0 = std::chrono::steady_clock::now();
		bm_folder_watch_stop(watch);
		auto stop_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - stop_t0).count();
		CHECK(stop_ms < 2500);
		CHECK(idle_entries.load() >= 2);
		CHECK(done_received.load() >= 2);

		stop_server.store(true);
		close_sock(listen_fd);
		if (mock_server.joinable()) mock_server.join();
		bm_client_destroy(cli);
	}

	// Test 14: Offline local drafts persistence (save with binary attachment -> list -> update -> reopen DB -> get -> delete)
	{
		auto temp_db = (std::filesystem::temp_directory_path() / "burnmail_drafts_test.db").string();
		std::error_code ec;
		std::filesystem::remove(temp_db, ec);

		std::string draft_id;
		const uint8_t att_payload[] = {0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A};

		{
			bm_client_options_t copts{};
			copts.struct_size = sizeof(copts);
			copts.db_path     = temp_db.c_str();
			bm_client_t *cli  = nullptr;
			bm_error_t  *err  = nullptr;
			CHECK(bm_client_create(&copts, &cli, &err) == BM_OK);

			bm_local_draft_attachment_t att{};
			att.filename  = const_cast<char *>("sketch.png");
			att.mime_type = const_cast<char *>("image/png");
			att.data      = const_cast<uint8_t *>(att_payload);
			att.data_len  = sizeof(att_payload);

			bm_local_draft_t d{};
			d.account_id       = const_cast<char *>("offline@example.com");
			d.to               = const_cast<char *>("friend@example.com");
			d.subject          = const_cast<char *>("Half-written draft");
			d.body             = const_cast<char *>("= Typst Heading\n\nStill writing...");
			d.format           = const_cast<char *>("typst");
			d.attachments      = &att;
			d.attachment_count = 1;

			char *saved_id = nullptr;
			CHECK(bm_local_draft_save(cli, &d, &saved_id, &err) == BM_OK);
			CHECK(saved_id != nullptr && saved_id[0] != '\0');
			draft_id = saved_id;
			bm_string_free(saved_id);

			// List should omit blobs but report attachment_count == 1
			bm_local_draft_list_t *list = nullptr;
			CHECK(bm_local_draft_list(cli, nullptr, &list, &err) == BM_OK);
			CHECK(list != nullptr && list->count == 1);
			CHECK(std::strcmp(list->items[0].draft_id, draft_id.c_str()) == 0);
			CHECK(list->items[0].attachment_count == 1);
			CHECK(list->items[0].attachments == nullptr);
			bm_local_draft_list_free(list);

			// Update same draft_id
			d.draft_id = const_cast<char *>(draft_id.c_str());
			d.subject  = const_cast<char *>("Updated draft subject");
			CHECK(bm_local_draft_save(cli, &d, &saved_id, &err) == BM_OK);
			CHECK(std::strcmp(saved_id, draft_id.c_str()) == 0);
			bm_string_free(saved_id);

			bm_client_destroy(cli);
		}

		// Reopen database from disk to prove offline persistence
		{
			bm_client_options_t copts{};
			copts.struct_size = sizeof(copts);
			copts.db_path     = temp_db.c_str();
			bm_client_t *cli  = nullptr;
			bm_error_t  *err  = nullptr;
			CHECK(bm_client_create(&copts, &cli, &err) == BM_OK);

			bm_local_draft_t *loaded = nullptr;
			CHECK(bm_local_draft_get(cli, draft_id.c_str(), &loaded, &err) == BM_OK);
			CHECK(loaded != nullptr);
			CHECK(std::strcmp(loaded->subject, "Updated draft subject") == 0);
			CHECK(std::strcmp(loaded->format, "typst") == 0);
			CHECK(loaded->attachment_count == 1 && loaded->attachments != nullptr);
			CHECK(loaded->attachments[0].data_len == sizeof(att_payload));
			CHECK(std::memcmp(loaded->attachments[0].data, att_payload, sizeof(att_payload)) == 0);
			bm_local_draft_free(loaded);

			CHECK(bm_local_draft_delete(cli, draft_id.c_str(), &err) == BM_OK);
			bm_local_draft_list_t *list = nullptr;
			CHECK(bm_local_draft_list(cli, nullptr, &list, &err) == BM_OK);
			CHECK(list != nullptr && list->count == 0);
			bm_local_draft_list_free(list);

			bm_client_destroy(cli);
		}

		std::filesystem::remove(temp_db, ec);
	}

	// 15. burnmail:// custom URL protocol config export/import + compose deep-link test
	{
		BurnMail::Uri::ConfigPayload cfg{};
		cfg.settings.present              = true;
		cfg.settings.theme_mode           = "Dark";
		cfg.settings.design_style         = "M2Classic";
		cfg.settings.accent_index         = 2;
		cfg.settings.use_dynamic_color    = false;
		cfg.settings.auto_refresh_minutes = 5;
		cfg.settings.keep_alive_enabled   = true;

		BurnMail::Uri::ExportedAccount acc{};
		acc.account_id   = "alice@lincube.top";
		acc.email        = "alice@lincube.top";
		acc.display_name = "Alice";
		acc.password     = "super-secret-pass";
		acc.imap_host    = "imap.lincube.top";
		acc.imap_port    = 993;
		acc.smtp_host    = "smtp.lincube.top";
		acc.smtp_port    = 465;
		acc.direct_proxy = true;
		cfg.accounts.push_back(acc);

		// Safe export must strip credentials
		std::string safe_uri = BurnMail::Uri::EncodeImportUri(cfg, false);
		CHECK(safe_uri.rfind("burnmail://import?v=1&d=", 0) == 0);
		auto parsed_safe = BurnMail::Uri::ParseBurnMailUri(safe_uri);
		CHECK(parsed_safe.kind == BurnMail::Uri::ActionKind::ImportConfig);
		CHECK(!parsed_safe.import_payload.includes_credentials);
		CHECK(parsed_safe.import_payload.accounts.size() == 1);
		CHECK(parsed_safe.import_payload.accounts[0].email == "alice@lincube.top");
		CHECK(parsed_safe.import_payload.accounts[0].password.empty());
		CHECK(parsed_safe.import_payload.settings.present);
		CHECK(parsed_safe.import_payload.settings.auto_refresh_minutes == 5);
		CHECK(parsed_safe.import_payload.settings.design_style == "M2Classic");

		// Full export preserves credentials & server settings
		std::string full_uri = BurnMail::Uri::EncodeImportUri(cfg, true);
		auto parsed_full = BurnMail::Uri::ParseBurnMailUri(full_uri);
		CHECK(parsed_full.kind == BurnMail::Uri::ActionKind::ImportConfig);
		CHECK(parsed_full.import_payload.includes_credentials);
		CHECK(parsed_full.import_payload.accounts.size() == 1);
		CHECK(parsed_full.import_payload.accounts[0].password == "super-secret-pass");
		CHECK(parsed_full.import_payload.accounts[0].direct_proxy);

		// Compose deep-link decoding
		auto parsed_compose = BurnMail::Uri::ParseBurnMailUri(
			"burnmail://compose?to=bob%40example.com&subject=Hello%20BurnMail&body=Line1%0ALine2");
		CHECK(parsed_compose.kind == BurnMail::Uri::ActionKind::Compose);
		CHECK(parsed_compose.compose_to == "bob@example.com");
		CHECK(parsed_compose.compose_subject == "Hello BurnMail");
		CHECK(parsed_compose.compose_body == "Line1\nLine2");

		// 16. LAN one-time AES-256-GCM pairing + offline PIN-encrypted multi-part QR + C++ QR matrix
		{
			// Build a huge realistic payload (3 Outlook accounts with 1KB refresh tokens each => >3KB total)
			std::string big_token(1050, 'R');
			std::string huge_json = "{\"v\":1,\"c\":true,\"a\":["
				"{\"id\":\"o1@outlook.com\",\"em\":\"o1@outlook.com\",\"ak\":1,\"rt\":\"" + big_token + "\"},"
				"{\"id\":\"o2@outlook.com\",\"em\":\"o2@outlook.com\",\"ak\":1,\"rt\":\"" + big_token + "\"},"
				"{\"id\":\"o3@outlook.com\",\"em\":\"o3@outlook.com\",\"ak\":1,\"rt\":\"" + big_token + "\"}"
				"]}";
			CHECK(huge_json.size() > 3200);

			// 16a. LAN one-time AES-256-GCM pairing server + fetch + burn-after-read
			bm_transfer_lan_t *lan = nullptr;
			char              *pair_uri = nullptr;
			bm_error_t        *err = nullptr;
			CHECK(bm_transfer_lan_start(huge_json.c_str(), huge_json.size(), 60, &lan, &pair_uri, &err) == BM_OK);
			CHECK(lan != nullptr && pair_uri != nullptr);
			std::string uri_str(pair_uri);
			bm_string_free(pair_uri);
			// Pairing QR URI must stay super compact (< 180 chars => QR V5-V7!) even for >3KB payloads
			CHECK(uri_str.rfind("burnmail://pair?v=2&", 0) == 0);
			CHECK(uri_str.size() < 200);

			auto qr_lan = BurnMail::Qr::Encode(uri_str, BurnMail::Qr::EccLevel::Low);
			CHECK(qr_lan.Valid() && qr_lan.version <= 9);
			CHECK(qr_lan.Get(0, 0) && qr_lan.Get(3, 3) && !qr_lan.Get(1, 1) && qr_lan.Get(8, qr_lan.size - 8));

			// Fetch over loopback/LAN and verify lossless decryption
			char *fetched = nullptr;
			CHECK(bm_transfer_lan_fetch(uri_str.c_str(), 4000, &fetched, &err) == BM_OK);
			CHECK(fetched != nullptr && huge_json == fetched);
			bm_string_free(fetched);
			CHECK(bm_transfer_lan_status(lan, nullptr) == BM_TRANSFER_LAN_DELIVERED);

			// Second fetch MUST fail because the one-time session is burned
			char *second = nullptr;
			CHECK(bm_transfer_lan_fetch(uri_str.c_str(), 1500, &second, &err) != BM_OK);
			CHECK(second == nullptr);
			bm_error_free(err);
			err = nullptr;
			bm_transfer_lan_stop(lan);

			// 16b. Offline PBKDF2+AES-256-GCM PIN-encrypted multi-part QR (chunked + out-of-order reassembly)
			char *frames_cstr = nullptr;
			CHECK(bm_transfer_offline_encode(huge_json.c_str(), huge_json.size(), "482910", 420, &frames_cstr, &err) == BM_OK);
			CHECK(frames_cstr != nullptr);
			std::vector<std::string> frames;
			{
				std::istringstream iss(frames_cstr);
				std::string ln;
				while (std::getline(iss, ln)) {
					if (!ln.empty()) frames.push_back(ln);
				}
			}
			bm_string_free(frames_cstr);
			CHECK(frames.size() >= 8); // >3200 bytes split into crisp scannable chunks
			for (const auto &f : frames) {
				auto qf = BurnMail::Qr::Encode(f, BurnMail::Qr::EccLevel::Low);
				CHECK(qf.Valid() && qf.version <= 17);
			}

			// Reverse frame order to prove order-independent reassembly
			std::reverse(frames.begin(), frames.end());
			std::string reversed_joined;
			for (size_t i = 0; i < frames.size(); ++i) {
				if (i > 0) reversed_joined += "\n";
				reversed_joined += frames[i];
			}

			// Wrong PIN must be rejected by AES-GCM tag
			char *wrong_out = nullptr;
			CHECK(bm_transfer_offline_decode(reversed_joined.c_str(), "000000", &wrong_out, &err) == BM_ERR_AUTH_FAILED);
			CHECK(wrong_out == nullptr);
			bm_error_free(err);
			err = nullptr;

			// Correct PIN restores every single byte losslessly
			char *restored = nullptr;
			CHECK(bm_transfer_offline_decode(reversed_joined.c_str(), "482910", &restored, &err) == BM_OK);
			CHECK(restored != nullptr && huge_json == restored);
			bm_string_free(restored);
		}
	}

	// 17. HTML document free text selection (select_all, forward/backward range, word selection, UTF-8/CJK)
	{
		bm_html_doc_t *doc = nullptr;
		bm_error_t    *err = nullptr;
		const char *html =
			"<html><body style='margin:0;padding:8px;font-size:16px;line-height:24px;'>"
			"<p>Hello BurnMail world!</p>"
			"<p>你好世界，欢迎使用 BurnMail 客户端。</p>"
			"</body></html>";
		CHECK(bm_html_doc_create(html, "https://example.com/", nullptr, &doc, &err) == BM_OK);
		CHECK(doc != nullptr);

		float cw = 0.0f, ch = 0.0f;
		CHECK(bm_html_doc_layout(doc, 480.0f, &cw, &ch) == BM_OK);
		CHECK(ch > 24.0f);

		// Select All across both paragraphs
		bm_text_selection_t *all_sel = nullptr;
		CHECK(bm_html_doc_select_all(doc, &all_sel, &err) == BM_OK);
		CHECK(all_sel != nullptr && all_sel->selected_text != nullptr);
		std::string all_text(all_sel->selected_text);
		CHECK(all_text.find("Hello") != std::string::npos);
		CHECK(all_text.find("BurnMail") != std::string::npos);
		CHECK(all_text.find("你好世界") != std::string::npos);
		CHECK(all_text.find("客户端") != std::string::npos);
		CHECK(all_sel->rect_count >= 2);

		// Forward vs backward drag selection must yield identical text & highlight rects
		bm_rect_t r0 = all_sel->rects[0];
		bm_rect_t r1 = all_sel->rects[all_sel->rect_count - 1];
		float x_start = r0.x + 2.0f;
		float y_start = r0.y + r0.height * 0.5f;
		float x_end   = r1.x + r1.width - 2.0f;
		float y_end   = r1.y + r1.height * 0.5f;

		bm_text_selection_t *fwd_sel = nullptr;
		bm_text_selection_t *rev_sel = nullptr;
		CHECK(bm_html_doc_select_range(doc, x_start, y_start, x_end, y_end, &fwd_sel, &err) == BM_OK);
		CHECK(bm_html_doc_select_range(doc, x_end, y_end, x_start, y_start, &rev_sel, &err) == BM_OK);
		CHECK(fwd_sel != nullptr && rev_sel != nullptr);
		CHECK(std::strcmp(fwd_sel->selected_text, rev_sel->selected_text) == 0);
		CHECK(fwd_sel->rect_count == rev_sel->rect_count);
		CHECK(fwd_sel->rect_count >= 2);
		CHECK(std::string(fwd_sel->selected_text).find("BurnMail") != std::string::npos);

		// Word selection on first line ("Hello")
		bm_text_selection_t *word_sel = nullptr;
		CHECK(bm_html_doc_select_word(doc, r0.x + 10.0f, y_start, &word_sel, &err) == BM_OK);
		CHECK(word_sel != nullptr && word_sel->selected_text != nullptr);
		CHECK(std::string(word_sel->selected_text) == "Hello");
		CHECK(word_sel->rect_count == 1);

		// Word selection on Chinese phrase stops cleanly before CJK comma
		bm_text_selection_t *cjk_word = nullptr;
		CHECK(bm_html_doc_select_word(doc, r1.x + 12.0f, y_end, &cjk_word, &err) == BM_OK);
		CHECK(cjk_word != nullptr && cjk_word->selected_text != nullptr);
		CHECK(std::string(cjk_word->selected_text) == "你好世界");

		bm_text_selection_free(cjk_word);
		bm_text_selection_free(word_sel);
		bm_text_selection_free(rev_sel);
		bm_text_selection_free(fwd_sel);
		bm_text_selection_free(all_sel);
		bm_html_doc_destroy(doc);
	}

	bm_global_cleanup();
	std::printf("BurnMail C ABI smoke test passed!\n");
	return 0;
}
