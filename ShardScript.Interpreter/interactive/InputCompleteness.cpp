#include "InputCompleteness.hpp"

#include <string>

namespace shard::interpreter
{
	bool is_statement_keyword(TokenType type)
	{
		return is_look_keyword(type) || is_conditional_keyword(type) || is_functional_keyword(type);
	}

	bool is_type_declaration_keyword(TokenType type)
	{
		switch (type)
		{
			case TokenType::StructKeyword:
			case TokenType::InterfaceKeyword:
			case TokenType::EnumKeyword:
			case TokenType::DelegateKeyword:
				return true;

			default:
				return false;
		}
	}

	bool is_supported_member(SyntaxKind kind)
	{
		switch (kind)
		{
			case SyntaxKind::FunctionDeclaration:
			case SyntaxKind::StructDeclaration:
			case SyntaxKind::InterfaceDeclaration:
			case SyntaxKind::EnumDeclaration:
			case SyntaxKind::DelegateDeclaration:
				return true;

			default:
				return false;
		}
	}

	bool is_statement_complete(LexicalBuffer& reader)
	{
		if (!reader.can_consume())
			return true;

		const int lastIndex = static_cast<int>(reader.size()) - 1;
		int braceCount = 0;
		int parenCount = 0;
		int bracketCount = 0;
		bool needsBlockTerminator = false;
		bool hasThen = false;

		switch (reader.first().get_type())
		{
			case TokenType::ForKeyword:
			case TokenType::WhileKeyword:
			case TokenType::UntilKeyword:
			case TokenType::IfKeyword:
			case TokenType::UnlessKeyword:
			case TokenType::TryKeyword:
			case TokenType::FunctionKeyword:
			case TokenType::StructKeyword:
			case TokenType::InterfaceKeyword:
			case TokenType::EnumKeyword:
				needsBlockTerminator = true;
				break;

			default:
				break;
		}

		reader.set_index(0);
		while (reader.can_consume())
		{
			switch (reader.current().get_type())
			{
				case TokenType::OpenBrace:
					++braceCount;
					break;

				case TokenType::CloseBrace:
					--braceCount;
					break;

				case TokenType::OpenCurl:
					++parenCount;
					break;

				case TokenType::CloseCurl:
					--parenCount;
					break;

				case TokenType::OpenSquare:
					++bracketCount;
					break;

				case TokenType::CloseSquare:
					--bracketCount;
					break;

				case TokenType::ThenKeyword:
					hasThen = true;
					break;

				default:
					break;
			}

			reader.consume();
		}

		reader.set_index(0);

		// syntax errors with excess closing delimiters should submit right away
		if (braceCount < 0 || parenCount < 0 || bracketCount < 0)
			return true;

		if (braceCount > 0 || parenCount > 0 || bracketCount > 0)
			return false;

		// inline if-expressions ('if cond then a else b') do not expect a brace block
		if (reader.first().get_type() == TokenType::IfKeyword && hasThen)
			return true;

		// an Allman-style block header ('func int f(x: int)' or 'for i in 0..3') has balanced
		// delimiters on line 1, so wait for '{ ... }' or ';' before submitting
		if (needsBlockTerminator)
		{
			const TokenType lastType = reader.at(lastIndex).get_type();
			return lastType == TokenType::CloseBrace || lastType == TokenType::Semicolon;
		}

		return true;
	}

	bool is_expression_complete(LexicalBuffer& reader)
	{
		if (!reader.can_consume())
			return true;

		int braceCount = 0;
		int parenCount = 0;
		int bracketCount = 0;

		reader.set_index(0);
		while (reader.can_consume())
		{
			switch (reader.current().get_type())
			{
				case TokenType::OpenBrace:
					++braceCount;
					break;

				case TokenType::CloseBrace:
					--braceCount;
					break;

				case TokenType::OpenCurl:
					++parenCount;
					break;

				case TokenType::CloseCurl:
					--parenCount;
					break;

				case TokenType::OpenSquare:
					++bracketCount;
					break;

				case TokenType::CloseSquare:
					--bracketCount;
					break;

				default:
					break;
			}

			reader.consume();
		}

		reader.set_index(0);

		if (braceCount < 0 || parenCount < 0 || bracketCount < 0)
			return true;

		return braceCount == 0 && parenCount == 0 && bracketCount == 0;
	}

	bool is_input_complete(std::wstring_view input)
	{
		gmt::wstring copy(input);
		StringStreamReader streamReader(L"Interactive console", copy);
		LexicalAnalyzer analyzer(streamReader);
		LexicalBuffer buffer = LexicalBuffer::from(analyzer);

		if (!buffer.can_consume())
			return true;

		const SyntaxToken first = buffer.first();
		const TokenType firstType = first.get_type();
		if (firstType == TokenType::Semicolon || firstType == TokenType::UsingKeyword)
			return true;

		if (buffer.size() == 1 && (first.get_lexeme() == L"exit" || first.get_lexeme() == L"quit"))
			return true;

		const SyntaxToken second = buffer.size() > 1 ? buffer.at(1) : SyntaxToken();
		bool memberDeclaration = is_member_declaration(firstType, second.get_type());
		if (firstType == TokenType::Identifier && second.get_type() == TokenType::Colon)
			memberDeclaration = false;

		if (memberDeclaration || is_statement_keyword(firstType) || buffer.last().get_type() == TokenType::Semicolon)
			return is_statement_complete(buffer);

		return is_expression_complete(buffer);
	}

	ReadLineStatus read_prompt_line(const char* prompt, gmt::wstring& outLine)
	{
		std::string utf8Line;
		const ReadLineStatus status = read_console_line(prompt, utf8Line);
		if (status != ReadLineStatus::Line)
			return status;

		outLine = gmt::utf8_to_wide(utf8Line);
		return status;
	}

	bool read_multiline_input(LexicalBuffer& reader, bool isExpression, gmt::wstring& fullInput)
	{
		auto complete = [&reader, isExpression]() -> bool
		{
			return isExpression ? is_expression_complete(reader) : is_statement_complete(reader);
		};

		if (complete())
			return true;

		constexpr int maxLines = 100;
		for (int lineCount = 0; lineCount < maxLines && !complete(); ++lineCount)
		{
			gmt::wstring line;
			if (read_prompt_line("... ", line) != ReadLineStatus::Line)
				return false;

			fullInput.push_back(L'\n');
			fullInput.append(line);

			StringStreamReader streamReader(L"Interactive console", line);
			LexicalAnalyzer analyzer(streamReader);
			reader.populate_from(analyzer);
		}

		return true;
	}
}
