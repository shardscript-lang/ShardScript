#include <shard/semantic/ExpressionBinder.hpp>

#include <shard/lexical/SyntaxFacts.hpp>
#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/nodes/ExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/BinaryExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/IndexatorExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/UnaryExpressionSyntax.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/SemanticScope.hpp>
#include <shard/semantic/symbols/EnumSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/LeftDenotationSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/OperatorSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/VariableSymbol.hpp>

#include <gmt/Concat.hpp>
#include <gmt/Containers.hpp>

#include <span>
#include <vector>

using namespace shard;

namespace
{
	OperatorSymbol* find_operator(StructSymbol* owner, TokenType operatorToken, std::span<StructSymbol* const> parameterTypes)
	{
		if (owner == nullptr)
			return nullptr;

		for (OperatorSymbol* candidate : owner->operators)
		{
			if ((candidate == nullptr) || candidate->get_operator_token() != operatorToken)
				continue;

			const gmt::vector<ParameterSymbol*>& parameters = candidate->get_parameters();
			if (parameters.size() != parameterTypes.size())
				continue;

			bool parametersMatch = true;
			for (std::size_t i = 0; i < parameters.size(); i++)
			{
				if (!SemanticModel::are_types_equal(parameters[i]->get_type(), parameterTypes[i]))
				{
					parametersMatch = false;
					break;
				}
			}

			if (parametersMatch)
				return candidate;
		}

		return nullptr;
	}

	static bool is_lifted_operator(TokenType type)
	{
		if (is_binary_arithmetic_operator(type) || is_binary_bit_operator(type))
			return true;

		switch (type)
		{
			case TokenType::GreaterOperator:
			case TokenType::GreaterOrEqualsOperator:
			case TokenType::LessOperator:
			case TokenType::LessOrEqualsOperator:
				return true;

			default:
				return false;
		}
	}

	static bool is_enum_denotation_operator(TokenType type)
	{
		switch (type)
		{
			case TokenType::PipeOperator:
			case TokenType::AmpersandOperator:
			case TokenType::OrOperator:
			case TokenType::AndOperator:
			case TokenType::PowOperator:
			case TokenType::SubOperator:
			case TokenType::EqualsOperator:
			case TokenType::NotEqualsOperator:
				return true;

			default:
				return false;
		}
	}

	static bool is_numeric_primitive(StructSymbol* type, const SymbolTable& table)
	{
		if (type == table.get_integer_primitive())
			return true;

		if (type == table.get_float_primitive())
			return true;

		if (type == table.get_char_primitive())
			return true;

		if (type == table.get_byte_primitive())
			return true;

		return type == table.get_nint_primitive();
	}

	static bool is_integral_primitive(StructSymbol* type, const SymbolTable& table)
	{
		if (type == table.get_integer_primitive())
			return true;

		if (type == table.get_char_primitive())
			return true;

		if (type == table.get_byte_primitive())
			return true;

		return type == table.get_nint_primitive();
	}

	static bool are_types_comparable(StructSymbol* leftType, StructSymbol* rightType, bool bothTypeParameters, const SymbolTable& table, const SemanticModel& model)
	{
		if ((leftType == nullptr) || (rightType == nullptr))
			return true;

		bool leftIsNull = model.is_null_type(leftType);
		bool rightIsNull = model.is_null_type(rightType);

		if (leftIsNull || rightIsNull)
		{
			if (leftIsNull && rightIsNull)
				return true;

			StructSymbol* other = leftIsNull ? rightType : leftType;
			return other->get_kind() == SyntaxKind::NullableType || model.is_reference_shaped(other);
		}

		bool leftNullable = leftType->get_kind() == SyntaxKind::NullableType;
		bool rightNullable = rightType->get_kind() == SyntaxKind::NullableType;
		if (leftNullable != rightNullable)
			return false;

		if (bothTypeParameters)
			return true;

		if (leftType == table.get_string_primitive() && rightType == table.get_string_primitive())
			return true;

		if (is_numeric_primitive(leftType, table) && is_numeric_primitive(rightType, table))
			return true;

		if (leftType == table.get_boolean_primitive() && rightType == table.get_boolean_primitive())
			return true;

		bool bothEnums = leftType->get_kind() == SyntaxKind::EnumDeclaration && rightType->get_kind() == SyntaxKind::EnumDeclaration;
		if (bothEnums && leftType == rightType)
			return true;

		if (model.is_assignable_to(leftType, rightType))
			return true;

		return model.is_assignable_to(rightType, leftType);
	}
}

bool ExpressionBinder::is_assignment_operator(TokenType type)
{
	switch (type)
	{
		case TokenType::AssignOperator:
		case TokenType::AddAssignOperator:
		case TokenType::SubAssignOperator:
		case TokenType::MultAssignOperator:
		case TokenType::DivAssignOperator:
		case TokenType::ModAssignOperator:
		case TokenType::PowAssignOperator:
			return true;

		default:
			return false;
	}
}

bool ExpressionBinder::is_assignment_context(const IndexatorExpressionSyntax* expression)
{
	if (expression == nullptr)
		return false;

	const SyntaxNode* parent = expression->get_parent();
	if ((parent == nullptr) || parent->get_kind() != SyntaxKind::BinaryExpression)
		return false;

	const BinaryExpressionSyntax* binary = gmt::as<BinaryExpressionSyntax>(parent);
	if (!is_assignment_operator(binary->get_operator_token().get_type()))
		return false;

	return binary->get_left() == expression;
}

OperatorSymbol* ExpressionBinder::resolve_operator_method(StructSymbol* ownerType, TokenType operatorToken, std::span<StructSymbol* const> parameterTypes)
{
	if ((ownerType == nullptr) || !is_overloadable_operator(operatorToken))
		return nullptr;

	StructSymbol* searchType = ownerType;
	if (searchType->get_kind() == SyntaxKind::GenericType)
		searchType = static_cast<GenericTypeSymbol*>(searchType)->get_underlaying_type();

	return find_operator(searchType, operatorToken, parameterTypes);
}

bool ExpressionBinder::bind_nullable_value_comparison(const BinaryExpressionSyntax* node, StructSymbol* leftType, StructSymbol* rightType)
{
	bool leftNullable = leftType != nullptr && leftType->get_kind() == SyntaxKind::NullableType;
	bool rightNullable = rightType != nullptr && rightType->get_kind() == SyntaxKind::NullableType;

	if (leftNullable == rightNullable)
		return false;

	StructSymbol* nullableType = leftNullable ? leftType : rightType;
	StructSymbol* valueType = leftNullable ? rightType : leftType;
	const ExpressionSyntax* valueExpression = leftNullable ? node->get_right() : node->get_left();

	if ((nullableType == nullptr) || (valueType == nullptr) || (valueExpression == nullptr))
		return false;

	StructSymbol* underlaying = static_cast<NullableTypeSymbol*>(nullableType)->get_underlaying_type();
	if ((underlaying == nullptr) || !SemanticModel::are_types_equal(underlaying, valueType))
		return false;

	// the value side is wrapped, so the comparison sees two nullables
	record_conversion(valueExpression, nullableType, valueType);
	return true;
}

StructSymbol* ExpressionBinder::bind_lifted_operator(const BinaryExpressionSyntax* node, TokenType op, StructSymbol* leftType, StructSymbol* rightType)
{
	bool leftNullable = leftType != nullptr && leftType->get_kind() == SyntaxKind::NullableType;
	bool rightNullable = rightType != nullptr && rightType->get_kind() == SyntaxKind::NullableType;

	if (!leftNullable && !rightNullable)
		return nullptr;

	if (!is_lifted_operator(op))
		return nullptr;

	StructSymbol* leftUnderlaying = leftNullable ? static_cast<NullableTypeSymbol*>(leftType)->get_underlaying_type() : leftType;
	StructSymbol* rightUnderlaying = rightNullable ? static_cast<NullableTypeSymbol*>(rightType)->get_underlaying_type() : rightType;
	if ((leftUnderlaying == nullptr) || (rightUnderlaying == nullptr))
		return nullptr;

	if (!SemanticModel::are_types_equal(leftUnderlaying, rightUnderlaying))
		return nullptr;

	SymbolTable& table = get_symbol_table();
	SemanticModel& model = get_model();

	bool arithmetic = is_binary_arithmetic_operator(op);
	bool bit = is_binary_bit_operator(op);
	bool integral = is_integral_primitive(leftUnderlaying, table);

	if (arithmetic && !is_numeric_primitive(leftUnderlaying, table))
		return nullptr;

	if (bit && !integral)
		return nullptr;

	bool relational = !arithmetic && !bit;
	if (relational && !are_types_comparable(leftUnderlaying, rightUnderlaying, false, table, model))
		return nullptr;

	// the plain side is wrapped first, so both operands are wrappers of one type
	if (!leftNullable)
		record_conversion(node->get_left(), table.find_or_create_nullable_type(leftUnderlaying), leftUnderlaying);

	if (!rightNullable)
		record_conversion(node->get_right(), table.find_or_create_nullable_type(rightUnderlaying), rightUnderlaying);

	return relational ? table.get_boolean_primitive() : table.find_or_create_nullable_type(leftUnderlaying);
}

StructSymbol* ExpressionBinder::analyze_binary_expression(const BinaryExpressionSyntax* node)
{
	const TokenType op = node->get_operator_token().get_type();
	SymbolTable& table = get_symbol_table();
	SemanticModel& model = get_model();
	StructSymbol* errorType = table.get_error_type();

	StructSymbol* outerDenotation = resolve_left_denotation();
	const bool preserveEnumDenotation = outerDenotation != nullptr
		&& outerDenotation->get_kind() == SyntaxKind::EnumDeclaration
		&& is_enum_denotation_operator(op);

	{
		std::optional<LeftDenotationSymbol> leftBarrier;
		std::optional<ScopePopGuard> leftScope;
		if (!preserveEnumDenotation)
		{
			leftBarrier.emplace(nullptr, nullptr);
			leftScope.emplace(push_scope_guarded(&*leftBarrier));
		}

		visit_expression(node->get_left());

		leftScope.reset();
	}

	StructSymbol* leftType = get_expression_type(node->get_left());

	if ((leftType == nullptr) && op != TokenType::AssignOperator)
	{
		get_diagnostics().report_error(node->get_location(), L"Left operand type could not be determined");
		visit_expression(node->get_right());
		return errorType;
	}

	if (op == TokenType::AssignOperator)
	{
		StructSymbol* denotationType = model.is_error_type(leftType) ? nullptr : leftType;
		{
			LeftDenotationSymbol denotation(denotationType, nullptr);
			ScopePopGuard guard = push_scope_guarded(&denotation);
			visit_expression(node->get_right());
		}

		StructSymbol* rightType = get_expression_type(node->get_right());
		if (leftType == nullptr || model.is_error_type(leftType))
			return leftType;

		if (model.is_error_type(rightType))
			return leftType;

		if (rightType == nullptr)
		{
			get_diagnostics().report_error(node->get_location(), L"Right operand type could not be determined");
			return leftType;
		}

		if (!model.is_assignable_to(leftType, rightType))
		{
			get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Cannot assign value of type '", model.get_type_display_name(rightType), L"' to target of type '", model.get_type_display_name(leftType), L"'"));
			return leftType;
		}

		VariableSymbol* targetVariable = nullptr;
		if (node->get_left() != nullptr && node->get_left()->get_kind() == SyntaxKind::IdentifierNameType)
		{
			SyntaxSymbol* boundTarget = get_symbol_table().lookup_symbol(node->get_left());
			if (boundTarget != nullptr && boundTarget->get_kind() == SyntaxKind::VariableStatement)
				targetVariable = static_cast<VariableSymbol*>(boundTarget);
		}

		if (is_unboxed_scalar_into_reference_storage(leftType, rightType))
		{
			gmt::wstring message = targetVariable != nullptr
				? unboxed_scalar_storage_error(rightType, targetVariable->get_name())
				: unboxed_scalar_storage_target_error(rightType, leftType);
			get_diagnostics().report_error(node->get_location(), message);
			return leftType;
		}

		record_conversion(node->get_right(), leftType, rightType);
		return leftType;
	}

	if (model.is_error_type(leftType))
	{
		visit_expression(node->get_right());
		return errorType;
	}
	
	bool enumBitwiseContext = false;
	if (leftType != nullptr && leftType->get_kind() == SyntaxKind::EnumDeclaration)
		enumBitwiseContext = is_enum_denotation_operator(op);

	std::optional<LeftDenotationSymbol> enumDenotation;
	std::optional<ScopePopGuard> enumScope;
	if (enumBitwiseContext)
	{
		enumDenotation.emplace(leftType, nullptr);
		enumScope.emplace(push_scope_guarded(&*enumDenotation));
		for (FieldSymbol* field : static_cast<EnumSymbol*>(leftType)->fields)
		{
			if (field != nullptr && field->get_is_enum_value())
				get_current_scope()->declare_symbol(field);
		}
	}

	bool coalesceTarget = op == TokenType::NullCoalescingOperator && leftType != nullptr;
	coalesceTarget = coalesceTarget && leftType->get_kind() == SyntaxKind::NullableType;

	std::optional<LeftDenotationSymbol> coalesceDenotation;
	std::optional<ScopePopGuard> coalesceScope;
	if (coalesceTarget)
	{
		StructSymbol* underlaying = static_cast<NullableTypeSymbol*>(leftType)->get_underlaying_type();
		coalesceDenotation.emplace(underlaying, nullptr);
		coalesceScope.emplace(push_scope_guarded(&*coalesceDenotation));
	}

	std::optional<LeftDenotationSymbol> rightBarrier;
	std::optional<ScopePopGuard> rightScope;
	if (!coalesceDenotation.has_value() && !enumBitwiseContext)
	{
		rightBarrier.emplace(nullptr, nullptr);
		rightScope.emplace(push_scope_guarded(&*rightBarrier));
	}

	visit_expression(node->get_right());

	rightScope.reset();
	coalesceScope.reset();
	enumScope.reset();

	StructSymbol* rightType = get_expression_type(node->get_right());

	if (model.is_error_type(rightType))
		return errorType;

	if (rightType == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Right operand type could not be determined");
		return errorType;
	}

	bool leftIsNull = model.is_null_type(leftType);
	bool rightIsNull = model.is_null_type(rightType);

	if (op == TokenType::NullCoalescingOperator)
	{
		if (leftIsNull || leftType->get_kind() != SyntaxKind::NullableType)
		{
			get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Left operand of '?\?' must be nullable, but got '", model.get_type_display_name(leftType), L"'"));
			return leftType;
		}

		StructSymbol* underlaying = gmt::as<NullableTypeSymbol>(leftType)->get_underlaying_type();

		if (rightIsNull)
		{
			record_conversion(node->get_right(), leftType, rightType);
			return leftType;
		}

		if (rightType->get_kind() == SyntaxKind::NullableType)
		{
			StructSymbol* rightUnderlaying = gmt::as<NullableTypeSymbol>(rightType)->get_underlaying_type();
			if (!SemanticModel::are_types_equal(underlaying, rightUnderlaying))
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Fallback operand of '?\?' has type '", model.get_type_display_name(rightType), L"', which is not compatible with '", model.get_type_display_name(leftType), L"'"));

			return leftType;
		}

		if (!model.is_assignable_to(underlaying, rightType))
		{
			get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Fallback operand of '?\?' has type '", model.get_type_display_name(rightType), L"', which is not assignable to '", model.get_type_display_name(underlaying), L"'"));
			return leftType;
		}

		record_conversion(node->get_right(), underlaying, rightType);
		return underlaying;
	}

	StructSymbol* lifted = bind_lifted_operator(node, op, leftType, rightType);
	if (lifted != nullptr)
		return lifted;

	if ((op == TokenType::PowOperator || op == TokenType::SubOperator)
		&& !model.is_error_type(leftType) && !model.is_error_type(rightType))
	{
		bool leftIsEnum = leftType->get_kind() == SyntaxKind::EnumDeclaration;
		bool rightIsEnum = rightType->get_kind() == SyntaxKind::EnumDeclaration;
		if (leftIsEnum || rightIsEnum)
		{
			std::wstring_view operatorName = op == TokenType::PowOperator ? L"^" : L"-";
			if (!leftIsEnum || !rightIsEnum || !SemanticModel::are_types_equal(leftType, rightType))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", operatorName, L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			EnumSymbol* enumSymbol = static_cast<EnumSymbol*>(leftType);
			if (!enumSymbol->get_is_flags())
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", operatorName, L"' requires a flags enum, but '", model.get_type_display_name(leftType), L"' is not a flags enum"));
				return errorType;
			}

			return op == TokenType::PowOperator ? table.get_boolean_primitive() : leftType;
		}
	}

	bool isLeftPrimitive = false;
	if (!leftIsNull)
		isLeftPrimitive = model.is_primitive_type(leftType);

	bool isRightPrimitive = false;
	if (!rightIsNull)
		isRightPrimitive = model.is_primitive_type(rightType);

	bool bothTypeParameters = false;
	if (!leftIsNull && leftType->get_kind() == SyntaxKind::TypeParameter)
		bothTypeParameters = leftType == rightType;

	bool bothPrimitive = isLeftPrimitive && isRightPrimitive;
	bool isPrimitiveBinaryOp = false;

	if (bothPrimitive || bothTypeParameters)
	{
		isPrimitiveBinaryOp = is_binary_arithmetic_operator(op)
			|| is_binary_boolean_operator(op)
			|| is_binary_bit_operator(op);
	}

	if (!isPrimitiveBinaryOp)
	{
		StructSymbol* parameterTypes[] = { leftType, rightType };
		OperatorSymbol* operatorMethod = resolve_operator_method(leftType, op, parameterTypes);
		if (operatorMethod == nullptr)
			operatorMethod = resolve_operator_method(rightType, op, parameterTypes);

		if (operatorMethod != nullptr)
		{
			table.bind_symbol<OperatorSymbol>(node, operatorMethod);
			return operatorMethod->get_return_type();
		}

		bool operatorIsEquality = op == TokenType::EqualsOperator || op == TokenType::NotEqualsOperator;
		bool isBitwise = op == TokenType::PipeOperator
			|| op == TokenType::AmpersandOperator
			|| op == TokenType::OrOperator
			|| op == TokenType::AndOperator;

		bool leftIsEnum = leftType != nullptr && leftType->get_kind() == SyntaxKind::EnumDeclaration;
		bool rightIsEnum = rightType != nullptr && rightType->get_kind() == SyntaxKind::EnumDeclaration;

		bool enumBitwise = isBitwise && (leftIsEnum || rightIsEnum);

		if ((!isRightPrimitive || !isLeftPrimitive) && !operatorIsEquality && !enumBitwise)
		{
			StructSymbol* errorOperandType = !isLeftPrimitive ? leftType : rightType;
			get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' is not defined for type '", model.get_type_display_name(errorOperandType), L"'"));
			return errorType;
		}
	}

	switch (op)
	{
		case TokenType::EqualsOperator:
		case TokenType::NotEqualsOperator:
		case TokenType::GreaterOperator:
		case TokenType::GreaterOrEqualsOperator:
		case TokenType::LessOperator:
		case TokenType::LessOrEqualsOperator:
		{
			bool comparable = are_types_comparable(leftType, rightType, bothTypeParameters, table, model);
			if (!comparable)
				comparable = bind_nullable_value_comparison(node, leftType, rightType);

			if (!comparable)
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
			}

			return table.get_boolean_primitive();
		}

		case TokenType::OrOperator:
		case TokenType::AndOperator:
		case TokenType::PipeOperator:
		case TokenType::AmpersandOperator:
		{
			if (bothTypeParameters)
				return leftType;

			bool leftIsEnum = leftType != nullptr && leftType->get_kind() == SyntaxKind::EnumDeclaration;
			bool rightIsEnum = rightType != nullptr && rightType->get_kind() == SyntaxKind::EnumDeclaration;

			if (leftIsEnum || rightIsEnum)
			{
				if (!leftIsEnum || !rightIsEnum || !SemanticModel::are_types_equal(leftType, rightType))
				{
					get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
					return leftType;
				}

				EnumSymbol* enumSymbol = static_cast<EnumSymbol*>(leftType);
				if (!enumSymbol->get_is_flags())
				{
					get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Cannot combine values of non-flags enum '", model.get_type_display_name(leftType), L"'"));
					return leftType;
				}

				return leftType;
			}

			bool boolOp = (op == TokenType::OrOperator || op == TokenType::AndOperator)
				&& leftType == table.get_boolean_primitive()
				&& rightType == table.get_boolean_primitive();

			bool bitwiseOp = is_integral_primitive(leftType, table) && is_integral_primitive(rightType, table);

			if (!boolOp && !bitwiseOp)
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			return boolOp ? table.get_boolean_primitive() : table.get_integer_primitive();
		}

		case TokenType::LeftShiftOperator:
		case TokenType::RightShiftOperator:
		{
			if (bothTypeParameters)
				return leftType;

			if (!is_integral_primitive(leftType, table) || !is_integral_primitive(rightType, table))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			return table.get_integer_primitive();
		}

		case TokenType::AddOperator:
		{
			if (bothTypeParameters)
				return leftType;

			if (leftType == table.get_string_primitive() || rightType == table.get_string_primitive())
				return table.get_string_primitive();

			if (!is_numeric_primitive(leftType, table) || !is_numeric_primitive(rightType, table))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			if (leftType == table.get_float_primitive() || rightType == table.get_float_primitive())
				return table.get_float_primitive();

			return table.get_integer_primitive();
		}

		case TokenType::SubOperator:
		case TokenType::MultOperator:
		case TokenType::DivOperator:
		case TokenType::ModOperator:
		case TokenType::PowOperator:
		{
			if (bothTypeParameters)
				return leftType;

			if (!is_numeric_primitive(leftType, table) || !is_numeric_primitive(rightType, table))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			if (leftType == table.get_float_primitive() || rightType == table.get_float_primitive())
				return table.get_float_primitive();

			return table.get_integer_primitive();
		}

		case TokenType::AddAssignOperator:
		{
			if (leftType == table.get_string_primitive())
				return leftType;

			if (!is_numeric_primitive(leftType, table) || !is_numeric_primitive(rightType, table))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			if (leftType == table.get_float_primitive() || rightType == table.get_float_primitive())
				return table.get_float_primitive();

			return table.get_integer_primitive();
		}

		case TokenType::SubAssignOperator:
		case TokenType::MultAssignOperator:
		case TokenType::DivAssignOperator:
		case TokenType::ModAssignOperator:
		case TokenType::PowAssignOperator:
		{
			if (!is_numeric_primitive(leftType, table) || !is_numeric_primitive(rightType, table))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' cannot be applied to operands of type '", model.get_type_display_name(leftType), L"' and '", model.get_type_display_name(rightType), L"'"));
				return errorType;
			}

			if (leftType == table.get_float_primitive() || rightType == table.get_float_primitive())
				return table.get_float_primitive();

			return table.get_integer_primitive();
		}

		default:
			return leftType;
	}
}

void ExpressionBinder::visit_binary_expression(const BinaryExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* type = analyze_binary_expression(node);
	set_expression_type(node, type);
}

StructSymbol* ExpressionBinder::analyze_unary_expression(const UnaryExpressionSyntax* node)
{
	if (node == nullptr)
		return nullptr;

	const TokenType op = node->get_operator_token().get_type();
	SymbolTable& table = get_symbol_table();

	StructSymbol* errorType = table.get_error_type();
	StructSymbol* expressionType = get_expression_type(node->get_operand());
	if (get_model().is_error_type(expressionType))
		return errorType;

	if (expressionType == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Operand type could not be determined");
		return errorType;
	}

	if (op == TokenType::TryKeyword)
		return expressionType;

	if (!get_model().is_primitive_type(expressionType))
	{
		StructSymbol* parameterTypes[] = { expressionType };
		OperatorSymbol* operatorMethod = resolve_operator_method(expressionType, op, parameterTypes);
		if (operatorMethod != nullptr)
		{
			table.bind_symbol<OperatorSymbol>(node, operatorMethod);
			return operatorMethod->get_return_type();
		}

		get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' is not defined for type '", get_model().get_type_display_name(expressionType), L"'"));
		return errorType;
	}

	switch (op)
	{
		case TokenType::NotOperator:
		{
			if (expressionType != table.get_boolean_primitive())
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '!' requires operand of type 'bool', but got '", get_model().get_type_display_name(expressionType), L"'"));
				return errorType;
			}

			return table.get_boolean_primitive();
		}

		case TokenType::SubOperator:
		case TokenType::AddOperator:
		case TokenType::IncrementOperator:
		case TokenType::DecrementOperator:
		{
			if (!is_numeric_primitive(expressionType, table))
			{
				get_diagnostics().report_error(node->get_location(), gmt::wconcat(L"Operator '", get_operator_method_name(op), L"' requires a numeric operand, but got '", get_model().get_type_display_name(expressionType), L"'"));
				return errorType;
			}

			return expressionType;
		}

		default:
		{
			get_diagnostics().report_error(node->get_location(), L"Unknown unary operator");
			return errorType;
		}
	}
}

void ExpressionBinder::visit_unary_expression(const UnaryExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	const TokenType op = node->get_operator_token().get_type();
	std::optional<LeftDenotationSymbol> barrier;
	std::optional<ScopePopGuard> scope;
	if (op != TokenType::SubOperator && op != TokenType::AddOperator && op != TokenType::TryKeyword)
	{
		barrier.emplace(nullptr, nullptr);
		scope.emplace(push_scope_guarded(&*barrier));
	}

	visit_expression(node->get_operand());

	scope.reset();

	StructSymbol* type = analyze_unary_expression(node);
	set_expression_type(node, type);
}
