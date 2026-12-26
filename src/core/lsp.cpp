#include "burnmail/lsp.h"
#include "core/error_util.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

using json = nlohmann::json;

namespace
{
	namespace fs = std::filesystem;

	std::mutex                                  g_lsp_search_mtx;
	std::unordered_map<std::string, std::string> g_lsp_server_overrides;
	std::vector<std::string>                    g_lsp_custom_search_dirs;

	std::string to_lower_ascii(std::string_view sv)
	{
		std::string out;
		out.reserve(sv.size());
		for (unsigned char c : sv) out.push_back(static_cast<char>(std::tolower(c)));
		return out;
	}

	std::string normalize_server_key(std::string_view name)
	{
		std::string low = to_lower_ascii(name);
		if (low.size() > 4 && low.compare(low.size() - 4, 4, ".exe") == 0)
		{
			low.resize(low.size() - 4);
		}
		return low;
	}

	std::string server_env_var_name(std::string_view name)
	{
		std::string key = normalize_server_key(name);
		std::string out = "BURNMAIL_LSP_";
		out.reserve(out.size() + key.size());
		for (unsigned char c : key)
		{
			if (std::isalnum(c)) out.push_back(static_cast<char>(std::toupper(c)));
			else out.push_back('_');
		}
		return out;
	}

	bool has_path_separator(std::string_view sv)
	{
		return sv.find('/') != std::string_view::npos || sv.find('\\') != std::string_view::npos;
	}

	std::string path_to_utf8(const fs::path &p)
	{
#ifdef _WIN32
		std::wstring w = p.wstring();
		if (w.empty()) return {};
		int len = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
		if (len <= 0) return {};
		std::string out(static_cast<size_t>(len), '\0');
		WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
		return out;
#else
		return p.string();
#endif
	}

	fs::path utf8_to_path(std::string_view sv)
	{
#ifdef _WIN32
		if (sv.empty()) return {};
		int len = MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
		if (len <= 0) return {};
		std::wstring w(static_cast<size_t>(len), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), w.data(), len);
		return fs::path(std::move(w));
#else
		return fs::path(std::string(sv));
#endif
	}

	bool is_executable_file(const fs::path &p)
	{
		std::error_code ec;
		if (!fs::exists(p, ec) || !fs::is_regular_file(p, ec)) return false;
#ifdef _WIN32
		std::string ext = to_lower_ascii(path_to_utf8(p.extension()));
		return ext == ".exe" || ext == ".cmd" || ext == ".bat" || ext == ".com" || ext.empty();
#else
		return ::access(p.c_str(), X_OK) == 0;
#endif
	}

	bool try_exact_file_in_dir(const fs::path &dir, std::string_view exe_name, fs::path &out)
	{
		std::string base = normalize_server_key(exe_name);
		fs::path    p1   = dir / utf8_to_path(exe_name);
		if (is_executable_file(p1))
		{
			out = p1;
			return true;
		}
#ifdef _WIN32
		fs::path p2 = dir / utf8_to_path(base + ".exe");
		if (is_executable_file(p2))
		{
			out = p2;
			return true;
		}
		fs::path p3 = dir / utf8_to_path(base + ".cmd");
		if (is_executable_file(p3))
		{
			out = p3;
			return true;
		}
#endif
		return false;
	}

	bool try_prefix_file_in_dir(const fs::path &dir, std::string_view exe_name, fs::path &out)
	{
		std::error_code ec;
		if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return false;
		std::string base = normalize_server_key(exe_name);
		for (const auto &entry : fs::directory_iterator(dir, ec))
		{
			if (ec) break;
			if (!entry.is_regular_file(ec)) continue;
			std::string fname = to_lower_ascii(path_to_utf8(entry.path().filename()));
			bool        match = (fname.rfind(base + "-", 0) == 0 || fname.rfind(base + "_", 0) == 0);
			if (!match) continue;
#ifdef _WIN32
			std::string ext = to_lower_ascii(path_to_utf8(entry.path().extension()));
			if (ext != ".exe" && ext != ".cmd" && ext != ".bat") continue;
#endif
			if (is_executable_file(entry.path()))
			{
				out = entry.path();
				return true;
			}
		}
		return false;
	}

	// Scan dir directly, then dir/bin, then 1-level subdirs dir/* and dir/*/bin (supports ./Tools/lsp/*).
	bool find_in_directory_tree(const fs::path &root_dir, std::string_view exe_name, fs::path &out)
	{
		std::error_code ec;
		if (root_dir.empty() || !fs::exists(root_dir, ec) || !fs::is_directory(root_dir, ec)) return false;

		if (try_exact_file_in_dir(root_dir, exe_name, out)) return true;
		if (try_exact_file_in_dir(root_dir / "bin", exe_name, out)) return true;

		std::vector<fs::path> subdirs;
		for (const auto &entry : fs::directory_iterator(root_dir, ec))
		{
			if (ec) break;
			if (entry.is_directory(ec)) subdirs.push_back(entry.path());
		}
		std::sort(subdirs.begin(), subdirs.end());

		for (const auto &sd : subdirs)
		{
			if (try_exact_file_in_dir(sd, exe_name, out)) return true;
			if (try_exact_file_in_dir(sd / "bin", exe_name, out)) return true;
		}

		// Fallback: platform-suffixed release binaries (e.g. marksman-windows.exe, tinymist-x86_64-...)
		if (try_prefix_file_in_dir(root_dir, exe_name, out)) return true;
		for (const auto &sd : subdirs)
		{
			if (try_prefix_file_in_dir(sd, exe_name, out)) return true;
			if (try_prefix_file_in_dir(sd / "bin", exe_name, out)) return true;
		}
		return false;
	}

	bool resolve_explicit_path(const fs::path &candidate, std::string_view exe_name, fs::path &out)
	{
		std::error_code ec;
		if (candidate.empty()) return false;
		if (is_executable_file(candidate))
		{
			out = fs::weakly_canonical(candidate, ec);
			if (ec || out.empty()) out = candidate;
			return true;
		}
#ifdef _WIN32
		if (candidate.extension().empty())
		{
			fs::path with_exe = candidate;
			with_exe += L".exe";
			if (is_executable_file(with_exe))
			{
				out = fs::weakly_canonical(with_exe, ec);
				if (ec || out.empty()) out = with_exe;
				return true;
			}
		}
#endif
		if (fs::exists(candidate, ec) && fs::is_directory(candidate, ec))
		{
			fs::path found;
			if (find_in_directory_tree(candidate, exe_name, found))
			{
				out = fs::weakly_canonical(found, ec);
				if (ec || out.empty()) out = found;
				return true;
			}
		}
		return false;
	}

	fs::path get_executable_dir()
	{
#ifdef _WIN32
		wchar_t buf[MAX_PATH * 4]{};
		DWORD   n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
		if (n > 0 && n < std::size(buf))
		{
			return fs::path(std::wstring(buf, n)).parent_path();
		}
		return {};
#else
		char    buf[4096]{};
		ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
		if (n > 0)
		{
			buf[n] = '\0';
			return fs::path(buf).parent_path();
		}
		return {};
#endif
	}

	fs::path get_user_config_dir()
	{
#ifdef _WIN32
		const char *appdata = std::getenv("APPDATA");
		if (appdata && appdata[0]) return utf8_to_path(appdata) / "BurnMail";
		return {};
#else
		const char *xdg = std::getenv("XDG_CONFIG_HOME");
		if (xdg && xdg[0]) return fs::path(xdg) / "burnmail";
		const char *home = std::getenv("HOME");
		if (home && home[0]) return fs::path(home) / ".config" / "burnmail";
		return {};
#endif
	}

	std::vector<fs::path> collect_bundled_lsp_roots()
	{
		std::vector<fs::path>       roots;
		std::unordered_set<std::string> seen;
		std::error_code             ec;

		auto add_root = [&](const fs::path &p)
		{
			if (p.empty()) return;
			fs::path norm = fs::weakly_canonical(p, ec);
			if (ec || norm.empty()) norm = p.lexically_normal();
			std::string key = to_lower_ascii(path_to_utf8(norm));
			if (seen.insert(key).second) roots.push_back(norm);
		};

		fs::path cwd = fs::current_path(ec);
		if (!cwd.empty())
		{
			add_root(cwd / "Tools" / "lsp");
			add_root(cwd / "tools" / "lsp");
		}

		fs::path exe_dir = get_executable_dir();
		if (!exe_dir.empty())
		{
			fs::path cur = exe_dir;
			for (int depth = 0; depth < 5 && !cur.empty(); ++depth)
			{
				add_root(cur / "Tools" / "lsp");
				add_root(cur / "tools" / "lsp");
				fs::path parent = cur.parent_path();
				if (parent == cur) break;
				cur = parent;
			}
		}
		return roots;
	}

	struct LspJsonConfig
	{
		std::string           explicit_server_path;
		std::vector<fs::path> search_dirs;
	};

	LspJsonConfig load_lsp_json_config(std::string_view exe_name)
	{
		LspJsonConfig         cfg;
		std::string           target_key = normalize_server_key(exe_name);
		std::vector<fs::path> json_candidates;
		std::error_code       ec;

		fs::path user_cfg = get_user_config_dir();
		if (!user_cfg.empty()) json_candidates.push_back(user_cfg / "lsp.json");

		for (const auto &root : collect_bundled_lsp_roots())
		{
			json_candidates.push_back(root / "lsp.json");
		}

		for (const auto &jp : json_candidates)
		{
			if (!fs::exists(jp, ec) || !fs::is_regular_file(jp, ec)) continue;
			std::ifstream ifs(jp);
			if (!ifs.is_open()) continue;
			try
			{
				json j;
				ifs >> j;
				if (!j.is_object()) continue;
				fs::path base_dir = jp.parent_path();

				if (cfg.explicit_server_path.empty() && j.contains("servers") && j["servers"].is_object())
				{
					for (auto it = j["servers"].begin(); it != j["servers"].end(); ++it)
					{
						if (normalize_server_key(it.key()) == target_key && it.value().is_string())
						{
							std::string raw = it.value().get<std::string>();
							if (!raw.empty())
							{
								fs::path p = utf8_to_path(raw);
								if (p.is_relative()) p = base_dir / p;
								cfg.explicit_server_path = path_to_utf8(p);
								break;
							}
						}
					}
				}
				if (j.contains("search_dirs") && j["search_dirs"].is_array())
				{
					for (const auto &v : j["search_dirs"])
					{
						if (!v.is_string()) continue;
						std::string raw = v.get<std::string>();
						if (raw.empty()) continue;
						fs::path p = utf8_to_path(raw);
						if (p.is_relative()) p = base_dir / p;
						cfg.search_dirs.push_back(p);
					}
				}
			}
			catch (...)
			{
				// Ignore malformed optional lsp.json
			}
		}
		return cfg;
	}

	void append_env_dir_list(const char *env_name, std::vector<fs::path> &out)
	{
		const char *val = std::getenv(env_name);
		if (!val || !val[0]) return;
#ifdef _WIN32
		constexpr char sep = ';';
#else
		constexpr char sep = ':';
#endif
		std::string_view sv(val);
		size_t           pos = 0;
		while (pos <= sv.size())
		{
			size_t           next = sv.find(sep, pos);
			std::string_view part = (next == std::string_view::npos) ? sv.substr(pos) : sv.substr(pos, next - pos);
			if (!part.empty()) out.push_back(utf8_to_path(part));
			if (next == std::string_view::npos) break;
			pos = next + 1;
		}
	}

#ifdef _WIN32
	std::wstring utf8_to_wide(std::string_view sv)
	{
		if (sv.empty()) return {};
		int len = MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), nullptr, 0);
		if (len <= 0) return {};
		std::wstring out(static_cast<size_t>(len), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, sv.data(), static_cast<int>(sv.size()), out.data(), len);
		return out;
	}

	std::string wide_to_utf8(std::wstring_view wv)
	{
		if (wv.empty()) return {};
		int len = WideCharToMultiByte(CP_UTF8, 0, wv.data(), static_cast<int>(wv.size()), nullptr, 0, nullptr, nullptr);
		if (len <= 0) return {};
		std::string out(static_cast<size_t>(len), '\0');
		WideCharToMultiByte(CP_UTF8, 0, wv.data(), static_cast<int>(wv.size()), out.data(), len, nullptr, nullptr);
		return out;
	}

	std::wstring quote_win_arg(std::wstring_view arg)
	{
		if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring_view::npos)
		{
			return std::wstring(arg);
		}
		std::wstring out;
		out.push_back(L'"');
		size_t bs = 0;
		for (wchar_t ch : arg)
		{
			if (ch == L'\\')
			{
				++bs;
			}
			else if (ch == L'"')
			{
				out.append(bs * 2 + 1, L'\\');
				out.push_back(L'"');
				bs = 0;
			}
			else
			{
				out.append(bs, L'\\');
				bs = 0;
				out.push_back(ch);
			}
		}
		out.append(bs * 2, L'\\');
		out.push_back(L'"');
		return out;
	}
#endif

	std::string to_file_uri(std::string_view path)
	{
		if (path.empty()) return {};
		if (path.rfind("file://", 0) == 0) return std::string(path);
		std::string out = "file:///";
		for (char c : path)
		{
			if (c == '\\') out.push_back('/');
			else if (c == ' ') out += "%20";
			else out.push_back(c);
		}
		return out;
	}

	struct PendingCall
	{
		std::mutex              mtx;
		std::condition_variable cv;
		bool                    done = false;
		bool                    ok   = false;
		json                    result;
		std::string             error_msg;
		int32_t                 error_code = 0;
	};

	struct StoredDiagnostic
	{
		int32_t     start_line = 0;
		int32_t     start_col  = 0;
		int32_t     end_line   = 0;
		int32_t     end_col    = 0;
		int32_t     severity   = 1;
		std::string message;
		std::string code;
	};
} // namespace

struct bm_lsp_session
{
#ifdef _WIN32
	HANDLE process_handle = nullptr;
	HANDLE stdin_write    = nullptr;
	HANDLE stdout_read    = nullptr;
#else
	pid_t child_pid   = -1;
	int   stdin_write = -1;
	int   stdout_read = -1;
#endif

	std::atomic<bool>    alive{false};
	std::atomic<bool>    stopping{false};
	std::atomic<int64_t> next_id{1};

	std::mutex write_mtx;
	std::mutex pending_mtx;
	std::unordered_map<int64_t, std::shared_ptr<PendingCall>> pending;

	std::mutex diag_mtx;
	std::unordered_map<std::string, std::vector<StoredDiagnostic>> diagnostics;

	std::thread reader_thread;

	bool write_all(const void *data, size_t len)
	{
		const auto *ptr = static_cast<const uint8_t *>(data);
		size_t      rem = len;
		while (rem > 0)
		{
#ifdef _WIN32
			if (!stdin_write) return false;
			DWORD written = 0;
			if (!WriteFile(stdin_write, ptr, static_cast<DWORD>(rem), &written, nullptr) || written == 0)
			{
				return false;
			}
			ptr += written;
			rem -= written;
#else
			if (stdin_write < 0) return false;
			ssize_t n = ::write(stdin_write, ptr, rem);
			if (n <= 0) return false;
			ptr += n;
			rem -= static_cast<size_t>(n);
#endif
		}
		return true;
	}

	bool send_json(const json &payload)
	{
		std::string body = payload.dump();
		std::string frame = "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
		std::lock_guard<std::mutex> lock(write_mtx);
		return write_all(frame.data(), frame.size());
	}

	bool read_byte(char &out)
	{
#ifdef _WIN32
		if (!stdout_read) return false;
		DWORD got = 0;
		if (!ReadFile(stdout_read, &out, 1, &got, nullptr) || got == 0) return false;
		return true;
#else
		if (stdout_read < 0) return false;
		ssize_t n = ::read(stdout_read, &out, 1);
		return n == 1;
#endif
	}

	bool read_exact(std::string &buf, size_t len)
	{
		buf.resize(len);
		size_t offset = 0;
		while (offset < len)
		{
#ifdef _WIN32
			if (!stdout_read) return false;
			DWORD got = 0;
			if (!ReadFile(stdout_read, buf.data() + offset, static_cast<DWORD>(len - offset), &got, nullptr) || got == 0)
			{
				return false;
			}
			offset += got;
#else
			if (stdout_read < 0) return false;
			ssize_t n = ::read(stdout_read, buf.data() + offset, len - offset);
			if (n <= 0) return false;
			offset += static_cast<size_t>(n);
#endif
		}
		return true;
	}

	void fail_all_pending(const std::string &reason)
	{
		std::lock_guard<std::mutex> lock(pending_mtx);
		for (auto &kv : pending)
		{
			auto call = kv.second;
			{
				std::lock_guard<std::mutex> cl(call->mtx);
				call->done      = true;
				call->ok        = false;
				call->error_msg = reason;
			}
			call->cv.notify_all();
		}
		pending.clear();
	}

	void handle_message(const json &msg)
	{
		// Response to one of our outgoing requests
		if (msg.contains("id") && !msg.contains("method"))
		{
			int64_t id = 0;
			if (msg["id"].is_number_integer()) id = msg["id"].get<int64_t>();
			else return;

			std::shared_ptr<PendingCall> call;
			{
				std::lock_guard<std::mutex> lock(pending_mtx);
				auto it = pending.find(id);
				if (it != pending.end())
				{
					call = it->second;
					pending.erase(it);
				}
			}
			if (call)
			{
				{
					std::lock_guard<std::mutex> cl(call->mtx);
					call->done = true;
					if (msg.contains("error") && !msg["error"].is_null())
					{
						call->ok = false;
						const auto &e = msg["error"];
						call->error_code = e.value("code", 0);
						call->error_msg  = e.value("message", std::string("LSP request failed"));
					}
					else
					{
						call->ok     = true;
						call->result = msg.contains("result") ? msg["result"] : json(nullptr);
					}
				}
				call->cv.notify_all();
			}
			return;
		}

		// Server-initiated notification or request
		std::string method = msg.value("method", std::string{});
		if (method == "textDocument/publishDiagnostics" && msg.contains("params") && msg["params"].is_object())
		{
			const auto &params = msg["params"];
			std::string uri    = params.value("uri", std::string{});
			if (!uri.empty())
			{
				std::vector<StoredDiagnostic> list;
				if (params.contains("diagnostics") && params["diagnostics"].is_array())
				{
					for (const auto &d : params["diagnostics"])
					{
						if (!d.is_object()) continue;
						StoredDiagnostic sd;
						if (d.contains("range") && d["range"].is_object())
						{
							const auto &r = d["range"];
							if (r.contains("start") && r["start"].is_object())
							{
								sd.start_line = r["start"].value("line", 0);
								sd.start_col  = r["start"].value("character", 0);
							}
							if (r.contains("end") && r["end"].is_object())
							{
								sd.end_line = r["end"].value("line", 0);
								sd.end_col  = r["end"].value("character", 0);
							}
						}
						sd.severity = d.value("severity", 1);
						sd.message  = d.value("message", std::string{});
						if (d.contains("code"))
						{
							if (d["code"].is_string()) sd.code = d["code"].get<std::string>();
							else if (d["code"].is_number_integer()) sd.code = std::to_string(d["code"].get<int64_t>());
						}
						list.push_back(std::move(sd));
					}
				}
				std::lock_guard<std::mutex> lock(diag_mtx);
				diagnostics[uri] = std::move(list);
			}
			return;
		}

		// Reply cleanly to server-initiated requests (e.g. workspace/configuration, client/registerCapability)
		if (msg.contains("id") && !msg["id"].is_null() && !method.empty())
		{
			json resp = {
				{"jsonrpc", "2.0"},
				{"id", msg["id"]},
				{"result", nullptr}
			};
			if (method == "workspace/configuration")
			{
				size_t count = 0;
				if (msg.contains("params") && msg["params"].contains("items") && msg["params"]["items"].is_array())
				{
					count = msg["params"]["items"].size();
				}
				resp["result"] = json::array();
				for (size_t i = 0; i < count; ++i) resp["result"].push_back(json::object());
			}
			send_json(resp);
		}
	}

	void reader_loop()
	{
		while (!stopping.load())
		{
			// Parse HTTP-style LSP headers until \r\n\r\n
			std::string header_line;
			size_t      content_length = 0;
			bool        got_header     = false;
			char        c              = 0;

			while (read_byte(c))
			{
				if (c == '\r') continue;
				if (c == '\n')
				{
					if (header_line.empty())
					{
						if (got_header) break;
						continue;
					}
					got_header = true;
					// Case-insensitive Content-Length prefix check
					constexpr std::string_view kPrefix = "content-length:";
					if (header_line.size() >= kPrefix.size())
					{
						std::string lower = header_line.substr(0, kPrefix.size());
						for (char &ch : lower)
						{
							if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
						}
						if (lower == kPrefix)
						{
							try { content_length = static_cast<size_t>(std::stoull(header_line.substr(kPrefix.size()))); }
							catch (...) { content_length = 0; }
						}
					}
					header_line.clear();
				}
				else
				{
					header_line.push_back(c);
				}
			}

			if (!got_header || content_length == 0)
			{
				break;
			}

			std::string body;
			if (!read_exact(body, content_length))
			{
				break;
			}

			try
			{
				json parsed = json::parse(body);
				handle_message(parsed);
			}
			catch (...)
			{
				// Ignore malformed JSON frames and continue reading
			}
		}

		alive.store(false);
		fail_all_pending("LSP server stream closed");
	}

	bm::Result<json> send_request(const std::string &method, const json &params, uint32_t timeout_ms)
	{
		if (!alive.load())
		{
			return bm::Error::make(BM_ERR_PROTOCOL, "LSP session is not running");
		}

		int64_t id   = next_id.fetch_add(1);
		auto    call = std::make_shared<PendingCall>();
		{
			std::lock_guard<std::mutex> lock(pending_mtx);
			pending[id] = call;
		}

		json req = {
			{"jsonrpc", "2.0"},
			{"id", id},
			{"method", method},
			{"params", params}
		};
		if (!send_json(req))
		{
			std::lock_guard<std::mutex> lock(pending_mtx);
			pending.erase(id);
			return bm::Error::make(BM_ERR_PROTOCOL, "Failed to write LSP request to server stdin");
		}

		uint32_t wait_ms = timeout_ms == 0 ? 3000u : timeout_ms;
		std::unique_lock<std::mutex> cl(call->mtx);
		bool finished = call->cv.wait_for(cl, std::chrono::milliseconds(wait_ms), [&] { return call->done; });
		if (!finished)
		{
			std::lock_guard<std::mutex> lock(pending_mtx);
			pending.erase(id);
			return bm::Error::make(BM_ERR_TIMEOUT, "LSP request timed out: " + method);
		}
		if (!call->ok)
		{
			return bm::Error::make(BM_ERR_PROTOCOL, call->error_msg, call->error_code);
		}
		return call->result;
	}

	bm::Result<void> send_notification(const std::string &method, const json &params)
	{
		if (!alive.load())
		{
			return bm::Error::make(BM_ERR_PROTOCOL, "LSP session is not running");
		}
		json notif = {
			{"jsonrpc", "2.0"},
			{"method", method},
			{"params", params}
		};
		if (!send_json(notif))
		{
			return bm::Error::make(BM_ERR_PROTOCOL, "Failed to write LSP notification to server stdin");
		}
		return {};
	}
};

extern "C"
{

bm_status_t BURNMAIL_CALL bm_lsp_set_server_path(
	const char  *executable_name,
	const char  *path,
	bm_error_t **out_error)
{
	bm::clear_out_error(out_error);
	if (!executable_name || executable_name[0] == '\0')
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "executable_name is required"));
	}
	std::string key = normalize_server_key(executable_name);
	std::lock_guard<std::mutex> lk(g_lsp_search_mtx);
	if (!path || path[0] == '\0')
	{
		g_lsp_server_overrides.erase(key);
	}
	else
	{
		g_lsp_server_overrides[key] = path;
	}
	return BM_OK;
}

bm_status_t BURNMAIL_CALL bm_lsp_add_search_dir(
	const char  *dir_path,
	bm_error_t **out_error)
{
	bm::clear_out_error(out_error);
	if (!dir_path || dir_path[0] == '\0')
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "dir_path is required"));
	}
	std::lock_guard<std::mutex> lk(g_lsp_search_mtx);
	g_lsp_custom_search_dirs.emplace_back(dir_path);
	return BM_OK;
}

void BURNMAIL_CALL bm_lsp_clear_search_overrides(void)
{
	std::lock_guard<std::mutex> lk(g_lsp_search_mtx);
	g_lsp_server_overrides.clear();
	g_lsp_custom_search_dirs.clear();
}

bm_status_t BURNMAIL_CALL bm_lsp_find_server(
	const char  *executable_name,
	char       **out_path,
	bm_error_t **out_error)
{
	bm::clear_out_error(out_error);
	if (!executable_name || executable_name[0] == '\0' || !out_path)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "executable_name and out_path are required"));
	}
	*out_path = nullptr;

	std::string_view req(executable_name);
	fs::path         resolved;

	// 1. Direct path (contains '/' or '\')
	if (has_path_separator(req))
	{
		if (resolve_explicit_path(utf8_to_path(req), req, resolved))
		{
			*out_path = bm::dup_cstr(path_to_utf8(resolved));
			return BM_OK;
		}
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NOT_FOUND, std::string("LSP server not found at path: ") + executable_name));
	}

	// 2. Runtime explicit override via bm_lsp_set_server_path()
	std::string              runtime_override;
	std::vector<std::string> runtime_dirs;
	{
		std::lock_guard<std::mutex> lk(g_lsp_search_mtx);
		auto it = g_lsp_server_overrides.find(normalize_server_key(req));
		if (it != g_lsp_server_overrides.end()) runtime_override = it->second;
		runtime_dirs = g_lsp_custom_search_dirs;
	}
	if (!runtime_override.empty() && resolve_explicit_path(utf8_to_path(runtime_override), req, resolved))
	{
		*out_path = bm::dup_cstr(path_to_utf8(resolved));
		return BM_OK;
	}

	// 3. Per-server environment variable override (e.g. BURNMAIL_LSP_TINYMIST)
	{
		std::string env_key = server_env_var_name(req);
		const char *env_val = std::getenv(env_key.c_str());
		if (env_val && env_val[0] && resolve_explicit_path(utf8_to_path(env_val), req, resolved))
		{
			*out_path = bm::dup_cstr(path_to_utf8(resolved));
			return BM_OK;
		}
	}

	// 4. Optional lsp.json "servers" explicit mapping
	LspJsonConfig json_cfg = load_lsp_json_config(req);
	if (!json_cfg.explicit_server_path.empty() &&
	    resolve_explicit_path(utf8_to_path(json_cfg.explicit_server_path), req, resolved))
	{
		*out_path = bm::dup_cstr(path_to_utf8(resolved));
		return BM_OK;
	}

	// 5. System PATH
#ifdef _WIN32
	{
		std::wstring wname = utf8_to_wide(executable_name);
		wchar_t      buf[MAX_PATH * 4]{};
		DWORD        n = SearchPathW(nullptr, wname.c_str(), L".exe", static_cast<DWORD>(std::size(buf)), buf, nullptr);
		if (n > 0 && n < std::size(buf))
		{
			*out_path = bm::dup_cstr(wide_to_utf8(std::wstring_view(buf, n)));
			return BM_OK;
		}
	}
#else
	{
		const char *path_env = std::getenv("PATH");
		if (path_env && path_env[0])
		{
			std::string_view pv(path_env);
			size_t           start = 0;
			while (start <= pv.size())
			{
				size_t           colon = pv.find(':', start);
				std::string_view dir   = (colon == std::string_view::npos) ? pv.substr(start) : pv.substr(start, colon - start);
				if (!dir.empty())
				{
					std::string cand = std::string(dir) + "/" + executable_name;
					if (::access(cand.c_str(), X_OK) == 0)
					{
						*out_path = bm::dup_cstr(cand);
						return BM_OK;
					}
				}
				if (colon == std::string_view::npos) break;
				start = colon + 1;
			}
		}
	}
#endif

	// 6. Custom search dirs (runtime + BURNMAIL_LSP_DIR/PATH + lsp.json "search_dirs")
	std::vector<fs::path> search_dirs;
	for (const auto &d : runtime_dirs) search_dirs.push_back(utf8_to_path(d));
	append_env_dir_list("BURNMAIL_LSP_DIR", search_dirs);
	append_env_dir_list("BURNMAIL_LSP_PATH", search_dirs);
	for (const auto &d : json_cfg.search_dirs) search_dirs.push_back(d);

	// 7. Bundled ./Tools/lsp/* and <exe_dir>/Tools/lsp/* fallback
	for (const auto &root : collect_bundled_lsp_roots()) search_dirs.push_back(root);

	std::error_code ec;
	for (const auto &dir : search_dirs)
	{
		if (find_in_directory_tree(dir, req, resolved))
		{
			fs::path canon = fs::weakly_canonical(resolved, ec);
			*out_path = bm::dup_cstr(path_to_utf8((!ec && !canon.empty()) ? canon : resolved));
			return BM_OK;
		}
	}

	return bm::set_out_error(
		out_error,
		bm::Error::make(BM_ERR_NOT_FOUND, std::string("LSP server not found in PATH or ./Tools/lsp/*: ") + executable_name));
}

bm_status_t BURNMAIL_CALL bm_lsp_session_start(
	const bm_lsp_options_t *options,
	bm_lsp_session_t      **out_session,
	bm_error_t            **out_error)
{
	bm::clear_out_error(out_error);
	if (!options || options->struct_size != sizeof(bm_lsp_options_t) || !options->command || options->command[0] == '\0' || !out_session)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "Invalid bm_lsp_options_t"));
	}
	*out_session = nullptr;

	auto session = std::make_unique<bm_lsp_session>();

#ifdef _WIN32
	SECURITY_ATTRIBUTES sa{};
	sa.nLength        = sizeof(sa);
	sa.bInheritHandle = TRUE;

	HANDLE stdin_read   = nullptr;
	HANDLE stdin_write  = nullptr;
	HANDLE stdout_read  = nullptr;
	HANDLE stdout_write = nullptr;

	if (!CreatePipe(&stdin_read, &stdin_write, &sa, 0) || !CreatePipe(&stdout_read, &stdout_write, &sa, 0))
	{
		if (stdin_read) CloseHandle(stdin_read);
		if (stdin_write) CloseHandle(stdin_write);
		if (stdout_read) CloseHandle(stdout_read);
		if (stdout_write) CloseHandle(stdout_write);
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Failed to create LSP stdio pipes"));
	}

	SetHandleInformation(stdin_write, HANDLE_FLAG_INHERIT, 0);
	SetHandleInformation(stdout_read, HANDLE_FLAG_INHERIT, 0);

	std::wstring cmdline = quote_win_arg(utf8_to_wide(options->command));
	if (options->args && options->arg_count > 0)
	{
		for (size_t i = 0; i < options->arg_count; ++i)
		{
			if (!options->args[i]) continue;
			cmdline.push_back(L' ');
			cmdline += quote_win_arg(utf8_to_wide(options->args[i]));
		}
	}

	STARTUPINFOW si{};
	si.cb         = sizeof(si);
	si.dwFlags    = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
	si.wShowWindow= SW_HIDE;
	si.hStdInput  = stdin_read;
	si.hStdOutput = stdout_write;
	si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);

	PROCESS_INFORMATION pi{};
	std::wstring        cwd_w = (options->workspace_root && options->workspace_root[0] && std::strncmp(options->workspace_root, "file://", 7) != 0)
		? utf8_to_wide(options->workspace_root)
		: std::wstring{};

	BOOL ok = CreateProcessW(
		nullptr,
		cmdline.data(),
		nullptr,
		nullptr,
		TRUE,
		CREATE_NO_WINDOW,
		nullptr,
		cwd_w.empty() ? nullptr : cwd_w.c_str(),
		&si,
		&pi);

	CloseHandle(stdin_read);
	CloseHandle(stdout_write);

	if (!ok)
	{
		DWORD gle = GetLastError();
		CloseHandle(stdin_write);
		CloseHandle(stdout_read);
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_NOT_FOUND, std::string("Failed to launch LSP server: ") + options->command, static_cast<int32_t>(gle)));
	}

	CloseHandle(pi.hThread);
	session->process_handle = pi.hProcess;
	session->stdin_write    = stdin_write;
	session->stdout_read    = stdout_read;
#elif defined(__APPLE__) && TARGET_OS_IPHONE
	(void)session;
	return bm::set_out_error(out_error, bm::Error::make(BM_ERR_UNSUPPORTED, "LSP child processes are not supported on iOS"));
#else
	int in_pipe[2]{-1, -1};
	int out_pipe[2]{-1, -1};
	if (::pipe(in_pipe) != 0 || ::pipe(out_pipe) != 0)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "Failed to create LSP pipes"));
	}

	pid_t pid = ::fork();
	if (pid < 0)
	{
		::close(in_pipe[0]); ::close(in_pipe[1]);
		::close(out_pipe[0]); ::close(out_pipe[1]);
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INTERNAL, "fork() failed"));
	}
	if (pid == 0)
	{
		::dup2(in_pipe[0], STDIN_FILENO);
		::dup2(out_pipe[1], STDOUT_FILENO);
		::close(in_pipe[0]); ::close(in_pipe[1]);
		::close(out_pipe[0]); ::close(out_pipe[1]);

		std::vector<char *> argv;
		argv.push_back(const_cast<char *>(options->command));
		for (size_t i = 0; i < options->arg_count; ++i)
		{
			if (options->args && options->args[i]) argv.push_back(const_cast<char *>(options->args[i]));
		}
		argv.push_back(nullptr);
		::execvp(options->command, argv.data());
		_exit(127);
	}
	::close(in_pipe[0]);
	::close(out_pipe[1]);
	session->child_pid   = pid;
	session->stdin_write = in_pipe[1];
	session->stdout_read = out_pipe[0];
#endif

	session->alive.store(true);
	session->reader_thread = std::thread([s = session.get()]() { s->reader_loop(); });

	// Send LSP initialize request
	json init_params = {
		{"processId", nullptr},
		{"clientInfo", {{"name", "BurnMail"}, {"version", "0.1.0"}}},
		{"rootUri", options->workspace_root && options->workspace_root[0] ? json(to_file_uri(options->workspace_root)) : json(nullptr)},
		{"capabilities", {
			{"textDocument", {
				{"synchronization", {{"didSave", false}, {"willSave", false}}},
				{"completion", {{"completionItem", {{"snippetSupport", false}}}}},
				{"hover", {{"contentFormat", json::array({"markdown", "plaintext"})}}},
				{"publishDiagnostics", json::object()}
			}}
		}}
	};
	if (options->init_options_json && options->init_options_json[0])
	{
		try { init_params["initializationOptions"] = json::parse(options->init_options_json); }
		catch (...) {}
	}

	uint32_t init_timeout = options->init_timeout_ms == 0 ? 5000u : options->init_timeout_ms;
	auto     init_res     = session->send_request("initialize", init_params, init_timeout);
	if (!init_res.ok())
	{
		bm_lsp_session_stop(session.release());
		return bm::set_out_error(out_error, init_res.error());
	}

	auto notif_res = session->send_notification("initialized", json::object());
	if (!notif_res.ok())
	{
		bm_lsp_session_stop(session.release());
		return bm::set_out_error(out_error, notif_res.error());
	}

	*out_session = session.release();
	return BM_OK;
}

void BURNMAIL_CALL bm_lsp_session_stop(bm_lsp_session_t *session)
{
	if (!session) return;
	if (session->alive.load())
	{
		(void)session->send_request("shutdown", nullptr, 600);
		(void)session->send_notification("exit", nullptr);
	}
	session->stopping.store(true);
	session->alive.store(false);

#ifdef _WIN32
	if (session->stdin_write)
	{
		CloseHandle(session->stdin_write);
		session->stdin_write = nullptr;
	}
	if (session->process_handle)
	{
		if (WaitForSingleObject(session->process_handle, 500) == WAIT_TIMEOUT)
		{
			TerminateProcess(session->process_handle, 0);
		}
		CloseHandle(session->process_handle);
		session->process_handle = nullptr;
	}
	if (session->stdout_read)
	{
		CloseHandle(session->stdout_read);
		session->stdout_read = nullptr;
	}
#else
	if (session->stdin_write >= 0) { ::close(session->stdin_write); session->stdin_write = -1; }
	if (session->child_pid > 0)
	{
		::kill(session->child_pid, SIGTERM);
		int st = 0;
		::waitpid(session->child_pid, &st, 0);
		session->child_pid = -1;
	}
	if (session->stdout_read >= 0) { ::close(session->stdout_read); session->stdout_read = -1; }
#endif

	if (session->reader_thread.joinable())
	{
		session->reader_thread.join();
	}
	delete session;
}

bool BURNMAIL_CALL bm_lsp_session_is_alive(const bm_lsp_session_t *session)
{
	return session && session->alive.load();
}

bm_status_t BURNMAIL_CALL bm_lsp_did_open(
	bm_lsp_session_t *session,
	const char       *uri,
	const char       *language_id,
	int32_t           version,
	const char       *text,
	bm_error_t      **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !uri || !language_id || !text)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session, uri, language_id, and text are required"));
	}
	json params = {
		{"textDocument", {
			{"uri", uri},
			{"languageId", language_id},
			{"version", version},
			{"text", text}
		}}
	};
	auto r = session->send_notification("textDocument/didOpen", params);
	return r.ok() ? BM_OK : bm::set_out_error(out_error, r.error());
}

bm_status_t BURNMAIL_CALL bm_lsp_did_change(
	bm_lsp_session_t *session,
	const char       *uri,
	int32_t           version,
	const char       *full_text,
	bm_error_t      **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !uri || !full_text)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session, uri, and full_text are required"));
	}
	json params = {
		{"textDocument", {{"uri", uri}, {"version", version}}},
		{"contentChanges", json::array({json{{"text", full_text}}})}
	};
	auto r = session->send_notification("textDocument/didChange", params);
	return r.ok() ? BM_OK : bm::set_out_error(out_error, r.error());
}

bm_status_t BURNMAIL_CALL bm_lsp_did_close(
	bm_lsp_session_t *session,
	const char       *uri,
	bm_error_t      **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !uri)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session and uri are required"));
	}
	{
		std::lock_guard<std::mutex> lock(session->diag_mtx);
		session->diagnostics.erase(uri);
	}
	json params = {{"textDocument", {{"uri", uri}}}};
	auto r      = session->send_notification("textDocument/didClose", params);
	return r.ok() ? BM_OK : bm::set_out_error(out_error, r.error());
}

bm_status_t BURNMAIL_CALL bm_lsp_complete(
	bm_lsp_session_t          *session,
	const char                *uri,
	int32_t                    line,
	int32_t                    character,
	uint32_t                   timeout_ms,
	bm_lsp_completion_list_t **out_list,
	bm_error_t               **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !uri || !out_list)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session, uri, and out_list are required"));
	}
	*out_list = nullptr;

	json params = {
		{"textDocument", {{"uri", uri}}},
		{"position", {{"line", line}, {"character", character}}}
	};
	auto r = session->send_request("textDocument/completion", params, timeout_ms);
	if (!r.ok()) return bm::set_out_error(out_error, r.error());

	const json &res = r.value();
	const json *arr = nullptr;
	bool        inc = false;
	if (res.is_array())
	{
		arr = &res;
	}
	else if (res.is_object() && res.contains("items") && res["items"].is_array())
	{
		arr = &res["items"];
		inc = res.value("isIncomplete", false);
	}

	auto *out          = static_cast<bm_lsp_completion_list_t *>(std::calloc(1, sizeof(bm_lsp_completion_list_t)));
	out->is_incomplete = inc;
	if (arr && !arr->empty())
	{
		out->count = arr->size();
		out->items = static_cast<bm_lsp_completion_item_t *>(std::calloc(out->count, sizeof(bm_lsp_completion_item_t)));
		for (size_t i = 0; i < out->count; ++i)
		{
			const auto &it = (*arr)[i];
			if (!it.is_object()) continue;
			out->items[i].label  = bm::dup_cstr(it.value("label", std::string{}));
			out->items[i].kind   = it.value("kind", 0);
			if (it.contains("insertText") && it["insertText"].is_string())
				out->items[i].insert_text = bm::dup_cstr(it["insertText"].get<std::string>());
			if (it.contains("detail") && it["detail"].is_string())
				out->items[i].detail = bm::dup_cstr(it["detail"].get<std::string>());
			if (it.contains("documentation"))
			{
				if (it["documentation"].is_string())
					out->items[i].documentation = bm::dup_cstr(it["documentation"].get<std::string>());
				else if (it["documentation"].is_object() && it["documentation"].contains("value") && it["documentation"]["value"].is_string())
					out->items[i].documentation = bm::dup_cstr(it["documentation"]["value"].get<std::string>());
			}
		}
	}

	*out_list = out;
	return BM_OK;
}

bm_status_t BURNMAIL_CALL bm_lsp_hover(
	bm_lsp_session_t *session,
	const char       *uri,
	int32_t           line,
	int32_t           character,
	uint32_t          timeout_ms,
	bm_lsp_hover_t  **out_hover,
	bm_error_t      **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !uri || !out_hover)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session, uri, and out_hover are required"));
	}
	*out_hover = nullptr;

	json params = {
		{"textDocument", {{"uri", uri}}},
		{"position", {{"line", line}, {"character", character}}}
	};
	auto r = session->send_request("textDocument/hover", params, timeout_ms);
	if (!r.ok()) return bm::set_out_error(out_error, r.error());

	const json &res = r.value();
	if (res.is_null() || !res.is_object() || !res.contains("contents"))
	{
		return BM_OK; // No hover info at cursor
	}

	std::string text;
	const auto &c = res["contents"];
	if (c.is_string()) text = c.get<std::string>();
	else if (c.is_object() && c.contains("value") && c["value"].is_string()) text = c["value"].get<std::string>();
	else if (c.is_array())
	{
		for (const auto &part : c)
		{
			if (!text.empty()) text += "\n\n";
			if (part.is_string()) text += part.get<std::string>();
			else if (part.is_object() && part.contains("value") && part["value"].is_string()) text += part["value"].get<std::string>();
		}
	}

	auto *out     = static_cast<bm_lsp_hover_t *>(std::calloc(1, sizeof(bm_lsp_hover_t)));
	out->contents = bm::dup_cstr(text);
	*out_hover    = out;
	return BM_OK;
}

bm_status_t BURNMAIL_CALL bm_lsp_poll_diagnostics(
	bm_lsp_session_t          *session,
	const char                *uri,
	bm_lsp_diagnostic_list_t **out_list,
	bm_error_t               **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !uri || !out_list)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session, uri, and out_list are required"));
	}
	*out_list = nullptr;

	std::vector<StoredDiagnostic> copy;
	{
		std::lock_guard<std::mutex> lock(session->diag_mtx);
		auto it = session->diagnostics.find(uri);
		if (it != session->diagnostics.end()) copy = it->second;
	}

	auto *out = static_cast<bm_lsp_diagnostic_list_t *>(std::calloc(1, sizeof(bm_lsp_diagnostic_list_t)));
	if (!copy.empty())
	{
		out->count = copy.size();
		out->items = static_cast<bm_lsp_diagnostic_t *>(std::calloc(out->count, sizeof(bm_lsp_diagnostic_t)));
		for (size_t i = 0; i < copy.size(); ++i)
		{
			out->items[i].start_line = copy[i].start_line;
			out->items[i].start_col  = copy[i].start_col;
			out->items[i].end_line   = copy[i].end_line;
			out->items[i].end_col    = copy[i].end_col;
			out->items[i].severity   = copy[i].severity;
			out->items[i].message    = bm::dup_cstr(copy[i].message);
			out->items[i].code       = copy[i].code.empty() ? nullptr : bm::dup_cstr(copy[i].code);
		}
	}
	*out_list = out;
	return BM_OK;
}

bm_status_t BURNMAIL_CALL bm_lsp_raw_request(
	bm_lsp_session_t *session,
	const char       *method,
	const char       *params_json,
	uint32_t          timeout_ms,
	char            **out_result_json,
	bm_error_t      **out_error)
{
	bm::clear_out_error(out_error);
	if (!session || !method || method[0] == '\0' || !out_result_json)
	{
		return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, "session, method, and out_result_json are required"));
	}
	*out_result_json = nullptr;

	json params = nullptr;
	if (params_json && params_json[0])
	{
		try { params = json::parse(params_json); }
		catch (const std::exception &ex)
		{
			return bm::set_out_error(out_error, bm::Error::make(BM_ERR_INVALID_ARG, std::string("Invalid params_json: ") + ex.what()));
		}
	}

	auto r = session->send_request(method, params, timeout_ms);
	if (!r.ok()) return bm::set_out_error(out_error, r.error());

	*out_result_json = bm::dup_cstr(r.value().dump());
	return BM_OK;
}

void BURNMAIL_CALL bm_lsp_diagnostic_list_free(bm_lsp_diagnostic_list_t *list)
{
	if (!list) return;
	for (size_t i = 0; i < list->count; ++i)
	{
		std::free(list->items[i].message);
		std::free(list->items[i].code);
	}
	std::free(list->items);
	std::free(list);
}

void BURNMAIL_CALL bm_lsp_completion_list_free(bm_lsp_completion_list_t *list)
{
	if (!list) return;
	for (size_t i = 0; i < list->count; ++i)
	{
		std::free(list->items[i].label);
		std::free(list->items[i].insert_text);
		std::free(list->items[i].detail);
		std::free(list->items[i].documentation);
	}
	std::free(list->items);
	std::free(list);
}

void BURNMAIL_CALL bm_lsp_hover_free(bm_lsp_hover_t *hover)
{
	if (!hover) return;
	std::free(hover->contents);
	std::free(hover);
}

} // extern "C"
