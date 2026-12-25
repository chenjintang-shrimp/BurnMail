#pragma once

#include "burnmail/types.h"

#include <string>
#include <string_view>

namespace bm
{
	struct ProxySettings
	{
		bm_proxy_mode_t mode = BM_PROXY_SYSTEM;
		std::string     proxy_url;
		std::string     no_proxy;

		static ProxySettings from_c(const bm_proxy_config_t &cfg)
		{
			ProxySettings s;
			s.mode = cfg.mode;
			if (cfg.proxy_url)
			{
				s.proxy_url = cfg.proxy_url;
			}
			if (cfg.no_proxy)
			{
				s.no_proxy = cfg.no_proxy;
			}
			return s;
		}
	};

	struct ResolvedProxy
	{
		bool        use_proxy    = false;
		bool        force_direct = false;
		std::string proxy_url;
		std::string no_proxy;
	};

	/**
 * Resolves effective proxy settings for a target URL.
 * - BM_PROXY_SYSTEM: queries OS system proxy (WinHTTP on Windows, CFNetwork on Apple,
 *   environment variables on Linux/Android and as fallback).
 * - BM_PROXY_DIRECT: forces direct connection, bypassing OS and environment proxies.
 * - BM_PROXY_MANUAL: applies explicit proxy_url and no_proxy.
 */
	ResolvedProxy resolve_proxy(
		const ProxySettings &settings,
		std::string_view     target_url);
} // namespace bm
