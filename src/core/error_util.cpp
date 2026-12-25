#include "core/error_util.hpp"

#include "burnmail/mail.h"

#include <cstring>
#include <new>

namespace bm
{
	char *dup_cstr(std::string_view sv)
	{
		char *buf = new(std::nothrow) char[sv.size() + 1];
		if (!buf)
		{
			return nullptr;
		}
		if (!sv.empty())
		{
			std::memcpy(buf, sv.data(), sv.size());
		}
		buf[sv.size()] = '\0';
		return buf;
	}

	char *dup_cstr_optional(std::string_view sv)
	{
		if (sv.empty())
		{
			return nullptr;
		}
		return dup_cstr(sv);
	}

	void clear_out_error(bm_error_t **out_error)
	{
		if (out_error)
		{
			*out_error = nullptr;
		}
	}

	bm_status_t set_out_error(bm_error_t **out_error, const Error &err)
	{
		if (out_error)
		{
			auto *e = new(std::nothrow) bm_error_t{};
			if (e)
			{
				e->code        = err.code;
				e->detail_code = err.detail_code;
				e->message     = dup_cstr(err.message);
				*out_error     = e;
			}
			else
			{
				*out_error = nullptr;
			}
		}
		return err.code;
	}
} // namespace bm

extern "C"
{
	BURNMAIL_API uint32_t BURNMAIL_CALL bm_abi_version(void)
	{
		return BURNMAIL_ABI_VERSION;
	}

	BURNMAIL_API const char * BURNMAIL_CALL bm_version_string(void)
	{
		return "0.1.0";
	}

	BURNMAIL_API void BURNMAIL_CALL bm_string_free(char *str)
	{
		delete[] str;
	}

	BURNMAIL_API void BURNMAIL_CALL bm_bytes_free(uint8_t *bytes)
	{
		delete[] bytes;
	}

	BURNMAIL_API void BURNMAIL_CALL bm_error_free(bm_error_t *err)
	{
		if (!err)
		{
			return;
		}
		delete[] const_cast<char *>(err->message);
		delete err;
	}
} // extern "C"
