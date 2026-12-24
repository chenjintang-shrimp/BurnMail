#ifndef BURNMAIL_EXPORT_H
#define BURNMAIL_EXPORT_H

#include <stdint.h>

#define BURNMAIL_ABI_VERSION 1u

#if defined(BURNMAIL_STATIC)
#    define BURNMAIL_API
#elif defined(_WIN32) || defined(__CYGWIN__)
#    if defined(BURNMAIL_BUILDING_CORE)
#        define BURNMAIL_API __declspec(dllexport)
#    else
#        define BURNMAIL_API __declspec(dllimport)
#    endif
#elif defined(__GNUC__) || defined(__clang__)
#    define BURNMAIL_API __attribute__((visibility("default")))
#else
#    define BURNMAIL_API
#endif

#if defined(_WIN32)
#    define BURNMAIL_CALL __cdecl
#else
#    define BURNMAIL_CALL
#endif

#ifdef __cplusplus
extern "C"
{
	#endif

	/** Returns BURNMAIL_ABI_VERSION compiled into the shared library. */
	BURNMAIL_API
	uint32_t BURNMAIL_CALL bm_abi_version(void);

	/** Returns semantic version string (static lifetime, do not free). */
	BURNMAIL_API
	const char * BURNMAIL_CALL bm_version_string(void);

	/**
 * Initializes global library state (libcurl / OpenSSL).
 * Must be called once before any other BurnMail API, from the main thread.
 */
	BURNMAIL_API
	int32_t BURNMAIL_CALL bm_global_init(void);

	/** Releases global library state. Call once at process shutdown. */
	BURNMAIL_API
	void BURNMAIL_CALL bm_global_cleanup(void);

	/** Frees any heap-allocated UTF-8 string returned by BurnMail APIs. */
	BURNMAIL_API
	void BURNMAIL_CALL bm_string_free(char *str);

	#ifdef __cplusplus
}
#endif

#endif /* BURNMAIL_EXPORT_H */
