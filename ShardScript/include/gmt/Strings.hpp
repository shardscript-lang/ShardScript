#pragma once
#include <shard/Definitions.hpp>

#include <gmt/Containers.hpp>

#include <string_view>

namespace gmt
{
	// ---- encoding conversions --------------------------------------------------

	SHARD_API gmt::string wide_to_utf8(std::wstring_view wstr);
	SHARD_API gmt::string wide_to_utf8(const wchar_t* wstr);

	SHARD_API gmt::wstring utf8_to_wide(std::string_view narrow);
	SHARD_API gmt::wstring utf8_to_wide(const char* narrow);

	SHARD_API gmt::string wide_to_ansi(std::wstring_view wstr);
	SHARD_API gmt::string wide_to_ansi(const wchar_t* wstr);

	SHARD_API gmt::wstring ansi_to_wide(std::string_view narrow);
	SHARD_API gmt::wstring ansi_to_wide(const char* narrow);

	SHARD_API gmt::wstring utf16_to_wide(const void* ptr);

	SHARD_API gmt::string wide_to_narrow(std::wstring_view wstr);
	SHARD_API gmt::string wide_to_narrow(const wchar_t* wstr);

	// ---- formatting ------------------------------------------------------------

	/// <summary>
	/// Formats a UTF-8 template string using {} / {n} placeholders and {{ / }} escapes,
	/// automatically converting wide string-like arguments to UTF-8 in a single allocation.
	/// </summary>
	template<typename... Args>
	[[nodiscard]] gmt::string format(std::string_view fmt, const Args&... args);

	template<typename... Args>
	[[nodiscard]] gmt::string format(const char* fmt, const Args&... args);

	/// <summary>
	/// Formats a wide template string using {} / {n} placeholders and {{ / }} escapes,
	/// automatically converting UTF-8 string-like arguments to wide strings in a single allocation.
	/// </summary>
	template<typename... Args>
	[[nodiscard]] gmt::wstring formatw(std::wstring_view fmt, const Args&... args);

	template<typename... Args>
	[[nodiscard]] gmt::wstring formatw(const wchar_t* fmt, const Args&... args);
}

#include <gmt/Strings.impl.hpp>
