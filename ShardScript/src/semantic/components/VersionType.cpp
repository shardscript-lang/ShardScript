#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SymbolBuilder.hpp>

#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/OperatorSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <shard/libframework/FuncCallState.hpp>
#include <shard/runtime/VirtualMachine.hpp>

#include <gmt/Containers.hpp>

#include <array>
#include <cstdint>
#include <cwctype>
#include <limits>
#include <string_view>

using namespace shard;

namespace
{
	struct VersionSymbols
	{
		StructSymbol* versionType = nullptr;
		FieldSymbol* majorField = nullptr;
		FieldSymbol* minorField = nullptr;
		FieldSymbol* patchField = nullptr;
		FieldSymbol* prereleaseField = nullptr;
		FieldSymbol* buildMetadataField = nullptr;
	};

	struct VersionData
	{
		std::int64_t major = 0;
		std::int64_t minor = 0;
		std::int64_t patch = 0;
		gmt::wstring prerelease;
		gmt::wstring buildMetadata;
	};

	VersionSymbols resolve_symbols(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();

		VersionSymbols sym;
		sym.versionType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::Version));
		sym.majorField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Version_MajorField));
		sym.minorField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Version_MinorField));
		sym.patchField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Version_PatchField));
		sym.prereleaseField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Version_PrereleaseField));
		sym.buildMetadataField = static_cast<FieldSymbol*>(table.get_standard_type(StandardTypes::Version_BuildMetadataField));
		return sym;
	}

	bool is_ascii_digit(wchar_t ch)
	{
		return ch >= L'0' && ch <= L'9';
	}

	bool is_ascii_alpha(wchar_t ch)
	{
		const bool isUpper = ch >= L'A' && ch <= L'Z';
		const bool isLower = ch >= L'a' && ch <= L'z';
		return isUpper || isLower;
	}

	bool is_ident_char(wchar_t ch)
	{
		if (is_ascii_digit(ch) || is_ascii_alpha(ch))
			return true;

		return ch == L'-';
	}

	bool is_range_separator(wchar_t ch)
	{
		return std::iswspace(static_cast<wint_t>(ch)) != 0 || ch == L',';
	}

	bool has_negative_component(std::int64_t major, std::int64_t minor, std::int64_t patch)
	{
		if (major < 0 || minor < 0)
			return true;

		return patch < 0;
	}

	bool is_all_digits(std::wstring_view text)
	{
		if (text.empty())
			return false;

		for (wchar_t ch : text)
		{
			if (!is_ascii_digit(ch))
				return false;
		}

		return true;
	}

	std::wstring_view trim_ws(std::wstring_view text)
	{
		std::size_t start = 0;

		while (start < text.size() && std::iswspace(static_cast<wint_t>(text[start])) != 0)
			++start;

		std::size_t end = text.size();

		while (end > start && std::iswspace(static_cast<wint_t>(text[end - 1])) != 0)
			--end;

		return text.substr(start, end - start);
	}

	bool is_valid_identifiers(std::wstring_view text, bool forbidNumericLeadingZero)
	{
		if (text.empty())
			return true;

		std::size_t pos = 0;

		while (true)
		{
			std::size_t dot = text.find(L'.', pos);
			std::wstring_view part = dot == std::wstring_view::npos
				? text.substr(pos)
				: text.substr(pos, dot - pos);

			if (part.empty())
				return false;

			bool allDigits = true;

			for (wchar_t ch : part)
			{
				if (!is_ident_char(ch))
					return false;

				if (!is_ascii_digit(ch))
					allDigits = false;
			}

			const bool hasLeadingZero = part.size() > 1 && part[0] == L'0';
			const bool numericLeadingZero = allDigits && hasLeadingZero;

			if (forbidNumericLeadingZero && numericLeadingZero)
				return false;

			if (dot == std::wstring_view::npos)
				break;

			pos = dot + 1;
		}

		return true;
	}

	bool is_valid_prerelease(std::wstring_view prerelease)
	{
		return is_valid_identifiers(prerelease, true);
	}

	bool is_valid_build_metadata(std::wstring_view buildMetadata)
	{
		return is_valid_identifiers(buildMetadata, false);
	}

	bool parse_non_negative_component(std::wstring_view text, std::size_t& pos, std::int64_t& out)
	{
		if (pos >= text.size() || !is_ascii_digit(text[pos]))
			return false;

		const std::size_t start = pos;
		std::int64_t value = 0;
		constexpr std::int64_t maxVal = std::numeric_limits<std::int64_t>::max();

		while (pos < text.size() && is_ascii_digit(text[pos]))
		{
			const std::int64_t digit = static_cast<std::int64_t>(text[pos] - L'0');

			if (value > (maxVal - digit) / 10)
				return false;

			value = value * 10 + digit;
			++pos;
		}

		// SemVer 2.0.0: numeric core components must not contain leading zeroes
		if (pos - start > 1 && text[start] == L'0')
			return false;

		out = value;
		return true;
	}

	bool parse_version_string(std::wstring_view raw, VersionData& out)
	{
		const std::wstring_view input = trim_ws(raw);

		if (input.empty())
			return false;

		std::size_t pos = 0;
		std::int64_t major = 0;
		std::int64_t minor = 0;
		std::int64_t patch = 0;

		if (!parse_non_negative_component(input, pos, major))
			return false;

		if (pos >= input.size() || input[pos] != L'.')
			return false;

		++pos;

		if (!parse_non_negative_component(input, pos, minor))
			return false;

		if (pos == input.size())
		{
			// Allow C#-style "MAJOR.MINOR" shorthand -> MAJOR.MINOR.0
			out.major = major;
			out.minor = minor;
			out.patch = 0;
			out.prerelease.clear();
			out.buildMetadata.clear();
			return true;
		}

		if (input[pos] != L'.')
			return false;

		++pos;

		if (!parse_non_negative_component(input, pos, patch))
			return false;

		std::wstring_view prerelease;
		std::wstring_view buildMetadata;

		if (pos < input.size() && input[pos] == L'-')
		{
			++pos;
			const std::size_t preStart = pos;
			const std::size_t plusPos = input.find(L'+', preStart);
			prerelease = plusPos == std::wstring_view::npos
				? input.substr(preStart)
				: input.substr(preStart, plusPos - preStart);

			if (prerelease.empty() || !is_valid_prerelease(prerelease))
				return false;

			pos = plusPos == std::wstring_view::npos ? input.size() : plusPos;
		}

		if (pos < input.size() && input[pos] == L'+')
		{
			++pos;
			buildMetadata = input.substr(pos);

			if (buildMetadata.empty() || !is_valid_build_metadata(buildMetadata))
				return false;

			pos = input.size();
		}

		if (pos != input.size())
			return false;

		out.major = major;
		out.minor = minor;
		out.patch = patch;
		out.prerelease.assign(prerelease);
		out.buildMetadata.assign(buildMetadata);
		return true;
	}

	std::wstring_view read_string_field(ObjectInstance instance, FieldSymbol* field)
	{
		if (instance.is_null() || field == nullptr)
			return {};

		ObjectInstance strObj = FieldView(instance, field).read();

		if (strObj.is_null())
			return {};

		return strObj.as_string();
	}

	VersionData read_version(ObjectInstance instance, const VersionSymbols& sym)
	{
		VersionData data;

		if (instance.is_null())
			return data;

		data.major = instance.get_field(sym.majorField).as_integer();
		data.minor = instance.get_field(sym.minorField).as_integer();
		data.patch = instance.get_field(sym.patchField).as_integer();
		data.prerelease.assign(read_string_field(instance, sym.prereleaseField));
		data.buildMetadata.assign(read_string_field(instance, sym.buildMetadataField));
		return data;
	}

	void write_version(FuncCallState& state, ObjectInstance instance, const VersionSymbols& sym, const VersionData& data)
	{
		ScopedPin pin = state.pin(instance);
		instance.get_field(sym.majorField).write_integer(data.major);
		instance.get_field(sym.minorField).write_integer(data.minor);
		instance.get_field(sym.patchField).write_integer(data.patch);

		ObjectInstance preStr = state.create_string(data.prerelease);
		instance.set_field(sym.prereleaseField, preStr);

		ObjectInstance metaStr = state.create_string(data.buildMetadata);
		instance.set_field(sym.buildMetadataField, metaStr);
	}

	ObjectInstance allocate_version(FuncCallState& state, const VersionData& data)
	{
		const VersionSymbols sym = resolve_symbols(state);
		ObjectInstance instance = state.allocate_instance(sym.versionType);
		ScopedPin pin = state.pin(instance);
		write_version(state, instance, sym, data);
		return instance;
	}

	std::int64_t compare_prerelease(std::wstring_view left, std::wstring_view right)
	{
		if (left.empty() && right.empty())
			return 0;

		// SemVer 2.0.0 §11.3: a pre-release version has lower precedence than a normal version
		if (left.empty())
			return 1;

		if (right.empty())
			return -1;

		std::size_t posL = 0;
		std::size_t posR = 0;

		while (true)
		{
			const std::size_t dotL = left.find(L'.', posL);
			const std::size_t dotR = right.find(L'.', posR);

			const std::wstring_view idL = dotL == std::wstring_view::npos ? left.substr(posL) : left.substr(posL, dotL - posL);
			const std::wstring_view idR = dotR == std::wstring_view::npos ? right.substr(posR) : right.substr(posR, dotR - posR);

			if (idL != idR)
			{
				const bool numL = is_all_digits(idL);
				const bool numR = is_all_digits(idR);

				if (numL && numR)
				{
					// No leading zeros, so longer numeric string is strictly greater
					if (idL.size() != idR.size())
						return idL.size() < idR.size() ? -1 : 1;

					return idL < idR ? -1 : 1;
				}

				// SemVer 2.0.0 §11.4.3: numeric identifiers always have lower precedence than non-numeric
				if (numL != numR)
					return numL ? -1 : 1;

				return idL < idR ? -1 : 1;
			}

			const bool endL = dotL == std::wstring_view::npos;
			const bool endR = dotR == std::wstring_view::npos;

			if (endL && endR)
				return 0;

			if (endL)
				return -1;

			if (endR)
				return 1;

			posL = dotL + 1;
			posR = dotR + 1;
		}
	}

	std::int64_t compare_versions(const VersionData& left, const VersionData& right)
	{
		if (left.major != right.major)
			return left.major < right.major ? -1 : 1;

		if (left.minor != right.minor)
			return left.minor < right.minor ? -1 : 1;

		if (left.patch != right.patch)
			return left.patch < right.patch ? -1 : 1;

		return compare_prerelease(left.prerelease, right.prerelease);
	}

	std::int64_t compare_instances(FuncCallState& state, ObjectInstance left, ObjectInstance right)
	{
		if (left.is_null() && right.is_null())
			return 0;

		if (left.is_null())
			return -1;

		if (right.is_null())
			return 1;

		const VersionSymbols sym = resolve_symbols(state);
		return compare_versions(read_version(left, sym), read_version(right, sym));
	}

	void append_int(gmt::wstring& out, std::int64_t value)
	{
		wchar_t buffer[32];
		std::uint64_t u = value < 0
			? (0ULL - static_cast<std::uint64_t>(value))
			: static_cast<std::uint64_t>(value);
		wchar_t* p = buffer + 32;

		if (u == 0)
		{
			*--p = L'0';
		}
		else
		{
			while (u > 0)
			{
				*--p = static_cast<wchar_t>(L'0' + (u % 10));
				u /= 10;
			}
		}

		if (value < 0)
			*--p = L'-';

		out.append(p, static_cast<std::size_t>((buffer + 32) - p));
	}

	gmt::wstring format_version(const VersionData& data)
	{
		gmt::wstring out;
		out.reserve(32 + data.prerelease.size() + data.buildMetadata.size());
		append_int(out, data.major);
		out.push_back(L'.');
		append_int(out, data.minor);
		out.push_back(L'.');
		append_int(out, data.patch);

		if (!data.prerelease.empty())
		{
			out.push_back(L'-');
			out.append(data.prerelease);
		}

		if (!data.buildMetadata.empty())
		{
			out.push_back(L'+');
			out.append(data.buildMetadata);
		}

		return out;
	}

	enum class RangeOp
	{
		EQUAL,
		GREATER,
		GREATER_OR_EQUAL,
		LESS,
		LESS_OR_EQUAL,
		COMPATIBLE,
		APPROXIMATELY,
	};

	bool evaluate_range_constraint(const VersionData& version, std::wstring_view token, bool& valid)
	{
		token = trim_ws(token);

		if (token.empty())
		{
			valid = false;
			return false;
		}

		RangeOp op = RangeOp::EQUAL;
		std::size_t pos = 0;

		if (token[pos] == L'^')
		{
			op = RangeOp::COMPATIBLE;
			++pos;
		}
		else if (token[pos] == L'~')
		{
			op = RangeOp::APPROXIMATELY;
			++pos;
		}
		else if (token[pos] == L'>')
		{
			++pos;

			if (pos < token.size() && token[pos] == L'=')
			{
				op = RangeOp::GREATER_OR_EQUAL;
				++pos;
			}
			else
			{
				op = RangeOp::GREATER;
			}
		}
		else if (token[pos] == L'<')
		{
			++pos;

			if (pos < token.size() && token[pos] == L'=')
			{
				op = RangeOp::LESS_OR_EQUAL;
				++pos;
			}
			else
			{
				op = RangeOp::LESS;
			}
		}
		else if (token[pos] == L'=')
		{
			++pos;
		}

		VersionData target;

		if (!parse_version_string(token.substr(pos), target))
		{
			valid = false;
			return false;
		}

		valid = true;

		switch (op)
		{
			case RangeOp::EQUAL:
				return compare_versions(version, target) == 0;

			case RangeOp::GREATER:
				return compare_versions(version, target) > 0;

			case RangeOp::GREATER_OR_EQUAL:
				return compare_versions(version, target) >= 0;

			case RangeOp::LESS:
				return compare_versions(version, target) < 0;

			case RangeOp::LESS_OR_EQUAL:
				return compare_versions(version, target) <= 0;

			case RangeOp::COMPATIBLE:
			{
				if (compare_versions(version, target) < 0)
					return false;

				VersionData upper = target;
				upper.prerelease = L"0";
				upper.buildMetadata.clear();

				constexpr std::int64_t maxVal = std::numeric_limits<std::int64_t>::max();

				if (target.major > 0)
				{
					if (target.major == maxVal)
						return true;

					upper.major = target.major + 1;
					upper.minor = 0;
					upper.patch = 0;
				}
				else if (target.minor > 0)
				{
					if (target.minor == maxVal)
						return true;

					upper.minor = target.minor + 1;
					upper.patch = 0;
				}
				else
				{
					if (target.patch == maxVal)
						return true;

					upper.patch = target.patch + 1;
				}

				return compare_versions(version, upper) < 0;
			}

			case RangeOp::APPROXIMATELY:
			{
				if (compare_versions(version, target) < 0)
					return false;

				constexpr std::int64_t maxVal = std::numeric_limits<std::int64_t>::max();

				if (target.minor == maxVal)
					return true;

				VersionData upper;
				upper.major = target.major;
				upper.minor = target.minor + 1;
				upper.patch = 0;
				upper.prerelease = L"0";
				return compare_versions(version, upper) < 0;
			}
		}

		return false;
	}

	// ---- Constructors ------------------------------------------------------

	void version_ctor_default(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		write_version(state, state.self(), sym, VersionData{});
	}

	void version_ctor_major_minor(FuncCallState& state)
	{
		const std::int64_t major = state.get_integer_argument(1);
		const std::int64_t minor = state.get_integer_argument(2);

		if (major < 0 || minor < 0)
		{
			state.throw_argument_out_of_range(L"Version components cannot be negative.");
			return;
		}

		VersionData data;
		data.major = major;
		data.minor = minor;
		write_version(state, state.self(), resolve_symbols(state), data);
	}

	void version_ctor_major_minor_patch(FuncCallState& state)
	{
		const std::int64_t major = state.get_integer_argument(1);
		const std::int64_t minor = state.get_integer_argument(2);
		const std::int64_t patch = state.get_integer_argument(3);

		if (has_negative_component(major, minor, patch))
		{
			state.throw_argument_out_of_range(L"Version components cannot be negative.");
			return;
		}

		VersionData data;
		data.major = major;
		data.minor = minor;
		data.patch = patch;
		write_version(state, state.self(), resolve_symbols(state), data);
	}

	void version_ctor_prerelease(FuncCallState& state)
	{
		const std::int64_t major = state.get_integer_argument(1);
		const std::int64_t minor = state.get_integer_argument(2);
		const std::int64_t patch = state.get_integer_argument(3);

		if (has_negative_component(major, minor, patch))
		{
			state.throw_argument_out_of_range(L"Version components cannot be negative.");
			return;
		}

		std::wstring_view pre;

		if (!state.get_argument(4).is_null())
			pre = state.get_string_argument(4);

		if (!is_valid_prerelease(pre))
		{
			state.throw_format(L"Invalid semantic version prerelease identifier.");
			return;
		}

		VersionData data;
		data.major = major;
		data.minor = minor;
		data.patch = patch;
		data.prerelease.assign(pre);
		write_version(state, state.self(), resolve_symbols(state), data);
	}

	void version_ctor_full(FuncCallState& state)
	{
		const std::int64_t major = state.get_integer_argument(1);
		const std::int64_t minor = state.get_integer_argument(2);
		const std::int64_t patch = state.get_integer_argument(3);

		if (has_negative_component(major, minor, patch))
		{
			state.throw_argument_out_of_range(L"Version components cannot be negative.");
			return;
		}

		std::wstring_view pre;

		if (!state.get_argument(4).is_null())
			pre = state.get_string_argument(4);

		std::wstring_view meta;

		if (!state.get_argument(5).is_null())
			meta = state.get_string_argument(5);

		if (!is_valid_prerelease(pre))
		{
			state.throw_format(L"Invalid semantic version prerelease identifier.");
			return;
		}

		if (!is_valid_build_metadata(meta))
		{
			state.throw_format(L"Invalid semantic version build metadata.");
			return;
		}

		VersionData data;
		data.major = major;
		data.minor = minor;
		data.patch = patch;
		data.prerelease.assign(pre);
		data.buildMetadata.assign(meta);
		write_version(state, state.self(), resolve_symbols(state), data);
	}

	void version_ctor_string(FuncCallState& state)
	{
		if (state.get_argument(1).is_null())
		{
			state.throw_argument_null(L"Version string cannot be null.");
			return;
		}

		VersionData data;

		if (!parse_version_string(state.get_string_argument(1), data))
		{
			state.throw_format(L"Invalid semantic version string.");
			return;
		}

		write_version(state, state.self(), resolve_symbols(state), data);
	}

	// ---- Properties --------------------------------------------------------

	void version_get_major(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		state.set_return_integer(state.self().get_field(sym.majorField).as_integer());
	}

	void version_get_minor(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		state.set_return_integer(state.self().get_field(sym.minorField).as_integer());
	}

	void version_get_patch(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		state.set_return_integer(state.self().get_field(sym.patchField).as_integer());
	}

	void version_get_prerelease(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		ObjectInstance strObj = FieldView(state.self(), sym.prereleaseField).read();

		if (strObj.is_null())
			state.set_return_string(L"");
		else
			state.set_return(strObj);
	}

	void version_get_build_metadata(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		ObjectInstance strObj = FieldView(state.self(), sym.buildMetadataField).read();

		if (strObj.is_null())
			state.set_return_string(L"");
		else
			state.set_return(strObj);
	}

	void version_get_is_prerelease(FuncCallState& state)
	{
		const VersionSymbols sym = resolve_symbols(state);
		state.set_return_boolean(!read_string_field(state.self(), sym.prereleaseField).empty());
	}

	// ---- Static methods ----------------------------------------------------

	void version_parse(FuncCallState& state)
	{
		if (state.get_argument(0).is_null())
		{
			state.throw_argument_null(L"Version string cannot be null.");
			return;
		}

		VersionData data;

		if (!parse_version_string(state.get_string_argument(0), data))
		{
			state.throw_format(L"Invalid semantic version string.");
			return;
		}

		state.set_return(allocate_version(state, data));
	}

	void version_try_parse(FuncCallState& state)
	{
		if (state.get_argument(0).is_null())
		{
			state.set_return(ObjectInstance::null());
			return;
		}

		VersionData data;

		if (!parse_version_string(state.get_string_argument(0), data))
		{
			state.set_return(ObjectInstance::null());
			return;
		}

		state.set_return(allocate_version(state, data));
	}

	// ---- Instance methods --------------------------------------------------

	void version_to_string(FuncCallState& state)
	{
		const VersionData data = read_version(state.self(), resolve_symbols(state));
		state.set_return_string(format_version(data));
	}

	void version_to_string_fields(FuncCallState& state)
	{
		const std::int64_t fieldCount = state.get_integer_argument(1);

		if (fieldCount < 0 || fieldCount > 3)
		{
			state.throw_argument_out_of_range(L"Version fieldCount must be between 0 and 3.");
			return;
		}

		if (fieldCount == 0)
		{
			state.set_return_string(L"");
			return;
		}

		const VersionData data = read_version(state.self(), resolve_symbols(state));
		gmt::wstring out;
		append_int(out, data.major);

		if (fieldCount >= 2)
		{
			out.push_back(L'.');
			append_int(out, data.minor);
		}

		if (fieldCount >= 3)
		{
			out.push_back(L'.');
			append_int(out, data.patch);
		}

		state.set_return_string(out);
	}

	void version_compare_to(FuncCallState& state)
	{
		state.set_return_integer(compare_instances(state, state.self(), state.get_argument(1)));
	}

	void version_get_hash_code(FuncCallState& state)
	{
		const VersionData data = read_version(state.self(), resolve_symbols(state));

		// FNV-1a over major, minor, patch and prerelease (ignoring buildMetadata to match equality)
		std::uint64_t hash = 0xCBF29CE484222325ULL;
		auto mix_u64 = [&](std::uint64_t v)
		{
			for (std::uint32_t shift = 0; shift < 64; shift += 8)
			{
				hash ^= (v >> shift) & 0xFFULL;
				hash *= 0x100000001B3ULL;
			}
		};

		mix_u64(static_cast<std::uint64_t>(data.major));
		mix_u64(static_cast<std::uint64_t>(data.minor));
		mix_u64(static_cast<std::uint64_t>(data.patch));

		for (wchar_t ch : data.prerelease)
		{
			hash ^= static_cast<std::uint64_t>(ch);
			hash *= 0x100000001B3ULL;
		}

		state.set_return_integer(static_cast<std::int64_t>(hash));
	}

	void version_equals_exact(FuncCallState& state)
	{
		ObjectInstance other = state.get_argument(1);

		if (other.is_null())
		{
			state.set_return_boolean(false);
			return;
		}

		const VersionSymbols sym = resolve_symbols(state);
		const VersionData left = read_version(state.self(), sym);
		const VersionData right = read_version(other, sym);

		const bool majorMinorEqual = left.major == right.major && left.minor == right.minor;
		const bool coreEqual = majorMinorEqual && left.patch == right.patch;
		const bool suffixEqual = left.prerelease == right.prerelease && left.buildMetadata == right.buildMetadata;

		state.set_return_boolean(coreEqual && suffixEqual);
	}

	void version_clone(FuncCallState& state)
	{
		const VersionData data = read_version(state.self(), resolve_symbols(state));
		state.set_return(allocate_version(state, data));
	}

	void version_next_major(FuncCallState& state)
	{
		VersionData data = read_version(state.self(), resolve_symbols(state));

		if (data.major == std::numeric_limits<std::int64_t>::max())
		{
			state.throw_overflow(L"Version major component overflow.");
			return;
		}

		data.major += 1;
		data.minor = 0;
		data.patch = 0;
		data.prerelease.clear();
		data.buildMetadata.clear();
		state.set_return(allocate_version(state, data));
	}

	void version_next_minor(FuncCallState& state)
	{
		VersionData data = read_version(state.self(), resolve_symbols(state));

		if (data.minor == std::numeric_limits<std::int64_t>::max())
		{
			state.throw_overflow(L"Version minor component overflow.");
			return;
		}

		data.minor += 1;
		data.patch = 0;
		data.prerelease.clear();
		data.buildMetadata.clear();
		state.set_return(allocate_version(state, data));
	}

	void version_next_patch(FuncCallState& state)
	{
		VersionData data = read_version(state.self(), resolve_symbols(state));

		if (data.patch == std::numeric_limits<std::int64_t>::max())
		{
			state.throw_overflow(L"Version patch component overflow.");
			return;
		}

		data.patch += 1;
		data.prerelease.clear();
		data.buildMetadata.clear();
		state.set_return(allocate_version(state, data));
	}

	void version_with_prerelease(FuncCallState& state)
	{
		std::wstring_view pre;

		if (!state.get_argument(1).is_null())
			pre = state.get_string_argument(1);

		if (!is_valid_prerelease(pre))
		{
			state.throw_format(L"Invalid semantic version prerelease identifier.");
			return;
		}

		VersionData data = read_version(state.self(), resolve_symbols(state));
		data.prerelease.assign(pre);
		state.set_return(allocate_version(state, data));
	}

	void version_with_build_metadata(FuncCallState& state)
	{
		std::wstring_view meta;

		if (!state.get_argument(1).is_null())
			meta = state.get_string_argument(1);

		if (!is_valid_build_metadata(meta))
		{
			state.throw_format(L"Invalid semantic version build metadata.");
			return;
		}

		VersionData data = read_version(state.self(), resolve_symbols(state));
		data.buildMetadata.assign(meta);
		state.set_return(allocate_version(state, data));
	}

	void version_satisfies(FuncCallState& state)
	{
		if (state.get_argument(1).is_null())
		{
			state.throw_argument_null(L"Version range expression cannot be null.");
			return;
		}

		const std::wstring_view expr = state.get_string_argument(1);
		const VersionData version = read_version(state.self(), resolve_symbols(state));

		std::size_t count = 0;
		bool matched = true;
		std::size_t start = 0;

		while (start < expr.size())
		{
			while (start < expr.size() && is_range_separator(expr[start]))
				++start;

			if (start >= expr.size())
				break;

			std::size_t end = start;

			while (end < expr.size() && !is_range_separator(expr[end]))
				++end;

			bool valid = false;
			const bool ok = evaluate_range_constraint(version, expr.substr(start, end - start), valid);

			if (!valid)
			{
				state.throw_format(L"Invalid semantic version range expression.");
				return;
			}

			if (!ok)
				matched = false;

			++count;
			start = end;
		}

		if (count == 0)
		{
			state.throw_format(L"Version range expression cannot be empty.");
			return;
		}

		state.set_return_boolean(matched);
	}

	// ---- Comparison operators ----------------------------------------------

	void version_op_eq(FuncCallState& state)
	{
		state.set_return_boolean(compare_instances(state, state.get_argument(0), state.get_argument(1)) == 0);
	}

	void version_op_neq(FuncCallState& state)
	{
		state.set_return_boolean(compare_instances(state, state.get_argument(0), state.get_argument(1)) != 0);
	}

	void version_op_lt(FuncCallState& state)
	{
		state.set_return_boolean(compare_instances(state, state.get_argument(0), state.get_argument(1)) < 0);
	}

	void version_op_lte(FuncCallState& state)
	{
		state.set_return_boolean(compare_instances(state, state.get_argument(0), state.get_argument(1)) <= 0);
	}

	void version_op_gt(FuncCallState& state)
	{
		state.set_return_boolean(compare_instances(state, state.get_argument(0), state.get_argument(1)) > 0);
	}

	void version_op_gte(FuncCallState& state)
	{
		state.set_return_boolean(compare_instances(state, state.get_argument(0), state.get_argument(1)) >= 0);
	}
}

void SymbolTable::resolve_version()
{
	StructSymbol* printable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IPrintable));
	StructSymbol* hashable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IHashable));
	StructSymbol* comparable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IComparable));

	SymbolBuilder<StructSymbol> builder(*this, L"Version", m_rootNamespace);
	StructSymbol* versionType = builder.get();
	versionType->set_accesibility(ACS_PUBLIC);
	versionType->set_linking(LINK_INSTANCE);

	std::array<StructSymbol*, 1> comparableArgs = { versionType };
	GenericTypeSymbol* comparableVersion = find_or_create_generic_type(comparable, comparableArgs);
	NullableTypeSymbol* nullableVersion = find_or_create_nullable_type(versionType);

	builder.implements(printable);
	builder.implements(hashable);
	builder.implements(comparableVersion);

	FieldSymbol* majorField = builder.add_field(L"_major", m_integer, LINK_INSTANCE, ACS_PRIVATE).get();
	FieldSymbol* minorField = builder.add_field(L"_minor", m_integer, LINK_INSTANCE, ACS_PRIVATE).get();
	FieldSymbol* patchField = builder.add_field(L"_patch", m_integer, LINK_INSTANCE, ACS_PRIVATE).get();
	FieldSymbol* prereleaseField = builder.add_field(L"_prerelease", m_string, LINK_INSTANCE, ACS_PRIVATE).get();
	FieldSymbol* buildMetadataField = builder.add_field(L"_buildMetadata", m_string, LINK_INSTANCE, ACS_PRIVATE).get();

	set_standard_type(StandardTypes::Version, versionType);
	set_standard_type(StandardTypes::Version_MajorField, majorField);
	set_standard_type(StandardTypes::Version_MinorField, minorField);
	set_standard_type(StandardTypes::Version_PatchField, patchField);
	set_standard_type(StandardTypes::Version_PrereleaseField, prereleaseField);
	set_standard_type(StandardTypes::Version_BuildMetadataField, buildMetadataField);

	// Constructors
	builder.add_constructor(ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_ctor_default);

	builder.add_constructor(ACS_PUBLIC)
		.add_parameter(L"major", m_integer, ESC_BORROW)
		.add_parameter(L"minor", m_integer, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_ctor_major_minor);

	builder.add_constructor(ACS_PUBLIC)
		.add_parameter(L"major", m_integer, ESC_BORROW)
		.add_parameter(L"minor", m_integer, ESC_BORROW)
		.add_parameter(L"patch", m_integer, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_ctor_major_minor_patch);

	builder.add_constructor(ACS_PUBLIC)
		.add_parameter(L"major", m_integer, ESC_BORROW)
		.add_parameter(L"minor", m_integer, ESC_BORROW)
		.add_parameter(L"patch", m_integer, ESC_BORROW)
		.add_parameter(L"prerelease", m_string, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_ctor_prerelease);

	builder.add_constructor(ACS_PUBLIC)
		.add_parameter(L"major", m_integer, ESC_BORROW)
		.add_parameter(L"minor", m_integer, ESC_BORROW)
		.add_parameter(L"patch", m_integer, ESC_BORROW)
		.add_parameter(L"prerelease", m_string, ESC_BORROW)
		.add_parameter(L"buildMetadata", m_string, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_ctor_full);

	builder.add_constructor(ACS_PUBLIC)
		.add_parameter(L"version", m_string, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_ctor_string);

	// Properties
	builder.add_property(L"major", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&version_get_major);

	builder.add_property(L"minor", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&version_get_minor);

	builder.add_property(L"patch", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&version_get_patch);

	builder.add_property(L"prerelease", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&version_get_prerelease);

	builder.add_property(L"buildMetadata", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&version_get_build_metadata);

	builder.add_property(L"isPrerelease", m_boolean, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&version_get_is_prerelease);

	// Static parsing methods
	builder.add_method(L"parse", versionType, LINK_STATIC, ACS_PUBLIC)
		.add_parameter(L"input", m_string, ESC_BORROW)
		.set_callback(&version_parse);

	builder.add_method(L"try_parse", nullableVersion, LINK_STATIC, ACS_PUBLIC)
		.add_parameter(L"input", m_string, ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&version_try_parse);

	// Instance methods
	builder.add_method(L"to_string", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&version_to_string);

	builder.add_method(L"to_string", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"fieldCount", m_integer, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_to_string_fields);

	builder.add_method(L"compare_to", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"other", versionType, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&version_compare_to);

	builder.add_method(L"get_hash_code", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&version_get_hash_code);

	builder.add_method(L"equals_exact", m_boolean, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"other", versionType, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&version_equals_exact);

	builder.add_method(L"clone", versionType, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&version_clone);

	builder.add_method(L"next_major", versionType, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_next_major);

	builder.add_method(L"next_minor", versionType, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_next_minor);

	builder.add_method(L"next_patch", versionType, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_next_patch);

	builder.add_method(L"with_prerelease", versionType, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"prerelease", m_string, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_with_prerelease);

	builder.add_method(L"with_build_metadata", versionType, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"buildMetadata", m_string, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_with_build_metadata);

	builder.add_method(L"satisfies", m_boolean, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"expression", m_string, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&version_satisfies);

	// Comparison operators
	auto add_comparison_op = [&](TokenType token, FuncHandler callback)
	{
		builder.add_operator(token, m_boolean, LINK_STATIC, ACS_PUBLIC)
			.add_parameter(L"left", versionType, ESC_BORROW)
			.add_parameter(L"right", versionType, ESC_BORROW)
			.promise_pure_function(true)
			.set_callback(callback);
	};

	add_comparison_op(TokenType::EqualsOperator, &version_op_eq);
	add_comparison_op(TokenType::NotEqualsOperator, &version_op_neq);
	add_comparison_op(TokenType::LessOperator, &version_op_lt);
	add_comparison_op(TokenType::LessOrEqualsOperator, &version_op_lte);
	add_comparison_op(TokenType::GreaterOperator, &version_op_gt);
	add_comparison_op(TokenType::GreaterOrEqualsOperator, &version_op_gte);
}
