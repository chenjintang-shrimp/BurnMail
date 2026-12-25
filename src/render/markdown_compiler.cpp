#include "burnmail/markdown.h"

#include "core/error_util.hpp"

#include <md4c.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bm
{
	namespace
	{
		struct ThemePalette
		{
			const char *bg;
			const char *fg;
			const char *muted;
			const char *border;
			const char *code_bg;
			const char *table_hdr_bg;
			const char *link;
			const char *quote_bar;
			const char *quote_bg;
			const char *math_bg;
			const char *check_done;
			const char *check_todo;
		};

		constexpr ThemePalette kLightTheme{
			"#ffffff",
			"#1f2328",
			"#59636e",
			"#d0d7de",
			"#f6f8fa",
			"#f6f8fa",
			"#0969da",
			"#d0d7de",
			"#f6f8fa",
			"#f6f8fa",
			"#1a7f37",
			"#8c959f"
		};

		constexpr ThemePalette kDarkTheme{
			"#1f1f1f",
			"#e6edf3",
			"#9198a1",
			"#3d444d",
			"#2a2f36",
			"#262c33",
			"#58a6ff",
			"#3d444d",
			"#252a30",
			"#262b32",
			"#3fb950",
			"#8b949e"
		};

		void append_escaped_html(std::string &out, std::string_view s)
		{
			out.reserve(out.size() + s.size());
			for (char c : s)
			{
				switch (c)
				{
					case '&': out += "&amp;"; break;
					case '<': out += "&lt;"; break;
					case '>': out += "&gt;"; break;
					case '"': out += "&quot;"; break;
					case '\'': out += "&#39;"; break;
					default: out.push_back(c); break;
				}
			}
		}

		bool is_safe_url(std::string_view url)
		{
			while (!url.empty() && std::isspace(static_cast<unsigned char>(url.front())))
			{
				url.remove_prefix(1);
			}
			std::string lower;
			lower.reserve(std::min<size_t>(url.size(), 16));
			for (size_t i = 0; i < url.size() && i < 16; ++i)
			{
				char c = url[i];
				if (c == ':' || c == '/' || c == '?' || c == '#')
				{
					lower.push_back(c);
					break;
				}
				lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
			}
			if (lower == "javascript:" || lower == "vbscript:" || lower == "data:")
			{
				return false;
			}
			return true;
		}

		std::string extract_brace_group(std::string_view src, size_t &pos)
		{
			while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos])))
			{
				++pos;
			}
			if (pos >= src.size()) return {};
			if (src[pos] != '{')
			{
				// Single command or single character
				if (src[pos] == '\\')
				{
					size_t start = pos++;
					while (pos < src.size() && std::isalpha(static_cast<unsigned char>(src[pos])))
					{
						++pos;
					}
					if (pos == start + 1 && pos < src.size()) ++pos;
					return std::string(src.substr(start, pos - start));
				}
				return std::string(1, src[pos++]);
			}
			++pos; // skip '{'
			size_t start = pos;
			int    depth = 1;
			while (pos < src.size() && depth > 0)
			{
				if (src[pos] == '\\' && pos + 1 < src.size())
				{
					pos += 2;
					continue;
				}
				if (src[pos] == '{') ++depth;
				else if (src[pos] == '}') --depth;
				if (depth > 0) ++pos;
			}
			std::string inner(src.substr(start, pos - start));
			if (pos < src.size() && src[pos] == '}') ++pos;
			return inner;
		}

		const std::unordered_map<std::string_view, const char *> &latex_symbol_table()
		{
			static const std::unordered_map<std::string_view, const char *> kTable = {
				{"alpha", "α"}, {"beta", "β"}, {"gamma", "γ"}, {"delta", "δ"},
				{"epsilon", "ε"}, {"varepsilon", "ε"}, {"zeta", "ζ"}, {"eta", "η"},
				{"theta", "θ"}, {"vartheta", "ϑ"}, {"iota", "ι"}, {"kappa", "κ"},
				{"lambda", "λ"}, {"mu", "μ"}, {"nu", "ν"}, {"xi", "ξ"},
				{"pi", "π"}, {"varpi", "ϖ"}, {"rho", "ρ"}, {"sigma", "σ"},
				{"tau", "τ"}, {"upsilon", "υ"}, {"phi", "φ"}, {"varphi", "φ"},
				{"chi", "χ"}, {"psi", "ψ"}, {"omega", "ω"},
				{"Gamma", "Γ"}, {"Delta", "Δ"}, {"Theta", "Θ"}, {"Lambda", "Λ"},
				{"Xi", "Ξ"}, {"Pi", "Π"}, {"Sigma", "Σ"}, {"Upsilon", "Υ"},
				{"Phi", "Φ"}, {"Psi", "Ψ"}, {"Omega", "Ω"},
				{"infty", "∞"}, {"pm", "±"}, {"mp", "∓"}, {"times", "×"},
				{"div", "÷"}, {"cdot", "·"}, {"cdots", "⋯"}, {"ldots", "…"},
				{"dots", "…"}, {"le", "≤"}, {"leq", "≤"}, {"ge", "≥"},
				{"geq", "≥"}, {"ne", "≠"}, {"neq", "≠"}, {"approx", "≈"},
				{"equiv", "≡"}, {"sim", "∼"}, {"simeq", "≃"}, {"propto", "∝"},
				{"to", "→"}, {"rightarrow", "→"}, {"leftarrow", "←"},
				{"leftrightarrow", "↔"}, {"Rightarrow", "⇒"}, {"Leftarrow", "⇐"},
				{"Leftrightarrow", "⇔"}, {"mapsto", "↦"},
				{"forall", "∀"}, {"exists", "∃"}, {"in", "∈"}, {"notin", "∉"},
				{"ni", "∋"}, {"subset", "⊂"}, {"subseteq", "⊆"}, {"supset", "⊃"},
				{"supseteq", "⊇"}, {"cup", "∪"}, {"cap", "∩"}, {"emptyset", "∅"},
				{"varnothing", "∅"}, {"neg", "¬"}, {"land", "∧"}, {"lor", "∨"},
				{"sum", "∑"}, {"prod", "∏"}, {"int", "∫"}, {"iint", "∬"},
				{"oint", "∮"}, {"partial", "∂"}, {"nabla", "∇"}, {"degree", "°"},
				{"angle", "∠"}, {"perp", "⊥"}, {"parallel", "∥"}, {"star", "⋆"},
				{"circ", "∘"}, {"bullet", "•"}, {"oplus", "⊕"}, {"otimes", "⊗"},
				{"ell", "ℓ"}, {"hbar", "ℏ"}, {"Re", "ℜ"}, {"Im", "ℑ"},
				{"aleph", "ℵ"}, {"quad", "&emsp;"}, {"qquad", "&emsp;&emsp;"}
			};
			return kTable;
		}

		std::string format_latex_inner(std::string_view src, bool is_display)
		{
			const auto &syms = latex_symbol_table();
			std::string out;
			out.reserve(src.size() * 2);

			size_t i = 0;
			while (i < src.size())
			{
				char c = src[i];
				if (c == '\\')
				{
					++i;
					if (i >= src.size()) break;
					char next = src[i];
					if (!std::isalpha(static_cast<unsigned char>(next)))
					{
						++i;
						if (next == '\\') out += "<br/>";
						else if (next == ',' || next == ';' || next == ':' || next == ' ') out += "&thinsp;";
						else if (next == '!') {}
						else append_escaped_html(out, std::string_view(&next, 1));
						continue;
					}
					size_t cmd_start = i;
					while (i < src.size() && std::isalpha(static_cast<unsigned char>(src[i])))
					{
						++i;
					}
					std::string_view cmd = src.substr(cmd_start, i - cmd_start);

					if (cmd == "frac" || cmd == "dfrac" || cmd == "tfrac")
					{
						std::string num = extract_brace_group(src, i);
						std::string den = extract_brace_group(src, i);
						out += "<span style=\"white-space:nowrap;padding:0 2px;\"><sup style=\"font-size:0.82em;\">";
						out += format_latex_inner(num, false);
						out += "</sup>&#x2044;<sub style=\"font-size:0.82em;\">";
						out += format_latex_inner(den, false);
						out += "</sub></span>";
					}
					else if (cmd == "sqrt")
					{
						std::string arg = extract_brace_group(src, i);
						out += "√<span style=\"border-top:1px solid currentColor;padding:0 2px;\">";
						out += format_latex_inner(arg, false);
						out += "</span>";
					}
					else if (cmd == "text" || cmd == "mathrm" || cmd == "operatorname")
					{
						std::string arg = extract_brace_group(src, i);
						out += "<span style=\"font-style:normal;\">";
						append_escaped_html(out, arg);
						out += "</span>";
					}
					else if (cmd == "mathbf" || cmd == "boldsymbol" || cmd == "bm")
					{
						std::string arg = extract_brace_group(src, i);
						out += "<strong style=\"font-style:normal;\">";
						out += format_latex_inner(arg, false);
						out += "</strong>";
					}
					else if (cmd == "mathbb")
					{
						std::string arg = extract_brace_group(src, i);
						if (arg == "R") out += "ℝ";
						else if (arg == "N") out += "ℕ";
						else if (arg == "Z") out += "ℤ";
						else if (arg == "Q") out += "ℚ";
						else if (arg == "C") out += "ℂ";
						else if (arg == "E") out += "𝔼";
						else if (arg == "P") out += "ℙ";
						else
						{
							out += "<strong style=\"font-style:normal;\">";
							append_escaped_html(out, arg);
							out += "</strong>";
						}
					}
					else if (cmd == "left" || cmd == "right" || cmd == "big" || cmd == "Big" || cmd == "displaystyle")
					{
						// Delimiter sizing commands: skip command, let following delimiter render naturally
					}
					else
					{
						auto it = syms.find(cmd);
						if (it != syms.end())
						{
							out += it->second;
						}
						else
						{
							// Known function names (sin, cos, lim, log, etc.) render upright
							out += "<span style=\"font-style:normal;\">";
							append_escaped_html(out, cmd);
							out += "</span>";
						}
					}
				}
				else if (c == '^')
				{
					++i;
					std::string arg = extract_brace_group(src, i);
					out += "<sup style=\"font-size:0.78em;line-height:0;\">";
					out += format_latex_inner(arg, false);
					out += "</sup>";
				}
				else if (c == '_')
				{
					++i;
					std::string arg = extract_brace_group(src, i);
					out += "<sub style=\"font-size:0.78em;line-height:0;\">";
					out += format_latex_inner(arg, false);
					out += "</sub>";
				}
				else if (c == '{' || c == '}')
				{
					++i;
				}
				else
				{
					append_escaped_html(out, std::string_view(&c, 1));
					++i;
				}
			}
			return out;
		}

		struct OwnedInlineAsset
		{
			std::string          content_id;
			std::string          filename;
			std::string          mime_type;
			std::vector<uint8_t> data;
		};

		struct CompileCtx
		{
			ThemePalette              theme = kLightTheme;
			bool                      enable_alerts = true;
			bm_math_renderer_cb       math_renderer = nullptr;
			bm_math_free_fn           math_free = nullptr;
			void *                    math_user_data = nullptr;
			std::vector<std::string>  buf_stack; // Top buffer is current HTML destination
			std::vector<OwnedInlineAsset> assets;
			size_t                    math_counter = 0;
			bool                      in_math = false;
			bool                      math_is_display = false;
			std::string               math_buf;
			bool                      in_code_block = false;
			bool                      in_img_alt = false;
			std::string               img_alt_buf;
			std::string               img_src;
			std::string               img_title;

			std::string &out() { return buf_stack.back(); }
		};

		struct AlertSpec
		{
			const char *tag;
			const char *label;
			const char *accent;
			const char *bg_light;
			const char *bg_dark;
		};

		constexpr AlertSpec kAlertSpecs[] = {
			{"[!NOTE]", "Note", "#0969da", "#ddf4ff", "#1c2d3e"},
			{"[!TIP]", "Tip", "#1a7f37", "#dafbe1", "#1b2f23"},
			{"[!IMPORTANT]", "Important", "#8250df", "#fbefff", "#2c223b"},
			{"[!WARNING]", "Warning", "#9a6700", "#fff8c5", "#352b18"},
			{"[!CAUTION]", "Caution", "#cf222e", "#ffebe9", "#3b1e22"}
		};

		bool try_emit_github_alert(CompileCtx &ctx, const std::string &inner_html, bool dark)
		{
			if (!ctx.enable_alerts) return false;
			// Expect inner_html to start with `<p ...>[!TAG]`
			size_t p_end = inner_html.find('>');
			if (inner_html.rfind("<p", 0) != 0 || p_end == std::string::npos) return false;
			size_t body_pos = p_end + 1;
			while (body_pos < inner_html.size() && std::isspace(static_cast<unsigned char>(inner_html[body_pos])))
			{
				++body_pos;
			}

			for (const auto &spec : kAlertSpecs)
			{
				size_t tag_len = std::strlen(spec.tag);
				if (inner_html.compare(body_pos, tag_len, spec.tag) != 0) continue;

				size_t after_tag = body_pos + tag_len;
				// Require tag to end paragraph or be followed by `<br/>` / whitespace
				bool valid_sep = false;
				if (after_tag < inner_html.size())
				{
					if (inner_html.compare(after_tag, 5, "<br/>") == 0)
					{
						after_tag += 5;
						valid_sep = true;
					}
					else if (inner_html.compare(after_tag, 4, "<br>") == 0)
					{
						after_tag += 4;
						valid_sep = true;
					}
					else if (inner_html.compare(after_tag, 4, "</p>") == 0)
					{
						valid_sep = true;
					}
					else if (std::isspace(static_cast<unsigned char>(inner_html[after_tag])))
					{
						while (after_tag < inner_html.size() && std::isspace(static_cast<unsigned char>(inner_html[after_tag])))
						{
							++after_tag;
						}
						valid_sep = true;
					}
				}
				if (!valid_sep) continue;

				std::string rest;
				if (inner_html.compare(after_tag, 4, "</p>") == 0)
				{
					rest = inner_html.substr(after_tag + 4);
				}
				else
				{
					rest = inner_html.substr(0, p_end + 1) + inner_html.substr(after_tag);
				}

				const char *bg = dark ? spec.bg_dark : spec.bg_light;
				ctx.out() += "<div style=\"margin:12px 0;padding:10px 14px;border-left:4px solid ";
				ctx.out() += spec.accent;
				ctx.out() += ";background:";
				ctx.out() += bg;
				ctx.out() += ";border-radius:0 6px 6px 0;\">";
				ctx.out() += "<div style=\"font-weight:700;font-size:13px;color:";
				ctx.out() += spec.accent;
				ctx.out() += ";margin:0 0 4px 0;\">";
				ctx.out() += spec.label;
				ctx.out() += "</div>";
				ctx.out() += rest;
				ctx.out() += "</div>\n";
				return true;
			}
			return false;
		}

		const char *align_css(MD_ALIGN align)
		{
			switch (align)
			{
				case MD_ALIGN_LEFT: return "left";
				case MD_ALIGN_CENTER: return "center";
				case MD_ALIGN_RIGHT: return "right";
				default: return "left";
			}
		}

		int on_enter_block(MD_BLOCKTYPE type, void *detail, void *userdata)
		{
			auto &ctx = *static_cast<CompileCtx *>(userdata);
			const auto &t = ctx.theme;

			switch (type)
			{
				case MD_BLOCK_DOC:
					break;
				case MD_BLOCK_QUOTE:
					ctx.buf_stack.emplace_back();
					break;
				case MD_BLOCK_UL:
					ctx.out() += "<ul style=\"margin:8px 0;padding-left:22px;\">\n";
					break;
				case MD_BLOCK_OL:
				{
					const auto *d = static_cast<const MD_BLOCK_OL_DETAIL *>(detail);
					ctx.out() += "<ol";
					if (d && d->start != 1)
					{
						ctx.out() += " start=\"" + std::to_string(d->start) + "\"";
					}
					ctx.out() += " style=\"margin:8px 0;padding-left:22px;\">\n";
					break;
				}
				case MD_BLOCK_LI:
				{
					const auto *d = static_cast<const MD_BLOCK_LI_DETAIL *>(detail);
					if (d && d->is_task)
					{
						bool checked = (d->task_mark == 'x' || d->task_mark == 'X');
						ctx.out() += "<li style=\"list-style:none;margin:4px 0 4px -18px;\">";
						ctx.out() += "<span style=\"display:inline-block;width:18px;font-weight:700;color:";
						ctx.out() += checked ? t.check_done : t.check_todo;
						ctx.out() += ";\">";
						ctx.out() += checked ? "☑" : "☐";
						ctx.out() += "</span>";
					}
					else
					{
						ctx.out() += "<li style=\"margin:4px 0;\">";
					}
					break;
				}
				case MD_BLOCK_HR:
					ctx.out() += "<hr style=\"border:0;border-top:1px solid ";
					ctx.out() += t.border;
					ctx.out() += ";margin:16px 0;\"/>\n";
					break;
				case MD_BLOCK_H:
				{
					const auto *d = static_cast<const MD_BLOCK_H_DETAIL *>(detail);
					unsigned lvl = (d && d->level >= 1 && d->level <= 6) ? d->level : 2;
					static constexpr const char *kSizes[6] = {
						"22px", "18px", "16px", "15px", "14px", "13px"
					};
					ctx.out() += "<h" + std::to_string(lvl) + " style=\"margin:16px 0 8px 0;font-weight:600;line-height:1.3;font-size:";
					ctx.out() += kSizes[lvl - 1];
					if (lvl <= 2)
					{
						ctx.out() += ";padding-bottom:6px;border-bottom:1px solid ";
						ctx.out() += t.border;
					}
					ctx.out() += ";\">";
					break;
				}
				case MD_BLOCK_CODE:
					ctx.in_code_block = true;
					ctx.out() += "<pre style=\"margin:12px 0;padding:12px 14px;background:";
					ctx.out() += t.code_bg;
					ctx.out() += ";border:1px solid ";
					ctx.out() += t.border;
					ctx.out() += ";border-radius:6px;overflow-x:auto;font-family:Consolas,'Cascadia Mono','SFMono-Regular',Menlo,monospace;font-size:13px;line-height:1.5;\"><code>";
					break;
				case MD_BLOCK_HTML:
					break;
				case MD_BLOCK_P:
					ctx.out() += "<p style=\"margin:0 0 10px 0;\">";
					break;
				case MD_BLOCK_TABLE:
					ctx.out() += "<table style=\"border-collapse:collapse;margin:12px 0;width:auto;max-width:100%;font-size:13.5px;\">\n";
					break;
				case MD_BLOCK_THEAD:
					ctx.out() += "<thead>\n";
					break;
				case MD_BLOCK_TBODY:
					ctx.out() += "<tbody>\n";
					break;
				case MD_BLOCK_TR:
					ctx.out() += "<tr>";
					break;
				case MD_BLOCK_TH:
				{
					const auto *d = static_cast<const MD_BLOCK_TD_DETAIL *>(detail);
					ctx.out() += "<th style=\"border:1px solid ";
					ctx.out() += t.border;
					ctx.out() += ";background:";
					ctx.out() += t.table_hdr_bg;
					ctx.out() += ";padding:7px 12px;font-weight:600;text-align:";
					ctx.out() += align_css(d ? d->align : MD_ALIGN_DEFAULT);
					ctx.out() += ";\">";
					break;
				}
				case MD_BLOCK_TD:
				{
					const auto *d = static_cast<const MD_BLOCK_TD_DETAIL *>(detail);
					ctx.out() += "<td style=\"border:1px solid ";
					ctx.out() += t.border;
					ctx.out() += ";padding:7px 12px;text-align:";
					ctx.out() += align_css(d ? d->align : MD_ALIGN_DEFAULT);
					ctx.out() += ";\">";
					break;
				}
				default:
					break;
			}
			return 0;
		}

		int on_leave_block(MD_BLOCKTYPE type, void *detail, void *userdata)
		{
			auto &ctx = *static_cast<CompileCtx *>(userdata);
			const auto &t = ctx.theme;

			switch (type)
			{
				case MD_BLOCK_DOC:
					break;
				case MD_BLOCK_QUOTE:
				{
					std::string inner = std::move(ctx.buf_stack.back());
					ctx.buf_stack.pop_back();
					bool is_dark = (std::strcmp(t.bg, kDarkTheme.bg) == 0);
					if (!try_emit_github_alert(ctx, inner, is_dark))
					{
						ctx.out() += "<blockquote style=\"margin:10px 0;padding:8px 14px;border-left:4px solid ";
						ctx.out() += t.quote_bar;
						ctx.out() += ";background:";
						ctx.out() += t.quote_bg;
						ctx.out() += ";color:";
						ctx.out() += t.muted;
						ctx.out() += ";border-radius:0 6px 6px 0;\">";
						ctx.out() += inner;
						ctx.out() += "</blockquote>\n";
					}
					break;
				}
				case MD_BLOCK_UL:
					ctx.out() += "</ul>\n";
					break;
				case MD_BLOCK_OL:
					ctx.out() += "</ol>\n";
					break;
				case MD_BLOCK_LI:
					ctx.out() += "</li>\n";
					break;
				case MD_BLOCK_HR:
					break;
				case MD_BLOCK_H:
				{
					const auto *d = static_cast<const MD_BLOCK_H_DETAIL *>(detail);
					unsigned lvl = (d && d->level >= 1 && d->level <= 6) ? d->level : 2;
					ctx.out() += "</h" + std::to_string(lvl) + ">\n";
					break;
				}
				case MD_BLOCK_CODE:
					ctx.in_code_block = false;
					ctx.out() += "</code></pre>\n";
					break;
				case MD_BLOCK_HTML:
					break;
				case MD_BLOCK_P:
					ctx.out() += "</p>\n";
					break;
				case MD_BLOCK_TABLE:
					ctx.out() += "</table>\n";
					break;
				case MD_BLOCK_THEAD:
					ctx.out() += "</thead>\n";
					break;
				case MD_BLOCK_TBODY:
					ctx.out() += "</tbody>\n";
					break;
				case MD_BLOCK_TR:
					ctx.out() += "</tr>\n";
					break;
				case MD_BLOCK_TH:
					ctx.out() += "</th>";
					break;
				case MD_BLOCK_TD:
					ctx.out() += "</td>";
					break;
			}
			return 0;
		}

		int on_enter_span(MD_SPANTYPE type, void *detail, void *userdata)
		{
			auto &ctx = *static_cast<CompileCtx *>(userdata);
			const auto &t = ctx.theme;

			if (ctx.in_img_alt) return 0;

			switch (type)
			{
				case MD_SPAN_EM:
					ctx.out() += "<em>";
					break;
				case MD_SPAN_STRONG:
					ctx.out() += "<strong>";
					break;
				case MD_SPAN_DEL:
					ctx.out() += "<del>";
					break;
				case MD_SPAN_U:
					ctx.out() += "<u>";
					break;
				case MD_SPAN_CODE:
					ctx.out() += "<code style=\"background:";
					ctx.out() += t.code_bg;
					ctx.out() += ";border:1px solid ";
					ctx.out() += t.border;
					ctx.out() += ";border-radius:4px;padding:1px 5px;font-family:Consolas,'Cascadia Mono',monospace;font-size:0.9em;\">";
					break;
				case MD_SPAN_A:
				{
					const auto *d = static_cast<const MD_SPAN_A_DETAIL *>(detail);
					std::string_view href(d && d->href.text ? d->href.text : "", d ? d->href.size : 0);
					ctx.out() += "<a style=\"color:";
					ctx.out() += t.link;
					ctx.out() += ";text-decoration:underline;\"";
					if (!href.empty() && is_safe_url(href))
					{
						ctx.out() += " href=\"";
						append_escaped_html(ctx.out(), href);
						ctx.out() += "\"";
					}
					if (d && d->title.text && d->title.size > 0)
					{
						ctx.out() += " title=\"";
						append_escaped_html(ctx.out(), std::string_view(d->title.text, d->title.size));
						ctx.out() += "\"";
					}
					ctx.out() += ">";
					break;
				}
				case MD_SPAN_IMG:
				{
					const auto *d = static_cast<const MD_SPAN_IMG_DETAIL *>(detail);
					ctx.in_img_alt = true;
					ctx.img_alt_buf.clear();
					ctx.img_src.assign(d && d->src.text ? d->src.text : "", d ? d->src.size : 0);
					ctx.img_title.assign(d && d->title.text ? d->title.text : "", d ? d->title.size : 0);
					break;
				}
				case MD_SPAN_LATEXMATH:
					ctx.in_math = true;
					ctx.math_is_display = false;
					ctx.math_buf.clear();
					break;
				case MD_SPAN_LATEXMATH_DISPLAY:
					ctx.in_math = true;
					ctx.math_is_display = true;
					ctx.math_buf.clear();
					break;
				case MD_SPAN_WIKILINK:
					break;
			}
			return 0;
		}

		int on_leave_span(MD_SPANTYPE type, void * /*detail*/, void *userdata)
		{
			auto &ctx = *static_cast<CompileCtx *>(userdata);
			const auto &t = ctx.theme;

			if (ctx.in_img_alt && type != MD_SPAN_IMG) return 0;

			switch (type)
			{
				case MD_SPAN_EM:
					ctx.out() += "</em>";
					break;
				case MD_SPAN_STRONG:
					ctx.out() += "</strong>";
					break;
				case MD_SPAN_DEL:
					ctx.out() += "</del>";
					break;
				case MD_SPAN_U:
					ctx.out() += "</u>";
					break;
				case MD_SPAN_CODE:
					ctx.out() += "</code>";
					break;
				case MD_SPAN_A:
					ctx.out() += "</a>";
					break;
				case MD_SPAN_IMG:
				{
					ctx.in_img_alt = false;
					if (!ctx.img_src.empty() && is_safe_url(ctx.img_src))
					{
						ctx.out() += "<img src=\"";
						append_escaped_html(ctx.out(), ctx.img_src);
						ctx.out() += "\" alt=\"";
						append_escaped_html(ctx.out(), ctx.img_alt_buf);
						ctx.out() += "\"";
						if (!ctx.img_title.empty())
						{
							ctx.out() += " title=\"";
							append_escaped_html(ctx.out(), ctx.img_title);
							ctx.out() += "\"";
						}
						ctx.out() += " style=\"max-width:100%;height:auto;border-radius:4px;\"/>";
					}
					break;
				}
				case MD_SPAN_LATEXMATH:
				case MD_SPAN_LATEXMATH_DISPLAY:
				{
					ctx.in_math = false;
					bool rendered_png = false;

					if (ctx.math_renderer)
					{
						bm_math_render_output_t png{};
						if (ctx.math_renderer(
							ctx.math_buf.data(),
							ctx.math_buf.size(),
							ctx.math_is_display,
							&png,
							ctx.math_user_data) && png.png_bytes && png.png_len > 0)
						{
							++ctx.math_counter;
							OwnedInlineAsset asset;
							asset.content_id = "math-" + std::to_string(ctx.math_counter) + "@burnmail";
							asset.filename = "math-" + std::to_string(ctx.math_counter) + ".png";
							asset.mime_type = "image/png";
							asset.data.assign(png.png_bytes, png.png_bytes + png.png_len);

							if (ctx.math_free)
							{
								ctx.math_free(png.png_bytes, ctx.math_user_data);
							}
							else
							{
								std::free(png.png_bytes);
							}

							std::string img_style = "vertical-align:";
							if (png.baseline_px != 0.0f)
							{
								char buf[32]{};
								std::snprintf(buf, sizeof(buf), "%.1fpx;", png.baseline_px);
								img_style += buf;
							}
							else
							{
								img_style += "middle;";
							}
							std::string dim_attrs;
							if (png.display_width > 0.0f)
							{
								char buf[48]{};
								std::snprintf(buf, sizeof(buf), "width:%.1fpx;", png.display_width);
								img_style += buf;
								std::snprintf(buf, sizeof(buf), " width=\"%d\"", static_cast<int>(std::lround(png.display_width)));
								dim_attrs += buf;
							}
							if (png.display_height > 0.0f)
							{
								char buf[48]{};
								std::snprintf(buf, sizeof(buf), "height:%.1fpx;", png.display_height);
								img_style += buf;
								std::snprintf(buf, sizeof(buf), " height=\"%d\"", static_cast<int>(std::lround(png.display_height)));
								dim_attrs += buf;
							}
							img_style += "max-width:100%;";

							bool is_dark_mode = (std::strcmp(t.bg, kDarkTheme.bg) == 0);
							if (ctx.math_is_display)
							{
								if (is_dark_mode)
								{
									ctx.out() += "<div style=\"text-align:center;margin:12px 0;padding:10px 14px;background:";
									ctx.out() += t.math_bg;
									ctx.out() += ";border:1px solid ";
									ctx.out() += t.border;
									ctx.out() += ";border-radius:6px;\"><img src=\"cid:" + asset.content_id + "\" alt=\"";
									append_escaped_html(ctx.out(), ctx.math_buf);
									ctx.out() += "\"" + dim_attrs + " style=\"" + img_style + "\"/></div>";
								}
								else
								{
									// Protective white matte keeps dark formula ink legible in forced dark-mode recipients
									ctx.out() += "<div style=\"text-align:center;margin:12px 0;\">"
									             "<span style=\"display:inline-block;background:#ffffff;border:1px solid #d0d7de;padding:8px 14px;border-radius:6px;\">"
									             "<img src=\"cid:" + asset.content_id + "\" alt=\"";
									append_escaped_html(ctx.out(), ctx.math_buf);
									ctx.out() += "\"" + dim_attrs + " style=\"" + img_style + "\"/></span></div>";
								}
							}
							else if (is_dark_mode)
							{
								ctx.out() += "<img src=\"cid:" + asset.content_id + "\" alt=\"";
								append_escaped_html(ctx.out(), ctx.math_buf);
								ctx.out() += "\"" + dim_attrs + " style=\"" + img_style + "\"/>";
							}
							else
							{
								// Protective white pill matte prevents black-on-black invisible formulas in dark-mode email clients
								ctx.out() += "<span style=\"display:inline-block;background:#ffffff;padding:1px 4px;border-radius:3px;\">"
								             "<img src=\"cid:" + asset.content_id + "\" alt=\"";
								append_escaped_html(ctx.out(), ctx.math_buf);
								ctx.out() += "\"" + dim_attrs + " style=\"" + img_style + "\"/></span>";
							}

							ctx.assets.push_back(std::move(asset));
							rendered_png = true;
						}
					}

					if (!rendered_png)
					{
						std::string formatted = format_latex_inner(ctx.math_buf, ctx.math_is_display);
						if (ctx.math_is_display)
						{
							ctx.out() += "<div style=\"text-align:center;margin:12px 0;padding:10px 14px;background:";
							ctx.out() += t.math_bg;
							ctx.out() += ";border:1px solid ";
							ctx.out() += t.border;
							ctx.out() += ";border-radius:6px;font-family:'Cambria Math','Times New Roman',Georgia,serif;font-size:16px;font-style:italic;\">";
							ctx.out() += formatted;
							ctx.out() += "</div>";
						}
						else
						{
							ctx.out() += "<span style=\"font-family:'Cambria Math','Times New Roman',Georgia,serif;font-style:italic;padding:0 2px;\">";
							ctx.out() += formatted;
							ctx.out() += "</span>";
						}
					}
					break;
				}
				case MD_SPAN_WIKILINK:
					break;
			}
			return 0;
		}

		int on_text(MD_TEXTTYPE type, const MD_CHAR *text, MD_SIZE size, void *userdata)
		{
			auto &ctx = *static_cast<CompileCtx *>(userdata);
			std::string_view sv(text ? text : "", size);

			if (ctx.in_img_alt)
			{
				ctx.img_alt_buf.append(sv);
				return 0;
			}
			if (ctx.in_math)
			{
				ctx.math_buf.append(sv);
				return 0;
			}

			switch (type)
			{
				case MD_TEXT_BR:
					ctx.out() += "<br/>";
					break;
				case MD_TEXT_SOFTBR:
					ctx.out() += "\n";
					break;
				case MD_TEXT_ENTITY:
					ctx.out().append(sv);
					break;
				case MD_TEXT_NULLCHAR:
					ctx.out() += "\xEF\xBF\xBD";
					break;
				case MD_TEXT_NORMAL:
				case MD_TEXT_CODE:
				case MD_TEXT_HTML:
				case MD_TEXT_LATEXMATH:
				default:
					append_escaped_html(ctx.out(), sv);
					break;
			}
			return 0;
		}
	} // namespace
} // namespace bm

extern "C"
{
	bm_status_t BURNMAIL_CALL bm_markdown_compile(
			const char *                 markdown_utf8,
			size_t                       markdown_len,
			const bm_markdown_options_t *options,
			bm_compiled_markdown_t **    out_result,
			bm_error_t **                out_error
		)
	{
		if (!out_result)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "out_result must not be NULL"));
		}
		*out_result = nullptr;

		if (options && options->struct_size != sizeof(bm_markdown_options_t))
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid bm_markdown_options_t struct_size"));
		}

		std::string_view src;
		if (markdown_utf8)
		{
			src = (markdown_len > 0)
				      ? std::string_view(markdown_utf8, markdown_len)
				      : std::string_view(markdown_utf8);
		}

		uint32_t flags = (options && options->flags != BM_MD_DEFAULT)
			                 ? options->flags
			                 : (BM_MD_GFM | BM_MD_LATEX_MATH | BM_MD_GITHUB_ALERTS);
		bool dark_theme = (flags & BM_MD_DARK_THEME) != 0;

		bm::CompileCtx ctx;
		ctx.theme = dark_theme ? bm::kDarkTheme : bm::kLightTheme;
		ctx.enable_alerts = (flags & BM_MD_GITHUB_ALERTS) != 0;
		if (options)
		{
			ctx.math_renderer = options->math_renderer;
			ctx.math_free = options->math_free;
			ctx.math_user_data = options->math_user_data;
		}
		ctx.buf_stack.emplace_back();

		unsigned md_flags = MD_FLAG_COLLAPSEWHITESPACE;
		if (flags & BM_MD_GFM)
		{
			md_flags |= MD_DIALECT_GITHUB;
#ifdef MD_FLAG_ADMONITIONS
			md_flags &= ~MD_FLAG_ADMONITIONS;
#endif
#ifdef MD_FLAG_FOOTNOTES
			md_flags &= ~MD_FLAG_FOOTNOTES;
#endif
		}
		if (flags & BM_MD_LATEX_MATH)
		{
			md_flags |= MD_FLAG_LATEXMATHSPANS;
		}

		MD_PARSER parser{};
		parser.abi_version = 0;
		parser.flags = md_flags;
		parser.enter_block = bm::on_enter_block;
		parser.leave_block = bm::on_leave_block;
		parser.enter_span = bm::on_enter_span;
		parser.leave_span = bm::on_leave_span;
		parser.text = bm::on_text;

		if (!src.empty())
		{
			int rc = md_parse(src.data(), static_cast<MD_SIZE>(src.size()), &parser, &ctx);
			if (rc != 0)
			{
				return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "md4c failed to parse Markdown document"));
			}
		}

		std::string full_html;
		full_html.reserve(ctx.out().size() + 384);
		full_html += "<!DOCTYPE html><html><head><meta charset=\"utf-8\"></head>"
		             "<body style=\"margin:0;padding:12px;background:";
		full_html += ctx.theme.bg;
		full_html += ";color:";
		full_html += ctx.theme.fg;
		full_html += ";font-family:'Segoe UI','Microsoft YaHei',-apple-system,BlinkMacSystemFont,Helvetica,Arial,sans-serif;"
		             "font-size:14.5px;line-height:1.65;word-wrap:break-word;\">\n";
		full_html += ctx.out();
		full_html += "</body></html>";

		auto *res = static_cast<bm_compiled_markdown_t *>(std::calloc(1, sizeof(bm_compiled_markdown_t)));
		if (!res)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_OUT_OF_MEMORY, "Out of memory allocating compiled markdown"));
		}

		res->html = bm::dup_cstr(full_html);
		res->plain_text = bm::dup_cstr(src);
		if (!ctx.assets.empty())
		{
			res->inline_assets = static_cast<bm_inline_asset_t *>(
				std::calloc(ctx.assets.size(), sizeof(bm_inline_asset_t)));
			res->inline_asset_count = ctx.assets.size();
			for (size_t i = 0; i < ctx.assets.size(); ++i)
			{
				auto &dst = res->inline_assets[i];
				const auto &a = ctx.assets[i];
				dst.content_id = bm::dup_cstr(a.content_id);
				dst.filename = bm::dup_cstr(a.filename);
				dst.mime_type = bm::dup_cstr(a.mime_type);
				if (!a.data.empty())
				{
					dst.data = static_cast<uint8_t *>(std::malloc(a.data.size()));
					if (dst.data)
					{
						std::memcpy(dst.data, a.data.data(), a.data.size());
						dst.data_len = a.data.size();
					}
				}
			}
		}

		*out_result = res;
		return BM_OK;
	}

	void BURNMAIL_CALL bm_compiled_markdown_free(bm_compiled_markdown_t *result)
	{
		if (!result) return;
		std::free(result->html);
		std::free(result->plain_text);
		for (size_t i = 0; i < result->inline_asset_count; ++i)
		{
			std::free(result->inline_assets[i].content_id);
			std::free(result->inline_assets[i].filename);
			std::free(result->inline_assets[i].mime_type);
			std::free(result->inline_assets[i].data);
		}
		std::free(result->inline_assets);
		std::free(result);
	}
}
