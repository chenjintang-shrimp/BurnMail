#include "burnmail/burnmail.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (!(cond)) {                                                           \
            std::fprintf(stderr, "CHECK FAILED at %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            return 1;                                                            \
        }                                                                        \
    } while (0)

int main()
{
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
			std::strstr(req->authorize_url, "login.microsoftonline.com/common") !=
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

	bm_global_cleanup();
	std::printf("BurnMail C ABI smoke test passed!\n");
	return 0;
}
