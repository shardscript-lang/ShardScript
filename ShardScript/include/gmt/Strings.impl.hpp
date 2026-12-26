#pragma once
#include <gmt/Strings.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gmt
{
	namespace detail
	{
		template<typename CharT>
		class FormatPiece
		{
			enum class StorageKind : std::uint8_t
			{
				EXTERNAL_VIEW,
				OWNED_STRING,
				INLINE_BUFFER
			};

			static constexpr std::size_t INLINE_CAPACITY = 64;

			StorageKind m_kind = StorageKind::EXTERNAL_VIEW;
			std::basic_string_view<CharT> m_externalView{};
			gmt::basic_string<CharT> m_owned{};
			CharT m_inlineBuf[INLINE_CAPACITY]{};
			std::size_t m_inlineLen = 0;

		public:
			[[nodiscard]] std::basic_string_view<CharT> view() const noexcept
			{
				switch (m_kind)
				{
					case StorageKind::OWNED_STRING:
						return std::basic_string_view<CharT>(m_owned.data(), m_owned.size());

					case StorageKind::INLINE_BUFFER:
						return std::basic_string_view<CharT>(m_inlineBuf, m_inlineLen);

					default:
						return m_externalView;
				}
			}

			static FormatPiece from_view(std::basic_string_view<CharT> sv) noexcept
			{
				FormatPiece piece;
				piece.m_kind = StorageKind::EXTERNAL_VIEW;
				piece.m_externalView = sv;
				return piece;
			}

			static FormatPiece from_owned(gmt::basic_string<CharT> str) noexcept
			{
				FormatPiece piece;
				piece.m_kind = StorageKind::OWNED_STRING;
				piece.m_owned = std::move(str);
				return piece;
			}

			static FormatPiece from_char(CharT ch) noexcept
			{
				FormatPiece piece;
				piece.m_kind = StorageKind::INLINE_BUFFER;
				piece.m_inlineBuf[0] = ch;
				piece.m_inlineLen = 1;
				return piece;
			}

			static FormatPiece from_ascii_buffer(const char* begin, const char* end) noexcept
			{
				FormatPiece piece;
				piece.m_kind = StorageKind::INLINE_BUFFER;

				const std::size_t len = static_cast<std::size_t>(end - begin);
				const std::size_t clamped = len < INLINE_CAPACITY ? len : INLINE_CAPACITY;

				for (std::size_t i = 0; i < clamped; ++i)
					piece.m_inlineBuf[i] = static_cast<CharT>(static_cast<std::uint8_t>(begin[i]));

				piece.m_inlineLen = clamped;
				return piece;
			}
		};

		template<typename CharT, typename T>
		[[nodiscard]] FormatPiece<CharT> make_format_piece(const T& value)
		{
			using Raw = std::remove_cvref_t<T>;
			using Decayed = std::decay_t<T>;

			constexpr bool isNarrowPtr = std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>;
			constexpr bool isWidePtr = std::is_same_v<Decayed, const wchar_t*> || std::is_same_v<Decayed, wchar_t*>;
			constexpr bool isNumeric = std::is_integral_v<Raw> || std::is_floating_point_v<Raw>;

			if constexpr (std::is_same_v<CharT, char>)
			{
				if constexpr (std::is_same_v<Raw, char>)
				{
					return FormatPiece<char>::from_char(value);
				}
				else if constexpr (std::is_same_v<Raw, wchar_t>)
				{
					return FormatPiece<char>::from_owned(wide_to_utf8(std::wstring_view(&value, 1)));
				}
				else if constexpr (std::is_same_v<Raw, bool>)
				{
					return FormatPiece<char>::from_view(value ? std::string_view("true") : std::string_view("false"));
				}
				else if constexpr (isNarrowPtr)
				{
					return FormatPiece<char>::from_view(value != nullptr ? std::string_view(value) : std::string_view());
				}
				else if constexpr (std::is_convertible_v<const T&, std::string_view>)
				{
					return FormatPiece<char>::from_view(std::string_view(value));
				}
				else if constexpr (isWidePtr)
				{
					return FormatPiece<char>::from_owned(value != nullptr ? wide_to_utf8(value) : gmt::string());
				}
				else if constexpr (std::is_convertible_v<const T&, std::wstring_view>)
				{
					return FormatPiece<char>::from_owned(wide_to_utf8(std::wstring_view(value)));
				}
				else if constexpr (isNumeric)
				{
					char buffer[64];
					const std::to_chars_result res = std::to_chars(buffer, buffer + sizeof(buffer), value);

					if (res.ec == std::errc())
						return FormatPiece<char>::from_ascii_buffer(buffer, res.ptr);

					return FormatPiece<char>::from_view({});
				}
				else
				{
					static_assert(!sizeof(T*), "gmt::format: unsupported argument type");
				}
			}
			else
			{
				if constexpr (std::is_same_v<Raw, wchar_t>)
				{
					return FormatPiece<wchar_t>::from_char(value);
				}
				else if constexpr (std::is_same_v<Raw, char>)
				{
					if (static_cast<std::uint8_t>(value) < 0x80u)
						return FormatPiece<wchar_t>::from_ascii_buffer(&value, &value + 1);

					return FormatPiece<wchar_t>::from_owned(utf8_to_wide(std::string_view(&value, 1)));
				}
				else if constexpr (std::is_same_v<Raw, bool>)
				{
					return FormatPiece<wchar_t>::from_view(value ? std::wstring_view(L"true") : std::wstring_view(L"false"));
				}
				else if constexpr (isWidePtr)
				{
					return FormatPiece<wchar_t>::from_view(value != nullptr ? std::wstring_view(value) : std::wstring_view());
				}
				else if constexpr (std::is_convertible_v<const T&, std::wstring_view>)
				{
					return FormatPiece<wchar_t>::from_view(std::wstring_view(value));
				}
				else if constexpr (isNarrowPtr)
				{
					return FormatPiece<wchar_t>::from_owned(value != nullptr ? utf8_to_wide(value) : gmt::wstring());
				}
				else if constexpr (std::is_convertible_v<const T&, std::string_view>)
				{
					return FormatPiece<wchar_t>::from_owned(utf8_to_wide(std::string_view(value)));
				}
				else if constexpr (isNumeric)
				{
					char buffer[64];
					const std::to_chars_result res = std::to_chars(buffer, buffer + sizeof(buffer), value);

					if (res.ec == std::errc())
						return FormatPiece<wchar_t>::from_ascii_buffer(buffer, res.ptr);

					return FormatPiece<wchar_t>::from_view({});
				}
				else
				{
					static_assert(!sizeof(T*), "gmt::formatw: unsupported argument type");
				}
			}
		}

		template<typename CharT>
		inline bool parse_placeholder_index(
			std::basic_string_view<CharT> fmt,
			std::size_t openBrace,
			std::size_t& closeBrace,
			std::size_t& outIndex,
			bool& outExplicit) noexcept
		{
			const std::size_t len = fmt.size();
			if (openBrace + 1 >= len)
				return false;

			const CharT rbrace = static_cast<CharT>('}');
			if (fmt[openBrace + 1] == rbrace)
			{
				closeBrace = openBrace + 1;
				outExplicit = false;
				return true;
			}

			const CharT digitZero = static_cast<CharT>('0');
			const CharT digitNine = static_cast<CharT>('9');

			std::size_t index = 0;
			std::size_t pos = openBrace + 1;
			bool hasDigits = false;

			while (pos < len)
			{
				const CharT ch = fmt[pos];
				const bool isDigit = (ch >= digitZero) && (ch <= digitNine);

				if (isDigit)
				{
					index = index * 10u + static_cast<std::size_t>(ch - digitZero);
					hasDigits = true;
					++pos;
				}
				else if (ch == rbrace && hasDigits)
				{
					closeBrace = pos;
					outIndex = index;
					outExplicit = true;
					return true;
				}
				else
				{
					return false;
				}
			}

			return false;
		}

		template<typename CharT>
		[[nodiscard]] inline std::size_t measure_formatted_size(
			std::basic_string_view<CharT> fmt,
			const std::basic_string_view<CharT>* args,
			std::size_t argCount) noexcept
		{
			const CharT lbrace = static_cast<CharT>('{');
			const CharT rbrace = static_cast<CharT>('}');
			const std::size_t len = fmt.size();

			std::size_t totalSize = 0;
			std::size_t nextArg = 0;
			std::size_t i = 0;

			while (i < len)
			{
				const CharT ch = fmt[i];
				const bool hasNext = (i + 1) < len;

				if (ch == lbrace)
				{
					if (hasNext && fmt[i + 1] == lbrace)
					{
						totalSize += 1;
						i += 2;
						continue;
					}

					std::size_t closeBrace = 0;
					std::size_t explicitIndex = 0;
					bool isExplicit = false;

					if (parse_placeholder_index(fmt, i, closeBrace, explicitIndex, isExplicit))
					{
						const std::size_t argIndex = isExplicit ? explicitIndex : nextArg++;
						if (argIndex < argCount)
							totalSize += args[argIndex].size();
						else
							totalSize += closeBrace - i + 1;

						i = closeBrace + 1;
						continue;
					}
				}
				else if (ch == rbrace && hasNext)
				{
					if (fmt[i + 1] == rbrace)
					{
						totalSize += 1;
						i += 2;
						continue;
					}
				}

				totalSize += 1;
				++i;
			}

			return totalSize;
		}

		template<typename CharT>
		[[nodiscard]] gmt::basic_string<CharT> format_impl(
			std::basic_string_view<CharT> fmt,
			const std::basic_string_view<CharT>* args,
			std::size_t argCount)
		{
			const CharT lbrace = static_cast<CharT>('{');
			const CharT rbrace = static_cast<CharT>('}');
			const std::size_t len = fmt.size();

			gmt::basic_string<CharT> result;
			result.reserve(measure_formatted_size(fmt, args, argCount));

			std::size_t nextArg = 0;
			std::size_t chunkStart = 0;
			std::size_t i = 0;

			while (i < len)
			{
				const CharT ch = fmt[i];
				const bool hasNext = (i + 1) < len;

				if (ch == lbrace)
				{
					if (hasNext && fmt[i + 1] == lbrace)
					{
						result.append(fmt.data() + chunkStart, i - chunkStart);
						result.push_back(lbrace);
						i += 2;
						chunkStart = i;
						continue;
					}

					std::size_t closeBrace = 0;
					std::size_t explicitIndex = 0;
					bool isExplicit = false;

					if (parse_placeholder_index(fmt, i, closeBrace, explicitIndex, isExplicit))
					{
						const std::size_t argIndex = isExplicit ? explicitIndex : nextArg++;
						if (argIndex < argCount)
						{
							result.append(fmt.data() + chunkStart, i - chunkStart);
							result.append(args[argIndex].data(), args[argIndex].size());
							i = closeBrace + 1;
							chunkStart = i;
							continue;
						}
					}
				}
				else if (ch == rbrace && hasNext)
				{
					if (fmt[i + 1] == rbrace)
					{
						result.append(fmt.data() + chunkStart, i - chunkStart);
						result.push_back(rbrace);
						i += 2;
						chunkStart = i;
						continue;
					}
				}

				++i;
			}

			if (chunkStart < len)
				result.append(fmt.data() + chunkStart, len - chunkStart);

			return result;
		}
	}

	template<typename... Args>
	[[nodiscard]] gmt::string format(std::string_view fmt, const Args&... args)
	{
		if constexpr (sizeof...(Args) == 0)
		{
			return detail::format_impl<char>(fmt, nullptr, 0);
		}
		else
		{
			std::array<detail::FormatPiece<char>, sizeof...(Args)> pieces = {
				detail::make_format_piece<char>(args)...
			};
			std::array<std::string_view, sizeof...(Args)> views{};

			for (std::size_t i = 0; i < sizeof...(Args); ++i)
				views[i] = pieces[i].view();

			return detail::format_impl<char>(fmt, views.data(), views.size());
		}
	}

	template<typename... Args>
	[[nodiscard]] gmt::string format(const char* fmt, const Args&... args)
	{
		return format(fmt != nullptr ? std::string_view(fmt) : std::string_view(), args...);
	}

	template<typename... Args>
	[[nodiscard]] gmt::wstring formatw(std::wstring_view fmt, const Args&... args)
	{
		if constexpr (sizeof...(Args) == 0)
		{
			return detail::format_impl<wchar_t>(fmt, nullptr, 0);
		}
		else
		{
			std::array<detail::FormatPiece<wchar_t>, sizeof...(Args)> pieces = {
				detail::make_format_piece<wchar_t>(args)...
			};
			std::array<std::wstring_view, sizeof...(Args)> views{};

			for (std::size_t i = 0; i < sizeof...(Args); ++i)
				views[i] = pieces[i].view();

			return detail::format_impl<wchar_t>(fmt, views.data(), views.size());
		}
	}

	template<typename... Args>
	[[nodiscard]] gmt::wstring formatw(const wchar_t* fmt, const Args&... args)
	{
		return formatw(fmt != nullptr ? std::wstring_view(fmt) : std::wstring_view(), args...);
	}
}
