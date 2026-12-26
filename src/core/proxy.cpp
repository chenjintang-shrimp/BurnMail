#include "core/proxy.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#    include <windows.h>
#    include <winhttp.h>
#elif defined(__APPLE__)
#    include <TargetConditionals.h>
#    include <CFNetwork/CFNetwork.h>
#    include <CoreFoundation/CoreFoundation.h>
#endif

namespace bm
{
	namespace
	{
		std::string trim(std::string_view sv)
		{
			size_t start = 0;
			while (start < sv.size() && std::isspace(
				static_cast<unsigned char>(sv[start])))
			{
				++start;
			}
			size_t end = sv.size();
			while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1])))
			{
				--end;
			}
			return std::string(sv.substr(start, end - start));
		}

		std::string to_lower(std::string_view sv)
		{
			std::string out;
			out.reserve(sv.size());
			for (unsigned char ch: sv)
			{
				out.push_back(static_cast<char>(std::tolower(ch)));
			}
			return out;
		}

		std::string extract_scheme(std::string_view url)
		{
			auto pos = url.find("://");
			if (pos == std::string_view::npos)
			{
				return {};
			}
			return to_lower(url.substr(0, pos));
		}

		std::string normalize_proxy_url(
			std::string_view raw,
			std::string_view default_scheme)
		{
			std::string v = trim(raw);
			if (v.empty())
			{
				return {};
			}
			if (v.find("://") != std::string::npos)
			{
				return v;
			}
			return std::string(default_scheme) + "://" + v;
		}

		std::string get_env_str(const char *name)
		{
			#if defined(_WIN32)
			char * buf = nullptr;
			size_t len = 0;
			if (_dupenv_s(&buf, &len, name) == 0 && buf != nullptr)
			{
				std::string val(buf);
				std::free(buf);
				return trim(val);
			}
			return {};
			#else
			const char *val = std::getenv(name);
			return val ? trim(val) : std::string{};
			#endif
		}

		std::string get_env_any(std::initializer_list<const char *> names)
		{
			for (const char *name: names)
			{
				auto val = get_env_str(name);
				if (!val.empty())
				{
					return val;
				}
			}
			return {};
		}

		std::string merge_no_proxy(std::string_view a, std::string_view b)
		{
			std::string sa = trim(a);
			std::string sb = trim(b);
			if (sa.empty())
			{
				return sb;
			}
			if (sb.empty())
			{
				return sa;
			}
			return sa + "," + sb;
		}

		ResolvedProxy resolve_env_proxy(
			std::string_view target_url,
			std::string_view extra_no_proxy)
		{
			ResolvedProxy res;
			std::string   scheme = extract_scheme(target_url);

			std::string proxy;
			if (scheme == "http")
			{
				proxy = get_env_any(
					{"HTTP_PROXY", "http_proxy", "ALL_PROXY", "all_proxy"});
			}
			else if (scheme == "https")
			{
				proxy = get_env_any(
					{
						"HTTPS_PROXY",
						"https_proxy",
						"ALL_PROXY",
						"all_proxy",
						"HTTP_PROXY",
						"http_proxy"
					});
			}
			else
			{
				// IMAP/IMAPS/SMTP/SMTPS: prefer ALL_PROXY, then HTTPS_PROXY, then HTTP_PROXY
				proxy = get_env_any(
					{
						"ALL_PROXY",
						"all_proxy",
						"HTTPS_PROXY",
						"https_proxy",
						"HTTP_PROXY",
						"http_proxy"
					});
			}

			if (!proxy.empty())
			{
				res.use_proxy            = true;
				res.proxy_url            = normalize_proxy_url(proxy, "http");
				std::string env_no_proxy = get_env_any({"NO_PROXY", "no_proxy"});
				res.no_proxy             = merge_no_proxy(env_no_proxy, extra_no_proxy);
			}
			return res;
		}

		#if defined(_WIN32)

		std::string wide_to_utf8(const wchar_t *wstr)
		{
			if (!wstr || *wstr == L'\0')
			{
				return {};
			}
			int needed = WideCharToMultiByte(
				CP_UTF8,
				0,
				wstr,
				-1,
				nullptr,
				0,
				nullptr,
				nullptr);
			if (needed <= 1)
			{
				return {};
			}
			std::string out(static_cast<size_t>(needed - 1), '\0');
			WideCharToMultiByte(
				CP_UTF8,
				0,
				wstr,
				-1,
				out.data(),
				needed,
				nullptr,
				nullptr);
			return out;
		}

		std::wstring utf8_to_wide(std::string_view str)
		{
			if (str.empty())
			{
				return {};
			}
			int needed = MultiByteToWideChar(
				CP_UTF8,
				0,
				str.data(),
				static_cast<int>(str.size()),
				nullptr,
				0);
			if (needed <= 0)
			{
				return {};
			}
			std::wstring out(static_cast<size_t>(needed), L'\0');
			MultiByteToWideChar(
				CP_UTF8,
				0,
				str.data(),
				static_cast<int>(str.size()),
				out.data(),
				needed);
			return out;
		}

		std::string convert_win_bypass(std::string_view bypass)
		{
			std::string out;
			size_t      start = 0;
			while (start < bypass.size())
			{
				size_t end = bypass.find_first_of(";,", start);
				if (end == std::string_view::npos)
				{
					end = bypass.size();
				}
				std::string token = trim(bypass.substr(start, end - start));
				if (!token.empty())
				{
					std::string lower = to_lower(token);
					if (lower == "<local>")
					{
						out = merge_no_proxy(out, "localhost,127.0.0.1,::1");
					}
					else
					{
						// Convert leading "*." wildcard to libcurl's ".domain" form
						if (token.size() >= 2 && token[0] == '*' && token[1] == '.')
						{
							token = token.substr(1);
						}
						out = merge_no_proxy(out, token);
					}
				}
				start = end + 1;
			}
			return out;
		}

		std::string pick_win_proxy_entry(
			std::string_view proxy_list,
			std::string_view target_scheme)
		{
			// WinHTTP proxy strings can be:
			// 1) "127.0.0.1:7890"
			// 2) "http=127.0.0.1:7890;https=127.0.0.1:7890;socks=127.0.0.1:7891"
			// 3) Space-separated entries from WinHttpGetProxyForUrl ("PROXY host:port; DIRECT")
			std::string http_proxy;
			std::string https_proxy;
			std::string socks_proxy;
			std::string generic_proxy;

			size_t start = 0;
			while (start < proxy_list.size())
			{
				size_t end = proxy_list.find(';', start);
				if (end == std::string_view::npos)
				{
					end = proxy_list.size();
				}
				std::string item = trim(proxy_list.substr(start, end - start));
				start            = end + 1;
				if (item.empty())
				{
					continue;
				}

				// Strip WinHTTP PAC prefix ("PROXY " / "SOCKS ") if present
				std::string lower = to_lower(item);
				if (lower == "direct")
				{
					continue;
				}
				if (lower.rfind("proxy ", 0) == 0)
				{
					if (generic_proxy.empty())
					{
						generic_proxy = normalize_proxy_url(item.substr(6), "http");
					}
					continue;
				}
				if (lower.rfind("socks ", 0) == 0)
				{
					if (socks_proxy.empty())
					{
						socks_proxy = normalize_proxy_url(item.substr(6), "socks5h");
					}
					continue;
				}

				auto eq = item.find('=');
				if (eq != std::string::npos)
				{
					std::string key = to_lower(trim(item.substr(0, eq)));
					std::string val = trim(item.substr(eq + 1));
					if (key == "http")
					{
						http_proxy = normalize_proxy_url(val, "http");
					}
					else if (key == "https")
					{
						https_proxy = normalize_proxy_url(val, "http");
					}
					else if (key == "socks" || key == "socks5")
					{
						socks_proxy = normalize_proxy_url(val, "socks5h");
					}
					else if (key == "socks4")
					{
						socks_proxy = normalize_proxy_url(val, "socks4a");
					}
				}
				else if (generic_proxy.empty())
				{
					generic_proxy = normalize_proxy_url(item, "http");
				}
			}

			if (target_scheme == "http")
			{
				if (!http_proxy.empty()) return http_proxy;
				if (!generic_proxy.empty()) return generic_proxy;
				if (!socks_proxy.empty()) return socks_proxy;
			}
			else if (target_scheme == "https")
			{
				if (!https_proxy.empty()) return https_proxy;
				if (!generic_proxy.empty()) return generic_proxy;
				if (!socks_proxy.empty()) return socks_proxy;
				if (!http_proxy.empty()) return http_proxy;
			}
			else
			{
				// IMAP/IMAPS/SMTP/SMTPS: prefer SOCKS5h, then generic/HTTPS/HTTP (CONNECT tunnel)
				if (!socks_proxy.empty()) return socks_proxy;
				if (!generic_proxy.empty()) return generic_proxy;
				if (!https_proxy.empty()) return https_proxy;
				if (!http_proxy.empty()) return http_proxy;
			}
			return {};
		}

		std::string to_pac_probe_url(std::string_view target_url)
		{
			auto pos = target_url.find("://");
			if (pos == std::string_view::npos)
			{
				return "https://" + std::string(target_url);
			}
			std::string scheme = to_lower(target_url.substr(0, pos));
			if (scheme == "http" || scheme == "https")
			{
				return std::string(target_url);
			}
			return "https://" + std::string(target_url.substr(pos + 3));
		}

		ResolvedProxy resolve_windows_system_proxy(
			std::string_view target_url,
			std::string_view extra_no_proxy)
		{
			ResolvedProxy res;
			std::string   scheme = extract_scheme(target_url);

			WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ie_cfg{};
			if (WinHttpGetIEProxyConfigForCurrentUser(&ie_cfg))
			{
				std::string manual_proxy = wide_to_utf8(ie_cfg.lpszProxy);
				std::string bypass       = convert_win_bypass(
					wide_to_utf8(ie_cfg.lpszProxyBypass));
				std::string pac_url     = wide_to_utf8(ie_cfg.lpszAutoConfigUrl);
				bool        auto_detect = (ie_cfg.fAutoDetect != FALSE);

				if (ie_cfg.lpszAutoConfigUrl) GlobalFree(ie_cfg.lpszAutoConfigUrl);
				if (ie_cfg.lpszProxy) GlobalFree(ie_cfg.lpszProxy);
				if (ie_cfg.lpszProxyBypass) GlobalFree(ie_cfg.lpszProxyBypass);

				if (!manual_proxy.empty())
				{
					std::string picked = pick_win_proxy_entry(manual_proxy, scheme);
					if (!picked.empty())
					{
						res.use_proxy = true;
						res.proxy_url = std::move(picked);
						res.no_proxy  = merge_no_proxy(bypass, extra_no_proxy);
						return res;
					}
				}

				if (!pac_url.empty() || auto_detect)
				{
					HINTERNET session = WinHttpOpen(
							L"BurnMail/0.1",
							WINHTTP_ACCESS_TYPE_NO_PROXY,
							WINHTTP_NO_PROXY_NAME,
							WINHTTP_NO_PROXY_BYPASS,
							0
						);
					if (session)
					{
						WINHTTP_AUTOPROXY_OPTIONS auto_opts{};
						std::wstring              w_pac = utf8_to_wide(pac_url);
						if (!w_pac.empty())
						{
							auto_opts.dwFlags           = WINHTTP_AUTOPROXY_CONFIG_URL;
							auto_opts.lpszAutoConfigUrl = w_pac.c_str();
						}
						else
						{
							auto_opts.dwFlags           = WINHTTP_AUTOPROXY_AUTO_DETECT;
							auto_opts.dwAutoDetectFlags = WINHTTP_AUTO_DETECT_TYPE_DHCP |
									WINHTTP_AUTO_DETECT_TYPE_DNS_A;
						}
						auto_opts.fAutoLogonIfChallenged = TRUE;

						std::wstring probe_url = utf8_to_wide(
							to_pac_probe_url(target_url));
						WINHTTP_PROXY_INFO proxy_info{};
						if (WinHttpGetProxyForUrl(
							session,
							probe_url.c_str(),
							&auto_opts,
							&proxy_info))
						{
							if (proxy_info.dwAccessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY
								&& proxy_info.lpszProxy)
							{
								std::string pac_proxy = wide_to_utf8(
									proxy_info.lpszProxy);
								std::string pac_bypass = convert_win_bypass(
									wide_to_utf8(proxy_info.lpszProxyBypass));
								std::string picked = pick_win_proxy_entry(
									pac_proxy,
									scheme);
								if (!picked.empty())
								{
									res.use_proxy = true;
									res.proxy_url = std::move(picked);
									res.no_proxy  = merge_no_proxy(
										merge_no_proxy(bypass, pac_bypass),
										extra_no_proxy);
								}
							}
							if (proxy_info.lpszProxy) GlobalFree(proxy_info.lpszProxy);
							if (proxy_info.lpszProxyBypass) GlobalFree(
								proxy_info.lpszProxyBypass);
						}
						WinHttpCloseHandle(session);
						if (res.use_proxy)
						{
							return res;
						}
					}
				}
			}

			// Fallback to environment variables
			return resolve_env_proxy(target_url, extra_no_proxy);
		}

		#elif defined(__APPLE__)

		std::string cfstring_to_utf8(CFStringRef ref)
		{
			if (!ref) return {};
			CFIndex len      = CFStringGetLength(ref);
			CFIndex max_size = CFStringGetMaximumSizeForEncoding(
				len,
				kCFStringEncodingUTF8) + 1;
			std::string out(static_cast<size_t>(max_size), '\0');
			if (CFStringGetCString(ref, out.data(), max_size, kCFStringEncodingUTF8))
			{
				out.resize(std::strlen(out.c_str()));
				return out;
			}
			return {};
		}

		bool cfdict_get_bool(CFDictionaryRef dict, CFStringRef key)
		{
			auto val = static_cast<CFNumberRef>(CFDictionaryGetValue(dict, key));
			if (!val || CFGetTypeID(val) != CFNumberGetTypeID()) return false;
			int num = 0;
			return CFNumberGetValue(val, kCFNumberIntType, &num) && num != 0;
		}

		int cfdict_get_int(CFDictionaryRef dict, CFStringRef key)
		{
			auto val = static_cast<CFNumberRef>(CFDictionaryGetValue(dict, key));
			if (!val || CFGetTypeID(val) != CFNumberGetTypeID()) return 0;
			int num = 0;
			return CFNumberGetValue(val, kCFNumberIntType, &num) ? num : 0;
		}

		std::string cfdict_get_str(CFDictionaryRef dict, CFStringRef key)
		{
			auto val = static_cast<CFStringRef>(CFDictionaryGetValue(dict, key));
			if (!val || CFGetTypeID(val) != CFStringGetTypeID()) return {};
			return cfstring_to_utf8(val);
		}

		ResolvedProxy resolve_apple_system_proxy(
			std::string_view target_url,
			std::string_view extra_no_proxy)
		{
			ResolvedProxy   res;
			CFDictionaryRef settings = CFNetworkCopySystemProxySettings();
			if (settings)
			{
				std::string no_proxy;
#if !TARGET_OS_IPHONE
				auto        exceptions = static_cast<CFArrayRef>(CFDictionaryGetValue(
					settings,
					kCFNetworkProxiesExceptionsList));
				if (exceptions && CFGetTypeID(exceptions) == CFArrayGetTypeID())
				{
					CFIndex count = CFArrayGetCount(exceptions);
					for (CFIndex i = 0; i < count; ++i)
					{
						auto item = static_cast<CFStringRef>(CFArrayGetValueAtIndex(
							exceptions,
							i));
						if (item && CFGetTypeID(item) == CFStringGetTypeID())
						{
							std::string s = cfstring_to_utf8(item);
							if (s.size() >= 2 && s[0] == '*' && s[1] == '.')
							{
								s = s.substr(1);
							}
							no_proxy = merge_no_proxy(no_proxy, s);
						}
					}
				}
#endif

				auto try_entry = [&](
					CFStringRef enable_key,
					CFStringRef host_key,
					CFStringRef port_key,
					const char *scheme) -> bool
				{
					if (!cfdict_get_bool(settings, enable_key)) return false;
					std::string host = cfdict_get_str(settings, host_key);
					int         port = cfdict_get_int(settings, port_key);
					if (host.empty()) return false;
					res.use_proxy = true;
					res.proxy_url = std::string(scheme) + "://" + host + (port > 0
						? ":" + std::to_string(port)
						: "");
					res.no_proxy = merge_no_proxy(no_proxy, extra_no_proxy);
					return true;
				};

				std::string scheme = extract_scheme(target_url);
				bool        found  = false;
#if TARGET_OS_IPHONE
				(void)scheme;
				found = try_entry(
					kCFNetworkProxiesHTTPEnable,
					kCFNetworkProxiesHTTPProxy,
					kCFNetworkProxiesHTTPPort,
					"http");
				CFRelease(settings);
				if (found)
				{
					return res;
				}
				return resolve_env_proxy(target_url, extra_no_proxy);
#else
				if (scheme == "http")
				{
					found = try_entry(
								kCFNetworkProxiesHTTPEnable,
								kCFNetworkProxiesHTTPProxy,
								kCFNetworkProxiesHTTPPort,
								"http")
							|| try_entry(
								kCFNetworkProxiesSOCKSEnable,
								kCFNetworkProxiesSOCKSProxy,
								kCFNetworkProxiesSOCKSPort,
								"socks5h");
				}
				else if (scheme == "https")
				{
					found = try_entry(
								kCFNetworkProxiesHTTPSEnable,
								kCFNetworkProxiesHTTPSProxy,
								kCFNetworkProxiesHTTPSPort,
								"http")
							|| try_entry(
								kCFNetworkProxiesSOCKSEnable,
								kCFNetworkProxiesSOCKSProxy,
								kCFNetworkProxiesSOCKSPort,
								"socks5h")
							|| try_entry(
								kCFNetworkProxiesHTTPEnable,
								kCFNetworkProxiesHTTPProxy,
								kCFNetworkProxiesHTTPPort,
								"http");
				}
				else
				{
					found = try_entry(
								kCFNetworkProxiesSOCKSEnable,
								kCFNetworkProxiesSOCKSProxy,
								kCFNetworkProxiesSOCKSPort,
								"socks5h")
							|| try_entry(
								kCFNetworkProxiesHTTPSEnable,
								kCFNetworkProxiesHTTPSProxy,
								kCFNetworkProxiesHTTPSPort,
								"http")
							|| try_entry(
								kCFNetworkProxiesHTTPEnable,
								kCFNetworkProxiesHTTPProxy,
								kCFNetworkProxiesHTTPPort,
								"http");
				}

				CFRelease(settings);
				if (found)
				{
					return res;
				}
#endif
			}
			return resolve_env_proxy(target_url, extra_no_proxy);
		}

		#endif
	} // namespace

	ResolvedProxy resolve_proxy(
		const ProxySettings &settings,
		std::string_view     target_url)
	{
		if (settings.mode == BM_PROXY_DIRECT)
		{
			ResolvedProxy res;
			res.use_proxy    = false;
			res.force_direct = true;
			return res;
		}

		if (settings.mode == BM_PROXY_MANUAL)
		{
			ResolvedProxy res;
			std::string   normalized = normalize_proxy_url(settings.proxy_url, "http");
			if (normalized.empty())
			{
				res.force_direct = true;
				return res;
			}
			res.use_proxy = true;
			res.proxy_url = std::move(normalized);
			res.no_proxy  = trim(settings.no_proxy);
			return res;
		}

		// BM_PROXY_SYSTEM (default)
		#if defined(_WIN32)
		return resolve_windows_system_proxy(target_url, settings.no_proxy);
		#elif defined(__APPLE__)
		return resolve_apple_system_proxy(target_url, settings.no_proxy);
		#else
		return resolve_env_proxy(target_url, settings.no_proxy);
		#endif
	}
} // namespace bm
