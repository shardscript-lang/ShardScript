#include <shard/parsing/SemanticVersion.hpp>

#include <gmt/Containers.hpp>

#include <cstdint>
#include <cwctype>
#include <limits>
#include <string_view>

using namespace shard::semver;

namespace
{
	bool is_space(wchar_t chr)
	{
		return std::iswspace(static_cast<wint_t>(chr)) != 0;
	}

	bool is_ascii_digit(wchar_t chr)
	{
		return chr >= L'0' && chr <= L'9';
	}

	bool is_operator_prefix(wchar_t chr)
	{
		switch (chr)
		{
			case L'>':
			case L'<':
			case L'=':
			case L'^':
			case L'~':
				return true;

			default:
				return false;
		}
	}

	bool is_relational_prefix(wchar_t chr)
	{
		return chr == L'>' || chr == L'<';
	}

	bool is_delimiter(wchar_t chr)
	{
		return is_space(chr) || chr == L',';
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

	gmt::wstring trim(const gmt::wstring& text)
	{
		std::size_t start = 0;
		while (start < text.size() && is_space(text[start]))
			++start;

		std::size_t end = text.size();
		while (end > start && is_space(text[end - 1]))
			--end;

		return text.substr(start, end - start);
	}

	std::optional<std::int32_t> parse_int(const gmt::wstring& text, std::size_t& pos)
	{
		if (pos >= text.size() || !is_ascii_digit(text[pos]))
			return std::nullopt;

		std::int32_t value = 0;
		constexpr std::int32_t maxVal = std::numeric_limits<std::int32_t>::max();

		while (pos < text.size() && is_ascii_digit(text[pos]))
		{
			const std::int32_t digit = static_cast<std::int32_t>(text[pos] - L'0');
			if (value > (maxVal - digit) / 10)
				return std::nullopt;

			value = value * 10 + digit;
			++pos;
		}

		return value;
	}

	std::int32_t compare_prerelease(std::wstring_view left, std::wstring_view right)
	{
		if (left.empty() && right.empty())
			return 0;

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

			const std::wstring_view idL = dotL == std::wstring_view::npos
				? left.substr(posL)
				: left.substr(posL, dotL - posL);

			const std::wstring_view idR = dotR == std::wstring_view::npos
				? right.substr(posR)
				: right.substr(posR, dotR - posR);

			if (idL != idR)
			{
				const bool numL = is_all_digits(idL);
				const bool numR = is_all_digits(idR);

				if (numL && numR)
				{
					if (idL.size() != idR.size())
						return idL.size() < idR.size() ? -1 : 1;

					return idL < idR ? -1 : 1;
				}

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

	std::optional<VersionExpression::Constraint> parse_constraint(gmt::wstring text)
	{
		text = trim(text);
		if (text.empty())
			return std::nullopt;

		VersionExpression::Constraint constraint;
		std::size_t pos = 0;

		if (text[pos] == L'^')
		{
			constraint.op = VersionExpression::Constraint::Operator::Compatible;
			++pos;
		}
		else if (text[pos] == L'~')
		{
			constraint.op = VersionExpression::Constraint::Operator::Approximately;
			++pos;
		}
		else if (text[pos] == L'>')
		{
			++pos;

			if (pos < text.size() && text[pos] == L'=')
			{
				constraint.op = VersionExpression::Constraint::Operator::GreaterOrEqual;
				++pos;
			}
			else
			{
				constraint.op = VersionExpression::Constraint::Operator::Greater;
			}
		}
		else if (text[pos] == L'<')
		{
			++pos;

			if (pos < text.size() && text[pos] == L'=')
			{
				constraint.op = VersionExpression::Constraint::Operator::LessOrEqual;
				++pos;
			}
			else
			{
				constraint.op = VersionExpression::Constraint::Operator::Less;
			}
		}
		else if (text[pos] == L'=')
		{
			++pos;
		}

		std::optional<SemanticVersion> version = parse_version(text.substr(pos));
		if (!version.has_value())
			return std::nullopt;

		constraint.version = version.value();
		return constraint;
	}

	bool parse_and_group(const gmt::wstring& groupText, gmt::vector<VersionExpression::Constraint>& outConstraints)
	{
		std::size_t start = 0;

		while (start < groupText.size())
		{
			while (start < groupText.size() && is_delimiter(groupText[start]))
				++start;

			if (start >= groupText.size())
				break;

			std::size_t end = start;
			if (is_operator_prefix(groupText[end]))
			{
				++end;

				const bool hasEqSuffix = end < groupText.size() && groupText[end] == L'=';
				if (hasEqSuffix && is_relational_prefix(groupText[start]))
					++end;

				while (end < groupText.size() && is_space(groupText[end]))
					++end;
			}

			while (end < groupText.size() && !is_delimiter(groupText[end]))
				++end;

			std::optional<VersionExpression::Constraint> constraint = parse_constraint(groupText.substr(start, end - start));
			if (!constraint.has_value())
				return false;

			outConstraints.push_back(constraint.value());
			start = end;
		}

		return !outConstraints.empty();
	}

	bool satisfies_constraint(const SemanticVersion& version, const VersionExpression::Constraint& constraint)
	{
		switch (constraint.op)
		{
			case VersionExpression::Constraint::Operator::Equal:
				return version == constraint.version;

			case VersionExpression::Constraint::Operator::Greater:
				return version > constraint.version;

			case VersionExpression::Constraint::Operator::GreaterOrEqual:
				return version >= constraint.version;

			case VersionExpression::Constraint::Operator::Less:
				return version < constraint.version;

			case VersionExpression::Constraint::Operator::LessOrEqual:
				return version <= constraint.version;

			case VersionExpression::Constraint::Operator::Compatible:
			{
				if (version < constraint.version)
					return false;

				SemanticVersion upper = constraint.version;
				upper.prerelease = L"0";

				if (constraint.version.major > 0)
				{
					upper.minor = 0;
					upper.patch = 0;
					++upper.major;
				}
				else if (constraint.version.minor > 0)
				{
					upper.patch = 0;
					++upper.minor;
				}
				else
				{
					++upper.patch;
				}

				return version < upper;
			}

			case VersionExpression::Constraint::Operator::Approximately:
			{
				if (version < constraint.version)
					return false;

				SemanticVersion upper = constraint.version;
				upper.patch = 0;
				upper.prerelease = L"0";
				++upper.minor;

				return version < upper;
			}
		}

		return false;
	}
}

bool SemanticVersion::operator==(const SemanticVersion& other) const
{
	if (major != other.major || minor != other.minor)
		return false;

	if (patch != other.patch)
		return false;

	const std::wstring_view leftPre(prerelease.data(), prerelease.size());
	const std::wstring_view rightPre(other.prerelease.data(), other.prerelease.size());
	return compare_prerelease(leftPre, rightPre) == 0;
}

bool SemanticVersion::operator!=(const SemanticVersion& other) const
{
	return !(*this == other);
}

bool SemanticVersion::operator<(const SemanticVersion& other) const
{
	if (major != other.major)
		return major < other.major;

	if (minor != other.minor)
		return minor < other.minor;

	if (patch != other.patch)
		return patch < other.patch;

	const std::wstring_view leftPre(prerelease.data(), prerelease.size());
	const std::wstring_view rightPre(other.prerelease.data(), other.prerelease.size());
	return compare_prerelease(leftPre, rightPre) < 0;
}

bool SemanticVersion::operator>(const SemanticVersion& other) const
{
	return other < *this;
}

bool SemanticVersion::operator<=(const SemanticVersion& other) const
{
	return !(other < *this);
}

bool SemanticVersion::operator>=(const SemanticVersion& other) const
{
	return !(*this < other);
}

std::optional<SemanticVersion> shard::semver::parse_version(const gmt::wstring& text)
{
	const gmt::wstring input = trim(text);
	if (input.empty())
		return std::nullopt;

	std::size_t pos = 0;

	const std::optional<std::int32_t> major = parse_int(input, pos);
	if (!major.has_value() || pos >= input.size())
		return std::nullopt;

	if (input[pos] != L'.')
		return std::nullopt;

	++pos;

	const std::optional<std::int32_t> minor = parse_int(input, pos);
	if (!minor.has_value())
		return std::nullopt;

	SemanticVersion version;
	version.major = major.value();
	version.minor = minor.value();

	if (pos == input.size())
	{
		version.patch = 0;
		return version;
	}

	if (input[pos] != L'.')
		return std::nullopt;

	++pos;

	const std::optional<std::int32_t> patch = parse_int(input, pos);
	if (!patch.has_value())
		return std::nullopt;

	version.patch = patch.value();

	if (pos < input.size() && input[pos] == L'-')
	{
		++pos;

		const std::size_t plusPos = input.find(L'+', pos);
		gmt::wstring pre = plusPos == std::wstring_view::npos
			? input.substr(pos)
			: input.substr(pos, plusPos - pos);

		if (pre.empty())
			return std::nullopt;

		version.prerelease = std::move(pre);
		pos = plusPos == std::wstring_view::npos ? input.size() : plusPos;
	}

	if (pos < input.size() && input[pos] == L'+')
	{
		++pos;

		if (pos >= input.size())
			return std::nullopt;

		pos = input.size();
	}

	if (pos != input.size())
		return std::nullopt;

	return version;
}

std::optional<VersionExpression> VersionExpression::parse(const gmt::wstring& text)
{
	VersionExpression expression;
	std::size_t pos = 0;

	while (true)
	{
		const std::size_t orPos = text.find(L"||", pos);
		const gmt::wstring part = orPos == std::wstring_view::npos
			? text.substr(pos)
			: text.substr(pos, orPos - pos);

		gmt::vector<Constraint> group;
		if (!parse_and_group(part, group))
			return std::nullopt;

		expression.m_groups.push_back(std::move(group));

		if (orPos == std::wstring_view::npos)
			break;

		pos = orPos + 2;
	}

	if (expression.m_groups.empty())
		return std::nullopt;

	return expression;
}

bool VersionExpression::satisfies(const SemanticVersion& version) const
{
	for (const gmt::vector<Constraint>& group : m_groups)
	{
		bool groupOk = true;

		for (const Constraint& constraint : group)
		{
			if (!satisfies_constraint(version, constraint))
			{
				groupOk = false;
				break;
			}
		}

		if (groupOk)
			return true;
	}

	return false;
}
