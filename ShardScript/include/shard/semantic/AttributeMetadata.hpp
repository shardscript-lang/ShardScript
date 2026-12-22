#pragma once
#include <shard/Definitions.hpp>

#include <gmt/Interner.hpp>

#include <span>
#include <string_view>

namespace shard
{
	/// <summary>
	/// Metadata attached to a declared member via <c>[Name]</c> or <c>[Name("arg1", "arg2")]</c>.
	/// </summary>
	/// <remarks>
	/// Attributes are an analysis-side utility to annotate AST members with additional metadata
	/// that the compiler and/or native libraries can use to modify behavior or introspect them
	/// at pre-compile time; mainly benefiting framework-like and AOP-style coding libraries.
	/// </remarks>
	struct SHARD_API AttributeMetadata
	{
		gmt::StringReference name;
		std::span<const gmt::StringReference> arguments;

		std::wstring_view get_name() const
		{
			return gmt::resolve(name);
		}
	};
}
