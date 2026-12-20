#include <shard/semantic/ExpressionBinder.hpp>

#include <shard/lexical/SyntaxFacts.hpp>
#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/nodes/ExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/CollectionExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/DefaultExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/NullExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/LiteralExpressionsSyntax.hpp>
#include <shard/parsing/nodes/expressions/RangeExpressionSyntax.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/LeftDenotationSymbol.hpp>
#include <shard/semantic/symbols/LiteralSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

#include <gmt/Concat.hpp>
#include <gmt/Containers.hpp>
#include <gmt/InlineVector.hpp>

#include <cerrno>
#include <charconv>
#include <clocale>
#include <cstdlib>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <Windows.h>
#endif

using namespace shard;

namespace
{
	struct NumericParseResult
	{
		bool success = false;
		gmt::wstring error;
	};

	bool is_valid_integer_digit(wchar_t symbol, int base)
	{
		if (symbol >= L'0' && symbol <= L'1')
			return base >= 2;

		if (symbol >= L'2' && symbol <= L'9')
			return base >= 10;

		if ((symbol >= L'a' && symbol <= L'f') || (symbol >= L'A' && symbol <= L'F'))
			return base >= 16;

		return false;
	}

	bool try_parse_base_prefix(std::wstring_view word, int& base, std::size_t& prefixLength)
	{
		base = 10;
		prefixLength = 0;

		if (word.size() < 2 || word[0] != L'0')
			return false;

		switch (word[1])
		{
			case L'x': case L'X': base = 16; prefixLength = 2; return true;
			case L'd': case L'D': base = 10; prefixLength = 2; return true;
			case L'b': case L'B': base = 2; prefixLength = 2; return true;
			default: return false;
		}
	}

	bool try_parse_volume_suffix(std::wstring_view word, std::uint64_t& multiplier, std::size_t& suffixLength)
	{
		multiplier = 1;
		suffixLength = 0;

		if (word.size() < 2)
			return false;

		wchar_t first = word[word.size() - 2];
		wchar_t second = word[word.size() - 1];

		if (second != L'B' && second != L'b')
			return false;

		switch (first)
		{
			case L'k': case L'K': multiplier = 1ULL << 10; break;
			case L'm': case L'M': multiplier = 1ULL << 20; break;
			case L'g': case L'G': multiplier = 1ULL << 30; break;
			case L't': case L'T': multiplier = 1ULL << 40; break;
			case L'p': case L'P': multiplier = 1ULL << 50; break;
			default: return false;
		}

		suffixLength = 2;
		return true;
	}

	double wstod_independent(std::wstring_view str, std::size_t* pos = nullptr)
	{
		if (str.empty())
			throw std::invalid_argument("wstod_independent: empty string");

		// Numeric literals are ASCII. Parsing through std::from_chars keeps the
		// decimal separator fixed at '.' no matter what LC_NUMERIC the host set.
		std::string narrow;
		narrow.reserve(str.size());
		for (wchar_t symbol : str)
			narrow.push_back(static_cast<char>(symbol));

		double value = 0.0;
		const std::from_chars_result parsed = std::from_chars(narrow.data(), narrow.data() + narrow.size(), value);

		if (parsed.ec == std::errc::result_out_of_range)
			throw std::out_of_range("wstod_independent: argument out of range");

		if (parsed.ec != std::errc() || parsed.ptr == narrow.data())
			throw std::invalid_argument("wstod_independent: no conversion could be performed");

		if (pos)
			*pos = static_cast<std::size_t>(parsed.ptr - narrow.data());

		return value;
	}

	NumericParseResult parse_integer_literal(std::wstring_view word, std::int64_t& outValue)
	{
		int base;
		std::size_t prefixLength;
		try_parse_base_prefix(word, base, prefixLength);

		std::size_t numLength = word.size() - prefixLength;
		std::uint64_t multiplier = 1;
		std::size_t suffixLength = 0;

		if (try_parse_volume_suffix(word.substr(prefixLength), multiplier, suffixLength))
			numLength -= suffixLength;

		std::wstring_view numPart = word.substr(prefixLength, numLength);

		for (wchar_t symbol : numPart)
		{
			if (!is_valid_integer_digit(symbol, base))
				return { false, L"Invalid characters in number" };
		}

		gmt::wstring terminated(numPart);
		try
		{
			std::size_t pos = 0;
			long long raw = std::stoll(std::wstring(terminated.data(), terminated.size()), &pos, base);

			if (pos != terminated.size())
				return { false, L"Invalid number format" };

			if (multiplier > 1)
			{
				if (raw > (std::numeric_limits<std::int64_t>::max)() / static_cast<long long>(multiplier))
					return { false, gmt::wconcat(L"Integer literal '", word, L"' overflows 64-bit signed integer") };

				raw *= static_cast<long long>(multiplier);
			}

			outValue = static_cast<std::int64_t>(raw);
			return { true, L"" };
		}
		catch (const std::out_of_range&)
		{
			return { false, L"Number out of range" };
		}
		catch (const std::exception&)
		{
			return { false, L"Invalid number format" };
		}
	}

	NumericParseResult parse_float_literal(std::wstring_view word, double& outValue)
	{
		int base;
		std::size_t prefixLength;
		if (try_parse_base_prefix(word, base, prefixLength))
			return { false, L"Floating point number cannot have base prefix" };

		std::uint64_t multiplier;
		std::size_t suffixLength;
		if (try_parse_volume_suffix(word, multiplier, suffixLength))
			return { false, L"Floating point number cannot have suffix" };

		try
		{
			std::size_t pos = 0;
			double value = wstod_independent(word, &pos);

			if (pos != word.size())
				return { false, L"Invalid characters in floating point number" };

			outValue = value;
			return { true, L"" };
		}
		catch (const std::out_of_range&)
		{
			return { false, L"Number out of range" };
		}
		catch (const std::exception&)
		{
			return { false, L"Invalid floating point number format" };
		}
	}

	StructSymbol* unwrap_nullable(StructSymbol* type)
	{
		while (type != nullptr && type->get_kind() == SyntaxKind::NullableType)
			type = static_cast<NullableTypeSymbol*>(type)->get_underlaying_type();

		return type;
	}
}

static bool is_default_constructible_type(SymbolTable& table, const StructSymbol* type)
{
	if (type == nullptr)
		return false;

	if (type == table.get_void_primitive() || type == table.get_null_primitive())
		return false;

	if (type == table.get_string_primitive() || type == table.get_array_primitive())
		return false;

	switch (type->get_kind())
	{
		case SyntaxKind::NullableType:
		case SyntaxKind::EnumDeclaration:
		case SyntaxKind::StructDeclaration:
			return true;

		case SyntaxKind::GenericType:
		{
			const StructSymbol* underlaying = static_cast<const GenericTypeSymbol*>(type)->get_underlaying_type();
			if (underlaying == nullptr)
				return false;

			if (underlaying->get_kind() == SyntaxKind::InterfaceDeclaration)
				return false;

			return underlaying->get_kind() != SyntaxKind::DelegateType;
		}

		default:
			return false;
	}
}

StructSymbol* ExpressionBinder::analyze_literal_expression(const LiteralExpressionSyntax* node)
{
	const SyntaxToken literal = node->get_literal();
	SymbolTable& table = get_symbol_table();

	if (node == nullptr)
		return nullptr;

	LiteralSymbol* symbol = lookup_symbol<LiteralSymbol>(node);
	if (symbol == nullptr)
		symbol = table.bind_symbol<LiteralSymbol>(node, literal.get_type(), nullptr);

	switch (literal.get_type())
	{
		case TokenType::NullLiteral:
		{
			return table.get_null_primitive();
		}

		case TokenType::BooleanLiteral:
		{
			symbol->set_boolean_value(literal.get_lexeme() == L"true");
			return table.get_boolean_primitive();
		}

		case TokenType::StringLiteral:
		{
			symbol->set_string_value(gmt::intern(literal.get_lexeme()));
			return table.get_string_primitive();
		}

		case TokenType::FloatLiteral:
		{
			return analyze_float_literal(node);
		}

		case TokenType::NumberLiteral:
		{
			return analyze_number_literal(node);
		}

		case TokenType::CharLiteral:
		{
			std::wstring_view lexeme = literal.get_lexeme();
			if (lexeme.empty())
				get_diagnostics().report_error(node->get_location(), L"Empty 'char' literal");
			else if (lexeme.size() > 1)
				get_diagnostics().report_error(node->get_location(), L"Character literal must contain exactly one character");
			else
				symbol->set_char_value(lexeme[0]);

			return table.get_char_primitive();
		}

		default:
			return nullptr;
	}
}

void ExpressionBinder::visit_literal_expression(const LiteralExpressionSyntax* node)
{
	StructSymbol* type = analyze_literal_expression(node);
	if (node != nullptr)
		set_expression_type(node, type);

	if ((type == nullptr) && node->get_literal().get_type() != TokenType::NullLiteral)
		get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Unsupported literal '", node->get_literal().get_lexeme(), L"'"));
}

StructSymbol* ExpressionBinder::analyze_default_expression(const DefaultExpressionSyntax* node)
{
	StructSymbol* type = nullptr;
	if (node->get_type() != nullptr)
		type = resolve_type_expression(node->get_type());
	else
		type = resolve_left_denotation();

	if (type == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Cannot deduce the type of 'default'; add an explicit type");
		return get_symbol_table().get_error_type();
	}

	if (get_model().is_error_type(type))
		return type;

	if (!is_default_constructible_type(get_symbol_table(), type))
	{
		get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"'default' cannot produce type '", get_model().get_type_display_name(type), L"'"));
		return get_symbol_table().get_error_type();
	}

	return type;
}

void ExpressionBinder::visit_default_expression(const DefaultExpressionSyntax* node)
{
	StructSymbol* type = analyze_default_expression(node);
	if (node != nullptr)
		set_expression_type(node, type);
}

StructSymbol* ExpressionBinder::analyze_null_expression(const NullExpressionSyntax* node)
{
	SymbolTable& table = get_symbol_table();
	if (node == nullptr || node->get_type() == nullptr)
		return table.get_error_type();

	StructSymbol* type = resolve_type_expression(node->get_type());
	if (type == nullptr || get_model().is_error_type(type))
		return table.get_error_type();

	if (type == table.get_void_primitive() || type == table.get_null_primitive())
	{
		get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"'null' cannot produce type '", get_model().get_type_display_name(type), L"'"));
		return table.get_error_type();
	}

	if (type->get_kind() == SyntaxKind::NullableType)
		return type;

	return table.find_or_create_nullable_type(type);
}

void ExpressionBinder::visit_null_expression(const NullExpressionSyntax* node)
{
	StructSymbol* type = analyze_null_expression(node);
	if (node != nullptr)
		set_expression_type(node, type);
}

StructSymbol* ExpressionBinder::analyze_number_literal(const LiteralExpressionSyntax* node)
{
	SymbolTable& table = get_symbol_table();

	LiteralSymbol* symbol = static_cast<LiteralSymbol*>(lookup_symbol<LiteralSymbol>(node));
	if (symbol == nullptr)
		return table.get_integer_primitive();

	std::int64_t value = 0;
	NumericParseResult result = parse_integer_literal(node->get_literal().get_lexeme(), value);

	if (!result.success)
		get_diagnostics().report_error(node->get_location(), result.error);
	else
		symbol->set_integer_value(value);

	StructSymbol* targetType = unwrap_nullable(resolve_left_denotation());
	bool expectedIsByte = targetType == table.get_byte_primitive();
	bool expectedIsNint = targetType == table.get_nint_primitive();
	bool expectedIsChar = targetType == table.get_char_primitive();
	bool expectedIsFloat = targetType == table.get_float_primitive();
	bool matchesExpectedType = expectedIsByte || expectedIsNint || expectedIsChar || expectedIsFloat;
	if (targetType != nullptr && matchesExpectedType)
	{
		symbol->set_bound_type(targetType);
		return targetType;
	}

	return table.get_integer_primitive();
}

StructSymbol* ExpressionBinder::analyze_float_literal(const LiteralExpressionSyntax* node)
{
	LiteralSymbol* symbol = static_cast<LiteralSymbol*>(lookup_symbol<LiteralSymbol>(node));
	if (symbol == nullptr)
		return get_symbol_table().get_float_primitive();

	double value = 0.0;
	NumericParseResult result = parse_float_literal(node->get_literal().get_lexeme(), value);

	if (!result.success)
		get_diagnostics().report_error(node->get_location(), result.error);
	else
		symbol->set_float_value(value);

	return get_symbol_table().get_float_primitive();
}

StructSymbol* ExpressionBinder::analyze_collection_expression(const CollectionExpressionSyntax* node)
{
	const std::span<ExpressionSyntax* const> values = node->get_values();

	StructSymbol* leftDenotation = resolve_left_denotation();
	StructSymbol* targetType = unwrap_nullable(leftDenotation);
	StructSymbol* targetElementType = nullptr;
	if (targetType != nullptr)
	{
		if (targetType->get_kind() == SyntaxKind::ArrayType)
		{
			targetElementType = static_cast<ArrayTypeSymbol*>(targetType)->get_underlaying_type();
		}
		else if (targetType->get_kind() == SyntaxKind::GenericType)
		{
			auto* genericType = gmt::as<GenericTypeSymbol>(targetType);
			StructSymbol* underlaying = genericType->get_underlaying_type();
			if (underlaying != nullptr && underlaying->type_parameters.size() == 1)
				targetElementType = genericType->substitute_type_parameter(underlaying->type_parameters[0]);
		}
	}

	if (targetElementType != nullptr)
	{
		for (ExpressionSyntax* const& value : values)
		{
			LeftDenotationSymbol elemDenotation(targetElementType, nullptr);
			ScopePopGuard guard = push_scope_guarded(&elemDenotation);
			visit_expression(value);
		}
	}
	else
	{
		for (ExpressionSyntax* const& value : values)
			visit_expression(value);
	}

	StructSymbol* elementType = targetElementType;
	if (elementType == nullptr)
	{
		struct TypeCount
		{
			StructSymbol* type = nullptr;
			std::size_t count = 0;
		};

		gmt::inline_vector<TypeCount, 8> counts;
		for (ExpressionSyntax* const& value : values)
		{
			StructSymbol* valueType = get_expression_type(value);
			if (valueType == nullptr || get_model().is_error_type(valueType))
				continue;

			bool found = false;
			for (auto& entry : counts.get_vector())
			{
				if (SemanticModel::are_types_equal(entry.type, valueType))
				{
					entry.count++;
					found = true;
					break;
				}
			}

			if (!found)
				counts.push_back({ valueType, 1 });
		}

		std::size_t maxCount = 0;
		for (const auto& entry : counts.get_vector())
		{
			if (entry.count > maxCount)
			{
				maxCount = entry.count;
				elementType = entry.type;
			}
		}
	}

	if (elementType != nullptr && !get_model().is_error_type(elementType))
	{
		for (ExpressionSyntax* const& value : values)
		{
			StructSymbol* valueType = get_expression_type(value);
			if (valueType != nullptr && !get_model().is_error_type(valueType) && !SemanticModel::are_types_equal(valueType, elementType))
			{
				if (is_unboxed_scalar_into_reference_storage(elementType, valueType))
					get_diagnostics().report_error(value->get_location(), unboxed_scalar_storage_target_error(valueType, elementType));
				else if (get_model().is_assignable_to(elementType, valueType))
					record_conversion(value, elementType, valueType);
				else
					get_diagnostics().report_error(value->get_location(), gmt::wconcat(L"Cannot add element of type '", get_model().get_type_display_name(valueType), L"' to collection expecting '", get_model().get_type_display_name(elementType), L"'"));
			}
		}
	}

	if (elementType == nullptr || get_model().is_error_type(elementType))
	{
		bool hadErrorElement = get_model().is_error_type(elementType);
		if (!hadErrorElement)
		{
			for (ExpressionSyntax* const& value : values)
			{
				if (get_model().is_error_type(get_expression_type(value)))
				{
					hadErrorElement = true;
					break;
				}
			}
		}

		StructSymbol* fallback = hadErrorElement ? get_symbol_table().get_error_type() : nullptr;
		if (node != nullptr)
			set_expression_type(node, fallback);

		return fallback;
	}

	ArrayTypeSymbol* arrayType = m_factory.create_array_type(elementType, values.size());
	if (node != nullptr)
	{
		get_symbol_table().bind_symbol<ArrayTypeSymbol>(node, arrayType);
		set_expression_type(node, arrayType);
	}

	return arrayType;
}

void ExpressionBinder::visit_collection_expression(const CollectionExpressionSyntax* node)
{
	analyze_collection_expression(node);
}

void ExpressionBinder::visit_range_expression(const RangeExpressionSyntax* node)
{
	SymbolTable& table = get_symbol_table();

	visit_expression(node->get_left());
	visit_expression(node->get_right());

	StructSymbol* leftType = get_expression_type(node->get_left());
	StructSymbol* rightType = get_expression_type(node->get_right());

	bool leftError = get_model().is_error_type(leftType);
	bool rightError = get_model().is_error_type(rightType);
	bool leftIsInteger = leftType == table.get_integer_primitive();
	bool rightIsInteger = rightType == table.get_integer_primitive();

	if ((!leftIsInteger && !leftError) || (!rightIsInteger && !rightError))
	{
		if (!leftIsInteger && !leftError && leftType != nullptr)
			get_diagnostics().report_error(node->get_left()->get_location(), gmt::wconcat(L"Range bound must be of type 'int', but got '", get_model().get_type_display_name(leftType), L"'"));

		if (!rightIsInteger && !rightError && rightType != nullptr)
			get_diagnostics().report_error(node->get_right()->get_location(), gmt::wconcat(L"Range bound must be of type 'int', but got '", get_model().get_type_display_name(rightType), L"'"));

		if ((leftType == nullptr) && (rightType == nullptr))
			get_diagnostics().report_error(node->get_location(), L"Range bounds must be of type 'int'");
	}

	if (node != nullptr)
		set_expression_type(node, static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::RangeEnumerable)));
}
