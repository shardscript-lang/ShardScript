#include "CompletionContext.hpp"

#include <algorithm>
#include <cctype>

namespace shard::interpreter
{
	namespace
	{
		bool is_horizontal_space(char ch)
		{
			return ch == ' ' || ch == '\t';
		}

		std::size_t skip_horizontal_space_back(std::string_view text, std::size_t pos)
		{
			while (pos > 0 && is_horizontal_space(text[pos - 1]))
				--pos;

			return pos;
		}

		bool match_bracket_back(std::string_view text, std::size_t closePos, char openChar, char closeChar, std::size_t& outOpenPos)
		{
			if (closePos >= text.size() || text[closePos] != closeChar)
				return false;

			int depth = 0;
			bool inString = false;
			bool inChar = false;

			for (std::size_t i = closePos + 1; i > 0; --i)
			{
				const std::size_t idx = i - 1;
				const char ch = text[idx];

				if (inString)
				{
					if (ch == '"' && (idx == 0 || text[idx - 1] != '\\'))
						inString = false;

					continue;
				}

				if (inChar)
				{
					if (ch == '\'' && (idx == 0 || text[idx - 1] != '\\'))
						inChar = false;

					continue;
				}

				if (ch == '"')
				{
					inString = true;
					continue;
				}

				if (ch == '\'')
				{
					inChar = true;
					continue;
				}

				if (ch == closeChar)
				{
					++depth;
				}
				else if (ch == openChar)
				{
					--depth;
					if (depth == 0)
					{
						outOpenPos = idx;
						return true;
					}
				}
			}

			return false;
		}

		bool is_using_statement_context(std::string_view text, std::size_t pos)
		{
			std::size_t lineStart = pos;
			while (lineStart > 0 && text[lineStart - 1] != '\n' && text[lineStart - 1] != ';')
				--lineStart;

			while (lineStart < pos && is_horizontal_space(text[lineStart]))
				++lineStart;

			constexpr std::string_view usingKw = "using";
			if (pos - lineStart < usingKw.size())
				return false;

			if (text.compare(lineStart, usingKw.size(), usingKw) != 0)
				return false;

			std::size_t afterUsing = lineStart + usingKw.size();
			if (afterUsing == pos || !is_horizontal_space(text[afterUsing]))
				return false;

			while (afterUsing < pos && is_horizontal_space(text[afterUsing]))
				++afterUsing;

			return afterUsing == pos;
		}

		bool parse_qualifier_chain_back(std::string_view text, std::size_t endPos, std::vector<std::string>& outSegments, std::size_t& outStart)
		{
			outSegments.clear();
			std::size_t cursor = endPos;

			while (true)
			{
				cursor = skip_horizontal_space_back(text, cursor);
				const std::size_t segEnd = cursor;
				while (cursor > 0 && is_identifier_char(text[cursor - 1]))
					--cursor;

				if (cursor == segEnd)
					return false;

				outSegments.emplace_back(text.substr(cursor, segEnd - cursor));
				outStart = cursor;

				const std::size_t beforeSeg = skip_horizontal_space_back(text, cursor);
				if (beforeSeg >= 2 && text[beforeSeg - 1] == ':' && text[beforeSeg - 2] == ':')
				{
					cursor = beforeSeg - 2;
					continue;
				}

				break;
			}

			std::reverse(outSegments.begin(), outSegments.end());
			return !outSegments.empty();
		}

		bool parse_access_chain_back(std::string_view text, std::size_t dotPos, std::vector<AccessStep>& outSteps)
		{
			outSteps.clear();
			std::size_t cursor = dotPos;

			while (true)
			{
				cursor = skip_horizontal_space_back(text, cursor);
				if (cursor == 0)
					return false;

				AccessStep step;

				while (cursor > 0 && (text[cursor - 1] == ')' || text[cursor - 1] == ']'))
				{
					const char closeChar = text[cursor - 1];
					const char openChar = closeChar == ')' ? '(' : '[';
					std::size_t openPos = 0;
					if (!match_bracket_back(text, cursor - 1, openChar, closeChar, openPos))
						return false;

					if (closeChar == ')')
						step.isCall = true;
					else
						step.isIndex = true;

					cursor = skip_horizontal_space_back(text, openPos);

					if (closeChar == ']' && (cursor == 0 || (!is_identifier_char(text[cursor - 1]) && text[cursor - 1] != ')' && text[cursor - 1] != ']')))
					{
						step.isArrayLiteral = true;
						step.isIndex = false;
						outSteps.push_back(std::move(step));
						std::reverse(outSteps.begin(), outSteps.end());
						return true;
					}
				}

				if (cursor == 0)
					return false;

				if (text[cursor - 1] == '"')
				{
					step.isStringLiteral = true;
					outSteps.push_back(std::move(step));
					std::reverse(outSteps.begin(), outSteps.end());
					return true;
				}

				const std::size_t nameEnd = cursor;
				while (cursor > 0 && is_identifier_char(text[cursor - 1]))
					--cursor;

				if (cursor == nameEnd)
					return false;

				const unsigned char firstChar = static_cast<unsigned char>(text[cursor]);
				if (std::isdigit(firstChar) != 0)
					return false;

				step.name.assign(text.substr(cursor, nameEnd - cursor));

				const std::size_t beforeName = skip_horizontal_space_back(text, cursor);
				if (beforeName >= 2 && text[beforeName - 1] == ':' && text[beforeName - 2] == ':')
				{
					std::size_t qualStart = 0;
					if (!parse_qualifier_chain_back(text, beforeName - 2, step.qualifier, qualStart))
						return false;

					outSteps.push_back(std::move(step));
					break;
				}

				if (beforeName >= 1 && text[beforeName - 1] == '.' && (beforeName < 2 || text[beforeName - 2] != '.'))
				{
					outSteps.push_back(std::move(step));
					cursor = beforeName - 1;
					continue;
				}

				outSteps.push_back(std::move(step));
				break;
			}

			std::reverse(outSteps.begin(), outSteps.end());
			return !outSteps.empty();
		}
	}

	bool is_identifier_char(char ch)
	{
		const unsigned char uch = static_cast<unsigned char>(ch);
		return std::isalnum(uch) != 0 || ch == '_' || uch >= 0x80;
	}

	bool is_completable_symbol_name(std::wstring_view name)
	{
		if (name.empty())
			return false;

		if (name[0] == L'<')
			return false;

		if (name.starts_with(L"__Interactive"))
			return false;

		return true;
	}

	bool is_type_start_token(TokenType type)
	{
		switch (type)
		{
			case TokenType::Identifier:
			case TokenType::VoidKeyword:
			case TokenType::IntegerKeyword:
			case TokenType::FloatKeyword:
			case TokenType::ByteKeyword:
			case TokenType::NativeIntegerKeyword:
			case TokenType::CharKeyword:
			case TokenType::StringKeyword:
			case TokenType::BooleanKeyword:
			case TokenType::ShortKeyword:
			case TokenType::VarKeyword:
				return true;

			default:
				return false;
		}
	}

	CompletionQuery parse_completion_query(std::string_view editBuffer, std::size_t pos)
	{
		if (pos > editBuffer.size())
			pos = editBuffer.size();

		std::size_t start = pos;
		while (start > 0 && is_identifier_char(editBuffer[start - 1]))
			--start;

		CompletionQuery query;
		query.replaceStart = start;
		query.prefix = editBuffer.substr(start, pos - start);

		const std::size_t prevEnd = skip_horizontal_space_back(editBuffer, start);

		if (prevEnd >= 2 && editBuffer[prevEnd - 1] == ':' && editBuffer[prevEnd - 2] == ':')
		{
			std::size_t chainStart = 0;
			if (parse_qualifier_chain_back(editBuffer, prevEnd - 2, query.namespaceQualifier, chainStart))
			{
				query.kind = CompletionQueryKind::NamespaceQualified;
				query.inUsingStatement = is_using_statement_context(editBuffer, chainStart);
			}

			return query;
		}

		if (prevEnd >= 1 && editBuffer[prevEnd - 1] == '.' && (prevEnd < 2 || editBuffer[prevEnd - 2] != '.'))
		{
			if (parse_access_chain_back(editBuffer, prevEnd - 1, query.accessSteps))
				query.kind = CompletionQueryKind::MemberAccess;

			return query;
		}

		if (is_using_statement_context(editBuffer, start))
		{
			query.kind = CompletionQueryKind::UsingDirective;
			return query;
		}

		if (!query.prefix.empty())
			query.kind = CompletionQueryKind::Unqualified;

		return query;
	}
}
