#pragma once
#include <shard/Definitions.hpp>

#include <gmt/Containers.hpp>

#include <cstdint>
#include <optional>

namespace shard::semver
{
	/// <summary>
	/// A semantic version Major.Minor.Patch with an optional prerelease string.
	/// Build metadata is accepted during parsing and ignored in comparisons.
	/// </summary>
	struct SemanticVersion
	{
		std::int32_t major = 0;
		std::int32_t minor = 0;
		std::int32_t patch = 0;
		gmt::wstring prerelease;

		bool operator==(const SemanticVersion& other) const;
		bool operator!=(const SemanticVersion& other) const;
		bool operator<(const SemanticVersion& other) const;
		bool operator>(const SemanticVersion& other) const;
		bool operator<=(const SemanticVersion& other) const;
		bool operator>=(const SemanticVersion& other) const;
	};

	/// <summary>
	/// Parses a semantic version string such as "1.2.3", "1.2.3-alpha.1", or "1.2.3+build".
	/// </summary>
	SHARD_API std::optional<SemanticVersion> parse_version(const gmt::wstring& text);

	/// <summary>
	/// A version range expression such as "1.2.3", "^1.2.3", ">=1.0.0 <2.0.0", or "^0.6.0 || ^0.7.0".
	/// </summary>
	class SHARD_API VersionExpression final
	{
	public:
		struct Constraint
		{
			enum class Operator
			{
				Equal,
				Greater,
				GreaterOrEqual,
				Less,
				LessOrEqual,
				Compatible,
				Approximately
			};

			Operator op = Operator::Equal;
			SemanticVersion version;
		};

	private:
		gmt::vector<gmt::vector<Constraint>> m_groups;

		VersionExpression() = default;

	public:
		static std::optional<VersionExpression> parse(const gmt::wstring& text);
		bool satisfies(const SemanticVersion& version) const;
	};
}
