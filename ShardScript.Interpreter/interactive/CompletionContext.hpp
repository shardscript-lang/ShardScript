#pragma once

#include <ShardScript.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace shard::interpreter
{
	// ---- types ----

	enum class CompletionQueryKind
	{
		None,
		UsingDirective,
		NamespaceQualified,
		MemberAccess,
		Unqualified
	};

	struct AccessStep
	{
		std::vector<std::string> qualifier;
		std::string name;
		bool isCall = false;
		bool isIndex = false;
		bool isStringLiteral = false;
		bool isArrayLiteral = false;
	};

	struct CompletionQuery
	{
		CompletionQueryKind kind = CompletionQueryKind::None;
		std::size_t replaceStart = 0;
		std::string_view prefix;
		bool inUsingStatement = false;
		std::vector<std::string> namespaceQualifier;
		std::vector<AccessStep> accessSteps;
	};

	// ---- helpers ----

	bool is_identifier_char(char ch);
	bool is_completable_symbol_name(std::wstring_view name);
	bool is_type_start_token(TokenType type);

	/// <summary>
	/// Classifies the edit buffer at the cursor position into a structured completion query.
	/// </summary>
	CompletionQuery parse_completion_query(std::string_view editBuffer, std::size_t pos);
}
