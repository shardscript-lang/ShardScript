#include <shard/compilation/ByteCodeEmitter.hpp>
#include <shard/lexical/SyntaxFacts.hpp>
#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/TokenType.hpp>

#include <shard/parsing/nodes/expressions/AwaitExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/BinaryExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/CastExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/CollectionExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/DefaultExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/NullExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/IfExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/IndexatorExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/InvokationExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/IsExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/LambdaExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/LiteralExpressionsSyntax.hpp>
#include <shard/parsing/nodes/expressions/MemberAccessExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/ObjectExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/RangeExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/UnaryExpressionSyntax.hpp>
#include <shard/parsing/nodes/lists/ArgumentsListSyntax.hpp>
#include <shard/parsing/nodes/lists/ParametersListSyntax.hpp>
#include <shard/parsing/nodes/types/IdentifierNameTypeSyntax.hpp>
#include <shard/parsing/nodes/types/QualifiedNameTypeSyntax.hpp>
#include <shard/parsing/nodes/TypeSyntax.hpp>

#include <shard/pragmatic/FrameLayout.hpp>
#include <shard/pragmatic/PragmaticModel.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/IndexatorSymbol.hpp>
#include <shard/semantic/symbols/LiteralSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/OperatorSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/VariableSymbol.hpp>

#include <gmt/Containers.hpp>

#include <cstdlib>
#include <cwchar>
#include <iostream>
#include <limits>

using namespace shard;

namespace
{
	shard::DelegateTypeSymbol* unwrap_delegate_type(shard::StructSymbol* type)
	{
		if (type == nullptr)
			return nullptr;

		if (type->get_kind() == shard::SyntaxKind::DelegateType)
			return static_cast<shard::DelegateTypeSymbol*>(type);

		if (type->get_kind() == shard::SyntaxKind::GenericType)
		{
			shard::StructSymbol* underlaying = static_cast<shard::GenericTypeSymbol*>(type)->get_underlaying_type();
			if (underlaying != nullptr && underlaying->get_kind() == shard::SyntaxKind::DelegateType)
				return static_cast<shard::DelegateTypeSymbol*>(underlaying);
		}

		return nullptr;
	}

	class lambda_capture_checker final : public SemanticVisitor
	{
		StructSymbol* m_captureBox = nullptr;
		bool m_captured = false;

		void check_bound(const SyntaxNode* node, const ExpressionSyntax* previous)
		{
			// variable and parameter captures resolve to capture box fields at
			// emission. Only implicit-'this' members are unsupported: anything
			// with an explicit receiver expression stays legal
			if (previous != nullptr)
				return;

			SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node);
			if ((bound == nullptr) || !bound->is_member())
				return;

			if (static_cast<MemberSymbol*>(bound)->get_linking() == LINK_STATIC)
				return;

			const SyntaxSymbol* parent = bound->get_parent();
			if ((parent == nullptr) || !parent->is_type())
				return;

			if (parent != m_captureBox)
				m_captured = true;
		}

	public:
		lambda_capture_checker(SemanticModel& model, DiagnosticsContext& diagnostics, StructSymbol* captureBox)
			: SemanticVisitor(model, diagnostics)
			, m_captureBox(captureBox)
		{ }

		bool get_captured() const
		{
			return m_captured;
		}

		void visit_member_access_expression(const MemberAccessExpressionSyntax* node) override
		{
			check_bound(node, node->get_previous());
			SyntaxVisitor::visit_member_access_expression(node);
		}

		void visit_identifier_name_type(const IdentifierNameTypeSyntax* node) override
		{
			check_bound(node, nullptr);
			SyntaxVisitor::visit_identifier_name_type(node);
		}

		void visit_invokation_expression(const InvokationExpressionSyntax* node) override
		{
			check_bound(node, node->get_previous());
			SyntaxVisitor::visit_invokation_expression(node);
		}
	};

	bool is_assignment_token(TokenType type)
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

	TokenType compound_arithmetic(TokenType type)
	{
		switch (type)
		{
			case TokenType::AddAssignOperator: return TokenType::AddOperator;
			case TokenType::SubAssignOperator: return TokenType::SubOperator;
			case TokenType::MultAssignOperator: return TokenType::MultOperator;
			case TokenType::DivAssignOperator: return TokenType::DivOperator;
			case TokenType::ModAssignOperator: return TokenType::ModOperator;
			case TokenType::PowAssignOperator: return TokenType::PowOperator;
			default: return TokenType::Unknown;
		}
	}
}

void ByteCodeEmitter::emit_number_constant(std::int64_t value, StructSymbol* boundType)
{
	SymbolTable& table = get_symbol_table();
	if (boundType == table.get_nint_primitive())
	{
		m_encoder.emit_load_const_native_int(static_cast<std::intptr_t>(value));
		eval_push(sizeof(std::intptr_t));
		return;
	}

	if (boundType == table.get_byte_primitive())
	{
		m_encoder.emit_load_const_int64(value);
		eval_push(sizeof(std::int64_t));
		m_encoder.emit_cast_primitive(boundType);
		return;
	}

	if (boundType == table.get_char_primitive())
	{
		m_encoder.emit_load_const_char16(static_cast<wchar_t>(value));
		eval_push(sizeof(wchar_t));
		return;
	}

	if (boundType == table.get_float_primitive())
	{
		m_encoder.emit_load_const_float64(static_cast<double>(value));
		eval_push(sizeof(double));
		return;
	}

	m_encoder.emit_load_const_int64(value);
	eval_push(sizeof(std::int64_t));
}

void ByteCodeEmitter::visit_literal_expression(const LiteralExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	SyntaxToken literal = node->get_literal();
	//SymbolTable& table = get_symbol_table();

	switch (literal.get_type())
	{
		case TokenType::NullLiteral:
		{
			m_encoder.emit_load_const_null();
			eval_push(sizeof(void*));
			return;
		}

		case TokenType::BooleanLiteral:
		{
			m_encoder.emit_load_const_bool(literal.get_lexeme() == L"true");
			eval_push(sizeof(bool));
			return;
		}

		case TokenType::NumberLiteral:
		{
			std::int64_t value = 0;
			StructSymbol* boundType = nullptr;
			LiteralSymbol* symbol = lookup_symbol<LiteralSymbol>(node);

			if (symbol != nullptr)
			{
				value = symbol->get_integer_value();
				boundType = symbol->get_bound_type();
			}

			emit_number_constant(value, boundType);
			return;
		}

		case TokenType::FloatLiteral:
		{
			// the binder already parsed and validated the value locale-independently;
			// re-parsing the lexeme here would be sensitive to the process locale
			double value = 0.0;
			LiteralSymbol* symbol = lookup_symbol<LiteralSymbol>(node);

			if (symbol != nullptr)
				value = symbol->get_float_value();

			m_encoder.emit_load_const_float64(value);
			eval_push(sizeof(double));
			return;
		}

		case TokenType::CharLiteral:
		{
			wchar_t value = L'\0';
			if (!literal.get_lexeme().empty())
				value = literal.get_lexeme()[0];

			m_encoder.emit_load_const_char16(value);
			eval_push(sizeof(wchar_t));
			return;
		}

		case TokenType::StringLiteral:
		{
			m_encoder.emit_load_const_string_view(literal.get_lexeme());
			eval_push(sizeof(void*));
			return;
		}

		default:
		{
			m_encoder.emit_load_const_null();
			eval_push(sizeof(void*));
			return;
		}
	}
}

void ByteCodeEmitter::visit_null_expression(const NullExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* type = get_model().get_expression_type(node);
	m_encoder.emit_load_const_null();
	eval_push_type(type);
}

void ByteCodeEmitter::visit_default_expression(const DefaultExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* type = get_model().get_expression_type(node);
	if (type == nullptr)
		return;

	if (get_model().contains_type_parameter(type))
	{
		m_encoder.emit_load_default(type);
		eval_push_type(type);
		return;
	}

	if (type->get_kind() == SyntaxKind::NullableType)
	{
		m_encoder.emit_load_const_null();
		eval_push_type(type);
		return;
	}

	SymbolTable& table = get_symbol_table();

	if (type == table.get_boolean_primitive())
	{
		m_encoder.emit_load_const_bool(false);
		eval_push_type(type);
		return;
	}

	if (type == table.get_integer_primitive())
	{
		m_encoder.emit_load_const_int64(0);
		eval_push_type(type);
		return;
	}

	if (type == table.get_float_primitive())
	{
		m_encoder.emit_load_const_float64(0.0);
		eval_push_type(type);
		return;
	}

	if (type == table.get_char_primitive())
	{
		m_encoder.emit_load_const_char16(0);
		eval_push_type(type);
		return;
	}

	if (type == table.get_byte_primitive())
	{
		m_encoder.emit_load_const_int8(0);
		eval_push_type(type);
		return;
	}

	if (type == table.get_nint_primitive())
	{
		m_encoder.emit_load_const_native_int(0);
		eval_push_type(type);
		return;
	}

	if (type->get_kind() == SyntaxKind::EnumDeclaration)
	{
		m_encoder.emit_load_const_int64(0);
		eval_push_type(type);
		return;
	}

	StructSymbol* constructorOwner = type;
	if (type->get_kind() == SyntaxKind::GenericType)
		constructorOwner = static_cast<GenericTypeSymbol*>(type)->get_underlaying_type();

	ConstructorSymbol* constructor = nullptr;
	if (constructorOwner != nullptr)
	{
		for (ConstructorSymbol* candidate : constructorOwner->constructors)
		{
			if (candidate == nullptr)
				continue;

			if (!candidate->get_parameters().empty())
				continue;

			constructor = candidate;
			break;
		}
	}

	std::uint16_t temp = allocate_temporary(type, PlacementVerdict::Heap);

	m_encoder.emit_alloc_heap(type);
	eval_push(sizeof(void*));
	m_encoder.emit_store_local(temp);
	eval_pop();

	if (constructor != nullptr)
	{
		m_encoder.emit_load_local(temp);
		eval_push(sizeof(void*));
		emit_call_method(constructor, ReturnSlotSentinel, nullptr, node, type);
		eval_pop(constructor->get_parameters().size() + 1);
	}

	m_encoder.emit_load_local(temp);
	eval_push(sizeof(void*));
}

void ByteCodeEmitter::emit_nullable_coalesce(const BinaryExpressionSyntax* node)
{
	SemanticModel& model = get_model();
	const ExpressionSyntax* left = node->get_left();
	const ExpressionSyntax* right = node->get_right();

	StructSymbol* leftType = model.get_expression_type(left);
	if ((leftType == nullptr) || leftType->get_kind() != SyntaxKind::NullableType)
		return;

	StructSymbol* underlaying = static_cast<NullableTypeSymbol*>(leftType)->get_underlaying_type();

	std::int32_t entryDepth = m_evalDepth;

	emit_converted(left);
	m_encoder.emit_duplicate();
	eval_push_type(leftType);

	m_encoder.emit_is_not_null();
	eval_pop();
	eval_push(sizeof(bool));

	std::size_t coalesceAt = mark_position();
	m_encoder.emit_jump_false(0);
	eval_pop();

	m_encoder.emit_assert_nonnull();
	eval_pop();
	eval_push_type(underlaying);



	std::size_t endAt = mark_position();
	m_encoder.emit_jump(0);

	patch_jump(coalesceAt);
	m_evalDepth = entryDepth + 1;
	m_encoder.emit_pop();
	eval_pop();

	emit_converted(right);
	patch_jump(endAt);
}

bool ByteCodeEmitter::emit_nullable_comparison(const BinaryExpressionSyntax* node, TokenType op)
{
	SemanticModel& model = get_model();
	const ExpressionSyntax* left = node->get_left();
	const ExpressionSyntax* right = node->get_right();

	StructSymbol* leftType = model.get_expression_type(left);
	StructSymbol* rightType = model.get_expression_type(right);
	bool leftIsNull = model.is_null_type(leftType);
	bool rightIsNull = model.is_null_type(rightType);

	if (leftIsNull || rightIsNull)
	{
		if (leftIsNull && rightIsNull)
		{
			m_encoder.emit_load_const_bool(op == TokenType::EqualsOperator);
			eval_push(sizeof(bool));
			return true;
		}

		const ExpressionSyntax* valueSide = leftIsNull ? right : left;
		StructSymbol* valueType = leftIsNull ? rightType : leftType;

		if (valueType != nullptr && valueType->get_kind() == SyntaxKind::NullableType)
		{
			emit_converted(valueSide);
			m_encoder.emit_is_not_null();
			eval_pop();
			eval_push(sizeof(bool));

			if (op == TokenType::EqualsOperator)
				m_encoder.emit_logical_not();

			return true;
		}

		if ((valueType == nullptr) || !model.is_reference_shaped(valueType))
			return false;

		std::int32_t entryDepth = m_evalDepth;
		emit_converted(valueSide);

		std::size_t nullAt = mark_position();
		m_encoder.emit_branch_null(0);
		eval_pop();

		m_encoder.emit_load_const_bool(op == TokenType::NotEqualsOperator);
		eval_push(sizeof(bool));

		std::size_t endAt = mark_position();
		m_encoder.emit_jump(0);

		patch_jump(nullAt);
		m_evalDepth = entryDepth;
		m_encoder.emit_load_const_bool(op == TokenType::EqualsOperator);
		eval_push(sizeof(bool));

		patch_jump(endAt);
		return true;
	}

	bool leftNullable = leftType != nullptr && leftType->get_kind() == SyntaxKind::NullableType;
	bool rightNullable = rightType != nullptr && rightType->get_kind() == SyntaxKind::NullableType;

	if (leftNullable != rightNullable)
	{
		// the binder wrapped the plain side, so both operands are wrappers here
		const ExpressionSyntax* valueSide = leftNullable ? right : left;
		if (model.get_nullable_conversion(valueSide).kind != NullableConversionKind::WRAP)
			return false;
	}

	if (!leftNullable && !rightNullable)
		return false;

	emit_converted(left);
	emit_converted(right);

	m_encoder.emit_compare_equal();
	eval_pop(2);
	eval_push(sizeof(bool));

	if (op == TokenType::NotEqualsOperator)
		m_encoder.emit_logical_not();

	return true;
}

bool ByteCodeEmitter::emit_lifted_operator(const BinaryExpressionSyntax* node, TokenType op)
{
	SemanticModel& model = get_model();
	const ExpressionSyntax* left = node->get_left();
	const ExpressionSyntax* right = node->get_right();

	StructSymbol* leftType = model.get_expression_type(left);
	StructSymbol* rightType = model.get_expression_type(right);

	bool leftNullable = leftType != nullptr && leftType->get_kind() == SyntaxKind::NullableType;
	bool rightNullable = rightType != nullptr && rightType->get_kind() == SyntaxKind::NullableType;

	if (!leftNullable && !rightNullable)
		return false;

	StructSymbol* nullableType = leftNullable ? leftType : rightType;
	StructSymbol* underlaying = static_cast<NullableTypeSymbol*>(nullableType)->get_underlaying_type();
	StructSymbol* resultType = model.get_expression_type(node);

	bool arithmetic = is_binary_arithmetic_operator(op) || is_binary_bit_operator(op);
	bool relational = op == TokenType::GreaterOperator || op == TokenType::GreaterOrEqualsOperator;
	relational = relational || op == TokenType::LessOperator || op == TokenType::LessOrEqualsOperator;

	if (!arithmetic && !relational)
		return false;

	std::int32_t entryDepth = m_evalDepth;

	emit_converted(left);
	m_encoder.emit_duplicate();
	eval_push_type(nullableType);

	m_encoder.emit_is_not_null();
	eval_pop();
	eval_push(sizeof(bool));

	std::size_t leftEmptyAt = mark_position();
	m_encoder.emit_jump_false(0);
	eval_pop();

	m_encoder.emit_assert_nonnull();
	eval_pop();
	eval_push_type(underlaying);

	emit_converted(right);
	m_encoder.emit_duplicate();
	eval_push_type(nullableType);

	m_encoder.emit_is_not_null();
	eval_pop();
	eval_push(sizeof(bool));

	std::size_t rightEmptyAt = mark_position();
	m_encoder.emit_jump_false(0);
	eval_pop();

	m_encoder.emit_assert_nonnull();
	eval_pop();
	eval_push_type(underlaying);

	bool emitted = arithmetic ? emit_arithmetic_op(op) : emit_relational_op(op);

	std::size_t endAt = mark_position();
	m_encoder.emit_jump(0);

	patch_jump(rightEmptyAt);
	m_evalDepth = entryDepth + 2;
	m_encoder.emit_pop();
	eval_pop();
	m_encoder.emit_pop();
	eval_pop();
	emit_empty_lifted_result(resultType, arithmetic);

	std::size_t rightEmptyEndAt = mark_position();
	m_encoder.emit_jump(0);

	patch_jump(leftEmptyAt);
	m_evalDepth = entryDepth + 1;
	m_encoder.emit_pop();
	eval_pop();
	emit_empty_lifted_result(resultType, arithmetic);

	patch_jump(rightEmptyEndAt);
	patch_jump(endAt);

	return emitted;
}

void ByteCodeEmitter::emit_empty_lifted_result(StructSymbol* resultType, bool arithmetic)
{
	if (arithmetic)
	{
		m_encoder.emit_load_const_null();
		eval_push_type(resultType);
		return;
	}

	m_encoder.emit_load_const_bool(false);
	eval_push(sizeof(bool));
}

bool ByteCodeEmitter::emit_relational_op(TokenType type)
{
	switch (type)
	{
		case TokenType::GreaterOperator: m_encoder.emit_compare_greater(); return true;
		case TokenType::GreaterOrEqualsOperator: m_encoder.emit_compare_greater_or_equal(); return true;
		case TokenType::LessOperator: m_encoder.emit_compare_less(); return true;
		case TokenType::LessOrEqualsOperator: m_encoder.emit_compare_less_or_equal(); return true;
		default: return false;
	}
}

void ByteCodeEmitter::visit_binary_expression(const BinaryExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	TokenType op = node->get_operator_token().get_type();
	OperatorSymbol* overload = lookup_symbol<OperatorSymbol>(node);
	if (overload != nullptr)
	{
		StructSymbol* ownerType = owner_type_of(overload);
		StructSymbol* leftType = get_model().get_expression_type(node->get_left());
		StructSymbol* rightType = get_model().get_expression_type(node->get_right());
		StructSymbol* receiverType = ownerType;
		if (leftType != nullptr && leftType->get_kind() == SyntaxKind::GenericType
			&& static_cast<GenericTypeSymbol*>(leftType)->get_underlaying_type() == ownerType)
			receiverType = leftType;
		else if (rightType != nullptr && rightType->get_kind() == SyntaxKind::GenericType
			&& static_cast<GenericTypeSymbol*>(rightType)->get_underlaying_type() == ownerType)
			receiverType = rightType;

		StructSymbol* resultType = get_model().get_expression_type(node);
		if (resultType == nullptr)
			resultType = overload->get_return_type();

		node->get_right()->accept(*this);
		node->get_left()->accept(*this);

		emit_call_method(overload, ReturnSlotSentinel, resultType, node, receiverType);
		eval_pop(2);
		eval_push_type(resultType);
		return;
	}

	if (is_assignment_token(op))
	{
		if (op == TokenType::AssignOperator)
			emit_assignment(node);
		else
			emit_compound_assignment(node, compound_arithmetic(op));

		return;
	}

	if (op == TokenType::NullCoalescingOperator)
	{
		emit_nullable_coalesce(node);
		return;
	}

	bool equality = op == TokenType::EqualsOperator || op == TokenType::NotEqualsOperator;
	if (equality && emit_nullable_comparison(node, op))
		return;

	if (emit_lifted_operator(node, op))
		return;

	StructSymbol* leftExprType = get_model().get_expression_type(node->get_left());
	bool isBoolean = leftExprType == get_symbol_table().get_boolean_primitive();

	if ((op == TokenType::AndOperator || op == TokenType::OrOperator) && isBoolean)
	{
		node->get_left()->accept(*this);
		m_encoder.emit_duplicate();
		eval_push(sizeof(bool));

		std::size_t endAt = 0;
		if (op == TokenType::AndOperator)
			endAt = m_encoder.emit_jump_false_fused(0);
		else
		{
			endAt = mark_position();
			m_encoder.emit_jump_true(0);
		}

		eval_pop();
		m_encoder.emit_pop();
		eval_pop();

		node->get_right()->accept(*this);
		patch_jump(endAt);
		return;
	}

	if ((op == TokenType::PowOperator) && leftExprType != nullptr && leftExprType->get_kind() == SyntaxKind::EnumDeclaration)
	{
		StructSymbol* rightExprType = get_model().get_expression_type(node->get_right());

		node->get_left()->accept(*this);
		node->get_right()->accept(*this);

		std::uint16_t temp = allocate_temporary(leftExprType, PlacementVerdict::Stack);
		m_encoder.emit_duplicate();
		eval_push_type(rightExprType);
		m_encoder.emit_store_local(temp);
		eval_pop();
		m_encoder.emit_math_and();
		eval_pop();
		m_encoder.emit_load_local(temp);
		eval_push_type(rightExprType);
		m_encoder.emit_compare_equal();
		eval_pop();
		return;
	}

	if ((op == TokenType::SubOperator) && leftExprType != nullptr && leftExprType->get_kind() == SyntaxKind::EnumDeclaration)
	{
		node->get_left()->accept(*this);
		m_encoder.emit_load_const_int64(-1);
		eval_push(sizeof(std::int64_t));
		node->get_right()->accept(*this);
		m_encoder.emit_math_sub();
		eval_pop();
		m_encoder.emit_math_and();
		eval_pop();
		return;
	}

	node->get_left()->accept(*this);
	node->get_right()->accept(*this);

	switch (op)
	{
		case TokenType::EqualsOperator: m_encoder.emit_compare_equal(); break;
		case TokenType::NotEqualsOperator: m_encoder.emit_compare_not_equal(); break;
		case TokenType::GreaterOperator: m_encoder.emit_compare_greater(); break;
		case TokenType::GreaterOrEqualsOperator: m_encoder.emit_compare_greater_or_equal(); break;
		case TokenType::LessOperator: m_encoder.emit_compare_less(); break;
		case TokenType::LessOrEqualsOperator: m_encoder.emit_compare_less_or_equal(); break;

		default:
		{
			if (!emit_arithmetic_op(op))
			{
				unsupported(node, L"bitwise operators");
				m_encoder.emit_pop();
				eval_pop();
				return;
			}

			break;
		}
	}

	eval_pop();
}

bool ByteCodeEmitter::emit_arithmetic_op(TokenType type)
{
	switch (type)
	{
		case TokenType::AddOperator: m_encoder.emit_math_add(); return true;
		case TokenType::SubOperator: m_encoder.emit_math_sub(); return true;
		case TokenType::MultOperator: m_encoder.emit_math_mult(); return true;
		case TokenType::DivOperator: m_encoder.emit_math_div(); return true;
		case TokenType::ModOperator: m_encoder.emit_math_mod(); return true;
		case TokenType::PowOperator: m_encoder.emit_math_pow(); return true;
		case TokenType::LeftShiftOperator: m_encoder.emit_math_shl(); return true;
		case TokenType::RightShiftOperator: m_encoder.emit_math_shr(); return true;
		case TokenType::PipeOperator:
		case TokenType::OrOperator: m_encoder.emit_math_or(); return true;
		case TokenType::AmpersandOperator:
		case TokenType::AndOperator: m_encoder.emit_math_and(); return true;
		default: return false;
	}
}

void ByteCodeEmitter::visit_unary_expression(const UnaryExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	TokenType op = node->get_operator_token().get_type();
	if (op == TokenType::TryKeyword)
	{
		node->get_operand()->accept(*this);
		return;
	}

	OperatorSymbol* overload = lookup_symbol<OperatorSymbol>(node);
	if (overload != nullptr)
	{
		StructSymbol* operandType = get_model().get_expression_type(node->get_operand());
		StructSymbol* ownerType = owner_type_of(overload);
		StructSymbol* receiverType = (operandType != nullptr && operandType->get_kind() == SyntaxKind::GenericType
			&& static_cast<GenericTypeSymbol*>(operandType)->get_underlaying_type() == ownerType)
			? operandType
			: ownerType;

		StructSymbol* resultType = get_model().get_expression_type(node);
		if (resultType == nullptr)
			resultType = overload->get_return_type();

		if (op == TokenType::IncrementOperator || op == TokenType::DecrementOperator)
		{
			const ExpressionSyntax* operand = node->get_operand();
			SyntaxSymbol* bound = is_identifier_target(operand) ? get_symbol_table().lookup_symbol(operand) : nullptr;
			std::optional<std::uint16_t> slot;
			if (bound != nullptr && (bound->get_kind() == SyntaxKind::VariableStatement || bound->get_kind() == SyntaxKind::Parameter))
				slot = slot_of(bound);

			if (slot.has_value())
			{
				const bool postfix = node->get_is_postfix();
				m_encoder.emit_load_local(*slot);
				eval_push_type(operandType);

				if (postfix)
				{
					m_encoder.emit_duplicate();
					eval_push_type(operandType);
				}

				emit_call_method(overload, ReturnSlotSentinel, resultType, node, receiverType);
				eval_pop(1);
				eval_push_type(resultType);

				if (!postfix)
				{
					m_encoder.emit_duplicate();
					eval_push_type(resultType);
				}

				m_encoder.emit_store_local(*slot);
				eval_pop(1);
				return;
			}
		}

		node->get_operand()->accept(*this);
		emit_call_method(overload, ReturnSlotSentinel, resultType, node, receiverType);
		eval_pop(1);
		eval_push_type(resultType);
		return;
	}

	if (op == TokenType::NotOperator)
	{
		node->get_operand()->accept(*this);
		m_encoder.emit_logical_not();
		return;
	}

	if (op == TokenType::AddOperator)
	{
		node->get_operand()->accept(*this);
		return;
	}

	if (op == TokenType::SubOperator)
	{
		if (node->get_operand() != nullptr && node->get_operand()->get_kind() == SyntaxKind::LiteralExpression)
		{
			const LiteralExpressionSyntax* literal = static_cast<const LiteralExpressionSyntax*>(node->get_operand());
			if (literal->get_literal().get_type() == TokenType::NumberLiteral)
			{
				LiteralSymbol* symbol = lookup_symbol<LiteralSymbol>(literal);
				if (symbol != nullptr && symbol->get_bound_type() != nullptr)
				{
					const std::int64_t value = symbol->get_integer_value();
					if (value != (std::numeric_limits<std::int64_t>::min)())
					{
						emit_number_constant(-value, symbol->get_bound_type());
						return;
					}
				}
			}
		}

		node->get_operand()->accept(*this);
		m_encoder.emit_math_negative();
		return;
	}

	if (op == TokenType::IncrementOperator || op == TokenType::DecrementOperator)
	{
		bool increment = op == TokenType::IncrementOperator;
		const ExpressionSyntax* operand = node->get_operand();

		if (!is_identifier_target(operand))
		{
			unsupported(node, L"incrementing non-variable targets");
			return;
		}

		SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node->get_operand());

		std::optional<std::uint16_t> slot;
		if (bound != nullptr && (bound->get_kind() == SyntaxKind::VariableStatement || bound->get_kind() == SyntaxKind::Parameter))
			slot = slot_of(bound);

		if (!slot.has_value())
		{
			unsupported(node, L"incrementing non-variable targets");
			return;
		}

		bool postfix = node->get_is_postfix();
		m_encoder.emit_load_local(*slot);
		eval_push(sizeof(std::int64_t));

		if (postfix)
		{
			m_encoder.emit_duplicate();
			eval_push(sizeof(std::int64_t));
		}

		m_encoder.emit_load_const_int8(1);
		eval_push(sizeof(std::int64_t));

		if (increment)
			m_encoder.emit_math_add();
		else
			m_encoder.emit_math_sub();

		eval_pop();

		if (!postfix)
		{
			m_encoder.emit_duplicate();
			eval_push(sizeof(std::int64_t));
		}

		m_encoder.emit_store_local(*slot);
		eval_pop();
		return;
	}

	unsupported(node, L"this unary operator");
}

void ByteCodeEmitter::visit_member_access_expression(const MemberAccessExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	// only a binder-bound access operator makes this a dynamic access
	SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node);
	if (bound != nullptr && bound->get_kind() == SyntaxKind::OperatorDeclaration)
	{
		emit_dynamic_access(node, node->get_previous(), node->get_identifier());
		return;
	}

	emit_identifier_load(node, node->get_previous());
}

void ByteCodeEmitter::visit_qualified_name_type(const QualifiedNameTypeSyntax* node)
{
	if (node == nullptr)
		return;

	// only a binder-bound access operator makes this a dynamic access
	SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node);
	if (bound != nullptr && bound->get_kind() == SyntaxKind::OperatorDeclaration)
	{
		emit_dynamic_access(node, node->get_left(), node->get_identifier());
		return;
	}

	if (bound != nullptr && bound->get_kind() == SyntaxKind::DelegateType)
		emit_identifier_load(node, nullptr);
}

void ByteCodeEmitter::visit_identifier_name_type(const IdentifierNameTypeSyntax* node)
{
	if (node == nullptr)
		return;

	emit_identifier_load(node, nullptr);
}

bool ByteCodeEmitter::is_identifier_target(const ExpressionSyntax* expression)
{
	if (expression == nullptr)
		return false;

	SyntaxKind kind = expression->get_kind();
	return kind == SyntaxKind::MemberAccessExpression || kind == SyntaxKind::IdentifierNameType;
}

void ByteCodeEmitter::emit_identifier_load(const SyntaxNode* node, const ExpressionSyntax* previous)
{
	SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node);
	if (bound == nullptr)
	{
		if (previous != nullptr)
			return;

		return;
	}

	if (bound->get_kind() == SyntaxKind::DelegateType)
	{
		DelegateTypeSymbol* delegateType = static_cast<DelegateTypeSymbol*>(bound);
		const SyntaxSymbol* parent = delegateType->get_parent();
		if (parent != nullptr && parent->get_kind() == SyntaxKind::FunctionDeclaration)
		{
			MethodSymbol* target = static_cast<MethodSymbol*>(const_cast<SyntaxSymbol*>(parent));
			if (target->get_linking() != LINK_STATIC)
			{
				unsupported(node, L"instance method delegates");
				return;
			}

			m_encoder.emit_new_delegate(delegateType, target);
			eval_push(sizeof(void*));
			return;
		}
	}

	if (bound->is_type())
		return;

	SyntaxKind kind = bound->get_kind();
	switch (kind)
	{
		case SyntaxKind::VariableStatement:
		case SyntaxKind::Parameter:
		{
			std::optional<std::uint16_t> slot = slot_of(bound);
			if (slot.has_value())
			{
				StructSymbol* valueType = nullptr;
				if (kind == SyntaxKind::VariableStatement)
					valueType = static_cast<VariableSymbol*>(bound)->get_type();
				else
					valueType = static_cast<ParameterSymbol*>(bound)->get_type();

				m_encoder.emit_load_local(*slot);
				eval_push_type(valueType);
				return;
			}

			// the slot is absent from this method's frame: the reference
			// belongs to an enclosing method and resolves to a capture box field
			FieldSymbol* captureField = capture_field_of(bound);
			if (captureField != nullptr)
			{
				emit_instance_field_load(captureField, nullptr);
				return;
			}

			unsupported(node, L"lambda captures");
			return;
		}

		case SyntaxKind::FieldDeclaration:
		{
			FieldSymbol* field = static_cast<FieldSymbol*>(bound);
			if (field->get_is_enum_value())
			{
				m_encoder.emit_load_enum_field(field);
				eval_push(sizeof(std::int64_t));
				return;
			}

			if (field->get_linking() == LINK_STATIC)
			{
				m_encoder.emit_load_static_field(field);
				eval_push_type(field->get_return_type());
				return;
			}

			emit_instance_field_load(field, previous);
			return;
		}

		case SyntaxKind::PropertyDeclaration:
		{
			PropertySymbol* property = static_cast<PropertySymbol*>(bound);
			MethodSymbol* getter = property->get_getter();

			if (getter == nullptr)
			{
				unsupported(node, L"property without a getter");
				return;
			}

			StructSymbol* receiverType = (previous == nullptr) ? nullptr : get_model().get_expression_type(previous);

			bool isStatic = (getter->get_linking() == LINK_STATIC) || (property->get_linking() == LINK_STATIC);
			if (!isStatic)
			{
				if (previous != nullptr)
					emit_receiver(previous);
				else
				{
					m_encoder.emit_load_local(0);
					eval_push(sizeof(void*));
				}
			}

			// the binder's expression type carries the substituted value type;
			// the open declared type can still be a type parameter
			StructSymbol* valueType = get_model().get_expression_type(static_cast<const ExpressionSyntax*>(node));

			emit_call_method(getter, ReturnSlotSentinel, valueType, node, receiverType);

			if (!isStatic)
				eval_pop();

			eval_push_type((valueType == nullptr) ? getter->get_return_type() : valueType);
			return;
		}

		default:
		{
			unsupported(node, L"this member access expression");
			return;
		}
	}
}

void ByteCodeEmitter::emit_instance_field_load(FieldSymbol* field, const ExpressionSyntax* previous)
{
	if (previous != nullptr)
		emit_receiver(previous);
	else
	{
		m_encoder.emit_load_local(0);
		eval_push(sizeof(void*));
	}

	m_encoder.emit_load_field(field_slot_index(field));
	eval_push(payload_of(field->get_return_type()));
	eval_pop();
}

void ByteCodeEmitter::emit_dynamic_access(const SyntaxNode* node, const ExpressionSyntax* previous, SyntaxToken memberName)
{
	OperatorSymbol* accessOperator = lookup_symbol<OperatorSymbol>(node);
	if (accessOperator == nullptr)
		return;

	MethodSymbol* target = accessOperator;
	if (target == nullptr)
		return;

	m_encoder.emit_load_const_string_view(memberName.get_lexeme());
	eval_push_type(get_symbol_table().get_string_primitive());

	bool instance = target->get_linking() != LINK_STATIC;
	if (instance)
	{
		if (previous != nullptr)
			emit_receiver(previous);
		else
		{
			m_encoder.emit_load_local(0);
			eval_push(sizeof(void*));
		}
	}

	emit_call_method(target);
	eval_pop(instance ? 2 : 1);

	StructSymbol* valueType = get_model().get_expression_type(gmt::as<const ExpressionSyntax>(node));
	eval_push_type(valueType != nullptr ? valueType : target->get_return_type());
}

FieldSymbol* ByteCodeEmitter::capture_field_of(SyntaxSymbol* bound) const
{
	if (m_generatingFor == nullptr)
		return nullptr;

	const gmt::vector<SyntaxSymbol*>* captures = m_pragmatic.get_lambda_captures(m_generatingFor);
	if (captures == nullptr)
		return nullptr;

	const SyntaxSymbol* parent = m_generatingFor->get_parent();
	if ((parent == nullptr) || !parent->is_type())
		return nullptr;

	StructSymbol* captureBox = gmt::as<StructSymbol>(parent);
	for (std::size_t i = 0; i < captures->size() && i < captureBox->fields.size(); ++i)
	{
		if ((*captures)[i] == bound)
			return captureBox->fields[i];
	}

	return nullptr;
}

void ByteCodeEmitter::emit_receiver(const ExpressionSyntax* receiver)
{
	if (receiver == nullptr)
		return;

	receiver->accept(*this);

	StructSymbol* receiverType = get_model().get_expression_type(receiver);
	if (receiverType == nullptr)
		return;

	if (receiverType->get_kind() != SyntaxKind::NullableType)
		return;

	StructSymbol* underlaying = static_cast<NullableTypeSymbol*>(receiverType)->get_underlaying_type();
	m_encoder.emit_assert_nonnull();
	eval_pop();
	eval_push_type(underlaying);
}

void ByteCodeEmitter::emit_converted(const ExpressionSyntax* expression)
{
	if (expression == nullptr)
		return;

	expression->accept(*this);

	NullableConversion conversion = get_model().get_nullable_conversion(expression);
	StructSymbol* targetType = conversion.targetType;

	switch (conversion.kind)
	{
		case NullableConversionKind::WRAP:
			break;

		case NullableConversionKind::DEFAULT:
		{
			m_encoder.emit_pop();
			eval_pop();
			m_encoder.emit_load_const_null();
			eval_push_type(targetType);
			break;
		}

		case NullableConversionKind::UNWRAP:
		{
			m_encoder.emit_assert_nonnull();
			eval_pop();
			eval_push_type(targetType);
			break;
		}

		default:
			break;
	}
}

void ByteCodeEmitter::emit_arguments_reversed(const ArgumentsListSyntax* arguments)
{
	if (arguments == nullptr)
		return;

	std::span<ArgumentSyntax* const> list = arguments->get_arguments();
	for (std::size_t i = list.size(); i-- > 0;)
	{
		const ArgumentSyntax* argument = list[i];
		if ((argument->get_expression() == nullptr))
			continue;

		emit_converted(argument->get_expression());
	}
}

bool ByteCodeEmitter::is_extension_call(MethodSymbol* method, const ExpressionSyntax* receiver, const ArgumentsListSyntax* arguments)
{
	if ((receiver == nullptr) || method->get_linking() != LINK_STATIC)
		return false;

	// the binder matches scope functions against the receiver prepended to
	// the argument list, so a bound static callee with one more parameter
	// than explicit arguments consumes the receiver as its first parameter
	StructSymbol* receiverType = get_model().get_expression_type(receiver);
	if (receiverType == nullptr)
		return false;

	std::size_t explicitArguments = arguments == nullptr ? 0 : arguments->get_arguments().size();
	return method->get_parameters().size() == explicitArguments + 1;
}

void ByteCodeEmitter::emit_method_call(MethodSymbol* method, const ExpressionSyntax* receiver, const ArgumentsListSyntax* arguments, [[maybe_unused]] bool receiverFirst, const InvokationExpressionSyntax* callSite)
{
	bool isStatic = method->get_linking() == LINK_STATIC;
	bool extension = is_extension_call(method, receiver, arguments);

	emit_arguments_reversed(arguments);

	std::size_t receiverEval = 0;
	if (!isStatic || extension)
	{
		if (receiver != nullptr)
			emit_receiver(receiver);
		else
		{
			m_encoder.emit_load_local(0);
			eval_push(sizeof(void*));
		}

		receiverEval = 1;
	}

	bool isAsync = method->get_is_async();
	StructSymbol* receiverType = (receiver != nullptr) ? get_model().get_expression_type(receiver) : nullptr;
	StructSymbol* resultType = (callSite != nullptr) ? get_model().get_expression_type(callSite) : nullptr;

	if (resultType == nullptr)
	{
		resultType = method->get_return_type();
		if (receiverType != nullptr && resultType != nullptr && get_model().contains_type_parameter(resultType))
		{
			StructSymbol* unwrappedReceiver = receiverType;
			while (unwrappedReceiver != nullptr && unwrappedReceiver->get_kind() == SyntaxKind::NullableType)
				unwrappedReceiver = static_cast<NullableTypeSymbol*>(unwrappedReceiver)->get_underlaying_type();

			if (unwrappedReceiver != nullptr && unwrappedReceiver->get_kind() == SyntaxKind::GenericType)
				resultType = get_model().substitute_type(resultType, static_cast<GenericTypeSymbol*>(unwrappedReceiver));
		}

		if (isAsync)
			resultType = get_model().get_async_call_type(resultType);
	}

	bool hasResult = isAsync || (resultType != nullptr && resultType != get_symbol_table().get_void_primitive());
	std::uint16_t returnSlot = ReturnSlotSentinel;
	if (hasResult)
	{
		const TypeShape* resultShape = shape_of(resultType);
		const bool discarded = (callSite != nullptr) && (callSite == m_discardedCall);
		PlacementVerdict verdict = discarded || (resultShape != nullptr && !resultShape->is_reference())
			? PlacementVerdict::Stack
			: PlacementVerdict::Heap;
		returnSlot = allocate_temporary(resultType, verdict);
		if (discarded && returns_fresh_owned_value(method, receiverType))
			emit_temp_release(returnSlot, resultType);
	}

	emit_call_method(method, returnSlot, resultType, callSite, receiverType);

	std::size_t argumentCount = method->get_parameters().size() + (extension ? 0 : receiverEval);
	eval_pop(argumentCount);

	if (hasResult)
		eval_push_type(resultType);
}

void ByteCodeEmitter::emit_method_call_into(MethodSymbol* method, const ExpressionSyntax* receiver, const ArgumentsListSyntax* arguments, std::uint16_t slot, const InvokationExpressionSyntax* callSite)
{
	bool isStatic = method->get_linking() == LINK_STATIC;
	bool extension = is_extension_call(method, receiver, arguments);

	emit_arguments_reversed(arguments);

	std::size_t receiverEval = 0;
	if (!isStatic || extension)
	{
		if (receiver != nullptr)
			emit_receiver(receiver);
		else
		{
			m_encoder.emit_load_local(0);
			eval_push(sizeof(void*));
		}

		receiverEval = 1;
	}

	StructSymbol* receiverType = (receiver != nullptr) ? get_model().get_expression_type(receiver) : nullptr;
	emit_type_arguments_for_call(callSite, method, receiverType);
	m_encoder.emit_call_method_into(method, slot);
	eval_pop(method->get_parameters().size() + (extension ? 0 : receiverEval));
}

bool ByteCodeEmitter::returns_fresh_owned_value(MethodSymbol* method, StructSymbol* receiverType)
{
	if (method == nullptr || method->get_is_async())
		return false;

	MethodSymbol* resolved = method;
	if (resolved->get_is_virtual() && receiverType != nullptr)
	{
		StructSymbol* concreteReceiver = receiverType;
		while (concreteReceiver != nullptr && concreteReceiver->get_kind() == SyntaxKind::NullableType)
			concreteReceiver = static_cast<NullableTypeSymbol*>(concreteReceiver)->get_underlaying_type();

		if (concreteReceiver != nullptr && concreteReceiver->get_kind() != SyntaxKind::InterfaceDeclaration)
		{
			MethodSymbol* implementation = get_model().find_interface_implementation(concreteReceiver, resolved);
			if (implementation != nullptr)
				resolved = implementation;
		}
	}

	if (resolved->get_is_virtual())
		return false;

	const CallingConvention convention = resolved->get_calling_convention();
	if (convention == CallingConvention::NativeSync
		|| convention == CallingConvention::NativeAsync
		|| convention == CallingConvention::CDecl)
	{
		// Native bodies are opaque: a native returning a droppable type may hand back
		// `this` (RETURNED_ALIAS), a container element (e.g. List.get), or a cached
		// object. Leaving the heap temporary to the collector avoids premature drop.
		return false;
	}

	const SinkSummary summary = m_pragmatic.get_sink_summary(resolved);
	return summary.computed && summary.returnAliases.empty();
}

MethodSymbol* ByteCodeEmitter::into_call_method(const ExpressionSyntax* expression)
{
	if ((expression == nullptr) || expression->get_kind() != SyntaxKind::InvokationExpression)
		return nullptr;

	const InvokationExpressionSyntax* invokation = static_cast<const InvokationExpressionSyntax*>(expression);
	SyntaxSymbol* bound = get_symbol_table().lookup_symbol(invokation);

	if ((bound == nullptr) || !bound->is_method())
		return nullptr;

	MethodSymbol* method = static_cast<MethodSymbol*>(bound);

	const SyntaxSymbol* parent = method->get_parent();
	if (parent != nullptr && parent->get_kind() == SyntaxKind::InterfaceDeclaration)
		return nullptr;

	StructSymbol* returnType = get_model().get_expression_type(invokation);
	if (returnType == nullptr)
		returnType = method->get_return_type();

	if (returnType == nullptr || get_model().contains_type_parameter(returnType))
		return nullptr;

	// async calls hand back a Task wrapper, never the plain declared result,
	// so they can never be written into a caller slot of the plain type
	if (method->get_is_async())
		return nullptr;

	SyntaxKind returnKind = returnType->get_kind();
	if (returnKind != SyntaxKind::StructDeclaration && returnKind != SyntaxKind::GenericType)
		return nullptr;

	return method;
}

void ByteCodeEmitter::visit_invokation_expression(const InvokationExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	// direct callee expression form: (callee)(arguments)
	if (node->get_identifier().get_type() == TokenType::Unknown && !(node->get_previous() == nullptr))
	{
		StructSymbol* calleeType = get_model().get_expression_type(node->get_previous());
		DelegateTypeSymbol* delegateType = unwrap_delegate_type(calleeType);

		if (delegateType == nullptr)
		{
			unsupported(node, L"invoking a non-delegate expression");
			return;
		}

		GenericTypeSymbol* instantiation = calleeType->get_kind() == SyntaxKind::GenericType
			? static_cast<GenericTypeSymbol*>(calleeType)
			: nullptr;

		emit_arguments_reversed(node->get_arguments());
		emit_receiver(node->get_previous());

		m_encoder.emit_call_delegate(delegateType);

		std::size_t argumentCount = delegateType->get_parameters().size() + 1;
		eval_pop(argumentCount);
		eval_push_type(get_model().substitute_type(delegateType->get_return_type(), instantiation));
		return;
	}

	SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node);
	if (bound == nullptr)
		return;

	if (bound->is_method())
	{
		MethodSymbol* method = static_cast<MethodSymbol*>(bound);
		emit_method_call(method, node->get_previous(), node->get_arguments(), false, node);
		return;
	}

	// delegate invocation through a variable, parameter or field
	SyntaxKind kind = bound->get_kind();
	StructSymbol* holderType = nullptr;

	if (kind == SyntaxKind::VariableStatement)
		holderType = static_cast<VariableSymbol*>(bound)->get_type();
	else if (kind == SyntaxKind::Parameter)
		holderType = static_cast<ParameterSymbol*>(bound)->get_type();
	else if (kind == SyntaxKind::FieldDeclaration)
		holderType = static_cast<FieldSymbol*>(bound)->get_return_type();

	DelegateTypeSymbol* delegateType = unwrap_delegate_type(holderType);

	if (delegateType == nullptr)
	{
		unsupported(node, L"this call expression");
		return;
	}

	// the callee value loads like a member access over the same name, on top
	emit_arguments_reversed(node->get_arguments());

	if (kind == SyntaxKind::FieldDeclaration)
	{
		FieldSymbol* field = static_cast<FieldSymbol*>(bound);
		if (field->get_linking() == LINK_STATIC)
		{
			m_encoder.emit_load_static_field(field);
			eval_push(sizeof(void*));
		}
		else
		{
			if (!(node->get_previous() == nullptr))
				emit_receiver(node->get_previous());
			else
			{
				m_encoder.emit_load_local(0);
				eval_push(sizeof(void*));
			}

			m_encoder.emit_load_field(field_slot_index(field));
			eval_push(sizeof(void*));
			eval_pop();
		}
	}
	else
	{
		std::optional<std::uint16_t> slot = slot_of(bound);
		if (!slot.has_value())
		{
			unsupported(node, L"unresolved delegate callee");
			return;
		}

		m_encoder.emit_load_local(*slot);
		eval_push(sizeof(void*));
	}

	m_encoder.emit_call_delegate(delegateType);

	GenericTypeSymbol* instantiation = holderType != nullptr && holderType->get_kind() == SyntaxKind::GenericType
		? static_cast<GenericTypeSymbol*>(holderType)
		: nullptr;

	std::size_t argumentCount = delegateType->get_parameters().size() + 1;
	eval_pop(argumentCount);
	eval_push_type(get_model().substitute_type(delegateType->get_return_type(), instantiation));
}

void ByteCodeEmitter::visit_indexator_expression(const IndexatorExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	IndexatorSymbol* indexator = lookup_symbol<IndexatorSymbol>(node);
	if (indexator != nullptr)
	{
		MethodSymbol* getter = indexator->get_getter();
		if (getter == nullptr)
		{
			unsupported(node, L"indexer without a getter");
			return;
		}

		StructSymbol* receiverType = (node->get_previous() == nullptr) ? nullptr : get_model().get_expression_type(node->get_previous());

		emit_arguments_reversed(node->get_arguments());
		if (!(node->get_previous() == nullptr))
			emit_receiver(node->get_previous());
		else
		{
			m_encoder.emit_load_local(0);
			eval_push(sizeof(void*));
		}

		StructSymbol* valueType = get_model().get_expression_type(node);

		emit_call_method(getter, ReturnSlotSentinel, valueType, node, receiverType);

		std::size_t argumentCount = indexator->get_parameters().size() + 1;
		eval_pop(argumentCount);

		eval_push_type((valueType == nullptr) ? getter->get_return_type() : valueType);
		return;
	}

	// array element access
	emit_receiver(node->get_previous());

	std::span<ArgumentSyntax* const> arguments = node->get_arguments()->get_arguments();
	if (!arguments.empty())
		arguments.front()->get_expression()->accept(*this);

	m_encoder.emit_load_array_element();
	eval_pop();
}

void ByteCodeEmitter::visit_is_expression(const IsExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* targetType = nullptr;
	if (!(node->get_target_type() == nullptr))
	{
		SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node->get_target_type());
		if (bound != nullptr && bound->is_type())
			targetType = static_cast<StructSymbol*>(bound);
	}

	if (targetType == nullptr)
		targetType = get_model().get_expression_type(node);

	node->get_expression()->accept(*this);
	m_encoder.emit_is_instance(targetType);
	eval_pop();
	eval_push(sizeof(bool));
}

void ByteCodeEmitter::visit_cast_expression(const CastExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* targetType = nullptr;
	if (!(node->get_target_type() == nullptr))
	{
		SyntaxSymbol* bound = get_symbol_table().lookup_symbol(node->get_target_type());
		if (bound != nullptr && bound->is_type())
			targetType = static_cast<StructSymbol*>(bound);
	}

	StructSymbol* sourceType = get_model().get_expression_type(node->get_expression());

	OperatorSymbol* conversion = lookup_symbol<OperatorSymbol>(node);
	if (conversion != nullptr)
	{
		StructSymbol* ownerType = owner_type_of(conversion);
		StructSymbol* receiverType = ownerType;
		if (sourceType != nullptr && sourceType->get_kind() == SyntaxKind::GenericType && static_cast<GenericTypeSymbol*>(sourceType)->get_underlaying_type() == ownerType)
			receiverType = sourceType;
		else if (targetType != nullptr && targetType->get_kind() == SyntaxKind::GenericType && static_cast<GenericTypeSymbol*>(targetType)->get_underlaying_type() == ownerType)
			receiverType = targetType;

		emit_converted(node->get_expression());
		emit_call_method(conversion, ReturnSlotSentinel, targetType, node, receiverType);
		eval_pop(1);
		eval_push_type(targetType != nullptr ? targetType : conversion->get_return_type());
		return;
	}

	bool targetNullable = targetType != nullptr && targetType->get_kind() == SyntaxKind::NullableType;
	bool sourceNullable = sourceType != nullptr && sourceType->get_kind() == SyntaxKind::NullableType;

	StructSymbol* targetBase = targetType;
	while (targetBase != nullptr && targetBase->get_kind() == SyntaxKind::NullableType)
		targetBase = static_cast<NullableTypeSymbol*>(targetBase)->get_underlaying_type();

	StructSymbol* sourceBase = sourceType;
	while (sourceBase != nullptr && sourceBase->get_kind() == SyntaxKind::NullableType)
		sourceBase = static_cast<NullableTypeSymbol*>(sourceBase)->get_underlaying_type();

	node->get_expression()->accept(*this);

	if (targetNullable && get_model().is_null_type(sourceType))
	{
		m_encoder.emit_pop();
		eval_pop();
		m_encoder.emit_load_const_null();
		eval_push_type(targetType);
		return;
	}

	const bool targetIsScalarConversion = targetBase != nullptr
		&& !get_model().is_reference_shaped(targetBase)
		&& (get_model().is_primitive_type(targetBase) || targetBase->get_kind() == SyntaxKind::EnumDeclaration);

	const bool staticallyAssignable = targetBase != nullptr && sourceBase != nullptr
		&& get_model().is_assignable_to(targetBase, sourceBase);

	if (staticallyAssignable)
	{
		if (sourceNullable && !targetNullable)
			m_encoder.emit_assert_nonnull();

		if (targetIsScalarConversion && !SemanticModel::are_types_equal(targetBase, sourceBase))
			m_encoder.emit_cast_primitive(targetBase);

		eval_pop();
		eval_push_type(targetType);
		return;
	}

	if (targetIsScalarConversion)
	{
		if (sourceNullable && !targetNullable)
			m_encoder.emit_assert_nonnull();

		m_encoder.emit_cast_primitive(targetBase);
		eval_pop();
		eval_push_type(targetType);
		return;
	}

	if (targetNullable)
	{
		m_encoder.emit_cast_as(targetBase);
	}
	else
	{
		if (sourceNullable)
			m_encoder.emit_assert_nonnull();

		m_encoder.emit_cast(targetBase);
	}

	eval_pop();
	eval_push_type(targetType);
}

void ByteCodeEmitter::visit_if_expression(const IfExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	node->get_condition()->accept(*this);
	eval_pop();

	std::size_t elseAt = m_encoder.emit_jump_false_fused(0);

	std::int32_t armDepth = m_evalDepth;
	emit_converted(node->get_then_expression());

	std::size_t endAt = mark_position();
	m_encoder.emit_jump(0);

	patch_jump(elseAt);
	m_evalDepth = armDepth;

	emit_converted(node->get_else_expression());
	patch_jump(endAt);
}

void ByteCodeEmitter::visit_await_expression(const AwaitExpressionSyntax* node)
{
	if (node == nullptr || node->get_expression() == nullptr)
		return;

	node->get_expression()->accept(*this);

	m_encoder.emit_await();
	eval_pop();

	StructSymbol* resultType = get_model().get_expression_type(node);
	if (resultType != nullptr && resultType != get_symbol_table().get_void_primitive())
		eval_push_type(resultType);
}

void ByteCodeEmitter::visit_range_expression(const RangeExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	node->get_left()->accept(*this);
	node->get_right()->accept(*this);

	bool inclusive = node->get_operator_token().get_type() == TokenType::RangeInclusiveOperator;
	m_encoder.emit_load_const_bool(inclusive);
	eval_push(sizeof(bool));

	StructSymbol* rangeType = static_cast<StructSymbol*>(get_symbol_table().get_standard_type(StandardTypes::RangeEnumerable));
	m_encoder.emit_create_range(rangeType);
	eval_pop(3);
	eval_push(sizeof(void*));
}

void ByteCodeEmitter::visit_collection_expression(const CollectionExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	ArrayTypeSymbol* boundArray = lookup_symbol<ArrayTypeSymbol>(node);
	StructSymbol* elementType = (boundArray == nullptr) ? nullptr : boundArray->get_underlaying_type();
	if (elementType == nullptr)
	{
		unsupported(node, L"collection literal without an inferred element type");
		return;
	}

	std::span<ExpressionSyntax* const> values = node->get_values();
	for (ExpressionSyntax* value : values)
		emit_converted(value);

	ArrayTypeSymbol* arrayType = get_symbol_table().find_or_create_array_type(elementType, values.size());
	m_encoder.emit_new_array(arrayType);

	eval_pop(values.size());
	eval_push(sizeof(void*));
}

void ByteCodeEmitter::visit_object_creation_expression(const ObjectExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	// fixed-size array creation: new Type[size]
	if (!(node->get_array_size() == nullptr))
	{
		ArrayTypeSymbol* arrayType = lookup_symbol<ArrayTypeSymbol>(node);
		if (arrayType == nullptr)
		{
			unsupported(node, L"array creation without a resolved element type");
			return;
		}

		node->get_array_size()->accept(*this);
		m_encoder.emit_new_array_dynamic(arrayType);
		eval_pop();
		eval_push(sizeof(void*));
		return;
	}

	emit_object_construction(node, std::nullopt);
}

void ByteCodeEmitter::emit_object_construction(const ObjectExpressionSyntax* node, std::optional<std::uint16_t> directSlot)
{
	if (node == nullptr)
		return;

	SyntaxSymbol* boundSymbol = get_symbol_table().lookup_symbol(node);
	ConstructorSymbol* constructor = nullptr;
	if (boundSymbol != nullptr && boundSymbol->get_kind() == SyntaxKind::ConstructorDeclaration)
		constructor = static_cast<ConstructorSymbol*>(boundSymbol);

	StructSymbol* type = get_model().get_expression_type(node);
	if ((type == nullptr) && constructor != nullptr)
		type = gmt::as<StructSymbol>(constructor->get_parent());

	if (type == nullptr)
	{
		unsupported(node, L"object creation without a resolved type");
		return;
	}

	PlacementVerdict verdict = site_verdict(node);
	const bool openType = get_model().contains_type_parameter(type);
	bool direct = directSlot.has_value() && is_frame_storage(verdict) && !openType;

	if (is_frame_storage(verdict) && !openType && (direct || type->get_destructor() == nullptr))
	{
		std::uint16_t slot = direct ? *directSlot : allocate_temporary(type, verdict);
		if (!direct)
			emit_temp_release(slot, type);

		emit_arguments_reversed(node->get_arguments());

		m_encoder.emit_load_slot_addr(slot);
		eval_push(sizeof(void*));

		if (constructor != nullptr)
		{
			emit_call_method(constructor, ReturnSlotSentinel, nullptr, node, type);
			eval_pop(constructor->get_parameters().size() + 1);
		}

		if (!direct)
		{
			m_encoder.emit_load_slot_addr(slot);
			eval_push(sizeof(void*));
		}

		return;
	}

	std::uint16_t temp = allocate_temporary(type, PlacementVerdict::Heap);

	m_encoder.emit_alloc_heap(type);
	eval_push(sizeof(void*));
	m_encoder.emit_store_local(temp);
	eval_pop();

	emit_arguments_reversed(node->get_arguments());

	m_encoder.emit_load_local(temp);
	eval_push(sizeof(void*));

	if (constructor != nullptr)
	{
		emit_call_method(constructor, ReturnSlotSentinel, nullptr, node, type);
		eval_pop(constructor->get_parameters().size() + 1);
	}

	m_encoder.emit_load_local(temp);
	eval_push(sizeof(void*));
}

void ByteCodeEmitter::visit_lambda_expression(const LambdaExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	DelegateTypeSymbol* delegateType = lookup_symbol<DelegateTypeSymbol>(node);
	if (delegateType == nullptr)
		return;

	MethodSymbol* anonymousMethod = nullptr;
	if (!(node->get_parameters() == nullptr))
		anonymousMethod = lookup_symbol<MethodSymbol>(node->get_parameters());

	if (anonymousMethod == nullptr)
		return;

	const SyntaxSymbol* parent = anonymousMethod->get_parent();
	StructSymbol* captureBox = (parent == nullptr) || !parent->is_type() ? nullptr : gmt::as<StructSymbol>(parent);
	if (captureBox == nullptr)
		return;

	// capture boxes are concrete structs: a lambda whose signature or captures
	// mention a type parameter would need a generic capture box, which is not yet supported
	{
		bool typeParameterBound = get_model().contains_type_parameter(anonymousMethod->get_return_type());

		if (!typeParameterBound)
		{
			for (ParameterSymbol* parameter : anonymousMethod->get_parameters())
			{
				if (get_model().contains_type_parameter(parameter->get_type()))
				{
					typeParameterBound = true;
					break;
				}
			}
		}

		if (!typeParameterBound)
		{
			for (FieldSymbol* field : captureBox->fields)
			{
				if (get_model().contains_type_parameter(field->get_return_type()))
				{
					typeParameterBound = true;
					break;
				}
			}
		}

		if (typeParameterBound)
		{
			unsupported(node, L"lambdas with generic type-parameter signatures or captures");
			return;
		}
	}

	lambda_capture_checker checker(get_model(), get_diagnostics(), captureBox);
	if (!(node->get_body() == nullptr))
		node->get_body()->accept(checker);

	if (checker.get_captured())
	{
		unsupported(node, L"capturing instance members in a lambda");
		return;
	}

	m_pendingLambdaBodies.emplace_back(node, anonymousMethod);

	// construct the capture box and store the captured values into its fields
	const gmt::vector<SyntaxSymbol*>* captures = m_pragmatic.get_lambda_captures(anonymousMethod);

	// an in-place box lives in its own slot: nothing is materialized here, the
	// trailing load hands out the slot address
	const PlacementVerdict boxVerdict = site_verdict(node);
	const bool stackBorn = is_frame_storage(boxVerdict);
	std::uint16_t boxSlot = allocate_temporary(captureBox, boxVerdict);

	if (!stackBorn)
	{
		m_encoder.emit_alloc_heap(captureBox);
		eval_push(sizeof(void*));
		m_encoder.emit_store_local(boxSlot);
		eval_pop();
	}

	if (captures != nullptr)
	{
		for (std::size_t i = 0; i < captures->size() && i < captureBox->fields.size(); ++i)
		{
			FieldSymbol* field = captureBox->fields[i];
			SyntaxSymbol* captured = (*captures)[i];

			std::optional<std::uint16_t> capturedSlot = slot_of(captured);
			FieldSymbol* outerField = capturedSlot.has_value() ? nullptr : capture_field_of(captured);

			if (!capturedSlot.has_value() && (outerField == nullptr))
			{
				unsupported(node, L"unresolved lambda capture");
				return;
			}

			if (stackBorn)
				m_encoder.emit_load_slot_addr(boxSlot);
			else
				m_encoder.emit_load_local(boxSlot);

			eval_push(sizeof(void*));

			// nested lambdas read transitively captured values through the
			// enclosing box's own capture fields
			if (capturedSlot.has_value())
			{
				m_encoder.emit_load_local(*capturedSlot);
				eval_push(payload_of(field->get_return_type()));
			}
			else
			{
				m_encoder.emit_load_local(0);
				eval_push(sizeof(void*));
				m_encoder.emit_load_field(field_slot_index(outerField));
				eval_push(payload_of(outerField->get_return_type()));
				eval_pop();
			}

			m_encoder.emit_store_field(field_slot_index(field));
			eval_pop(2);
		}
	}

	if (stackBorn)
		m_encoder.emit_load_slot_addr(boxSlot);
	else
		m_encoder.emit_load_local(boxSlot);

	eval_push(sizeof(void*));
}
