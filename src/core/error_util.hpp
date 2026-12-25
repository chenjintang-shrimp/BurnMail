#pragma once

#include "burnmail/error.h"
#include "burnmail/export.h"

#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace bm
{
	struct Error
	{
		bm_status_t code        = BM_ERR_INTERNAL;
		int32_t     detail_code = 0;
		std::string message;

		static Error make(bm_status_t c, std::string msg, int32_t detail = 0)
		{
			return Error{c, detail, std::move(msg)};
		}
	};

	template<typename T>
	class Result
	{
	public:
		Result(T val) : data_(std::move(val))
		{}

		Result(Error err) : data_(std::move(err))
		{}

		[[nodiscard]] bool ok() const noexcept
		{
			return std::holds_alternative<T>(data_);
		}

		[[nodiscard]] explicit operator bool() const noexcept
		{
			return ok();
		}

		[[nodiscard]] T &value() &
		{
			return std::get<T>(data_);
		}

		[[nodiscard]] const T &value() const &
		{
			return std::get<T>(data_);
		}

		[[nodiscard]] T &&value() &&
		{
			return std::get<T>(std::move(data_));
		}

		[[nodiscard]] const Error &error() const &
		{
			return std::get<Error>(data_);
		}

		[[nodiscard]] Error &&error() &&
		{
			return std::get<Error>(std::move(data_));
		}

	private:
		std::variant<T, Error> data_;
	};

	template<>
	class Result<void>
	{
	public:
		Result() = default;

		Result(Error err) : err_(std::move(err))
		{}

		[[nodiscard]] bool ok() const noexcept
		{
			return !err_.has_value();
		}

		[[nodiscard]] explicit operator bool() const noexcept
		{
			return ok();
		}

		[[nodiscard]] const Error &error() const &
		{
			return *err_;
		}

	private:
		std::optional<Error> err_;
	};

	char *dup_cstr(std::string_view sv);

	char *dup_cstr_optional(std::string_view sv);

	bm_status_t set_out_error(bm_error_t **out_error, const Error &err);

	void clear_out_error(bm_error_t * *out_error);
} // namespace bm
