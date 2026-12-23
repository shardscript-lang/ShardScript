#pragma once

#include <ShardScript.hpp>

#include "../utilities/console.hpp"

#include <string_view>

namespace shard::interpreter
{
	// ---- classification ----

	bool is_statement_keyword(TokenType type);
	bool is_type_declaration_keyword(TokenType type);
	bool is_supported_member(SyntaxKind kind);

	// ---- completeness checks ----

	bool is_statement_complete(LexicalBuffer& reader);
	bool is_expression_complete(LexicalBuffer& reader);
	bool is_input_complete(std::wstring_view input);

	// ---- prompt reading ----

	ReadLineStatus read_prompt_line(const char* prompt, gmt::wstring& outLine);
	bool read_multiline_input(LexicalBuffer& reader, bool isExpression, gmt::wstring& fullInput);
}
