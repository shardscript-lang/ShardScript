#include <shard/semantic/ExpressionBinder.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/nodes/BlockSyntax.hpp>
#include <shard/parsing/nodes/ExpressionSyntax.hpp>
#include <shard/parsing/nodes/MemberDeclarationSyntax.hpp>
#include <shard/parsing/nodes/StatementSyntax.hpp>
#include <shard/parsing/nodes/TranslationUnitSyntax.hpp>
#include <shard/parsing/nodes/TypeDeclarationSyntax.hpp>
#include <shard/parsing/nodes/blocks/ArrowClauseSyntax.hpp>
#include <shard/parsing/nodes/blocks/StatementsBlockSyntax.hpp>
#include <shard/parsing/nodes/directives/UsingDirectiveSyntax.hpp>
#include <shard/parsing/nodes/expressions/IfExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/LambdaExpressionSyntax.hpp>
#include <shard/parsing/nodes/loops/ForInStatementSyntax.hpp>
#include <shard/parsing/nodes/loops/UntilStatementSyntax.hpp>
#include <shard/parsing/nodes/loops/WhileStatementSyntax.hpp>
#include <shard/parsing/nodes/members/AccessorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/ConstructorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/DestructorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/EnumDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/EnumFieldDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/FieldDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/FunctionDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/IndexatorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/InterfaceDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/OperatorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/PropertyDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/StructDeclarationSyntax.hpp>
#include <shard/parsing/nodes/statements/CatchClauseSyntax.hpp>
#include <shard/parsing/nodes/statements/DeferBlockSyntax.hpp>
#include <shard/parsing/nodes/statements/DeferStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/DeferVariableSyntax.hpp>
#include <shard/parsing/nodes/statements/ElseStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/ExpressionStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/IfStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/ReturnStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/ThrowStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/TryStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/UnlessStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/VariableStatementSyntax.hpp>
#include <shard/lexical/SyntaxFacts.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/SemanticScope.hpp>
#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DestructorSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/IndexatorSymbol.hpp>
#include <shard/semantic/symbols/LeftDenotationSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NamespaceSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>
#include <shard/semantic/symbols/VariableSymbol.hpp>

#include <gmt/Strings.hpp>
#include <gmt/Containers.hpp>

#include <gmt/InlineVector.hpp>

using namespace shard;

namespace
{
	bool is_overloadable_declaration(SyntaxKind kind)
	{
		switch (kind)
		{
			case SyntaxKind::FunctionDeclaration:
			case SyntaxKind::ConstructorDeclaration:
			case SyntaxKind::AccessorDeclaration:
			case SyntaxKind::OperatorDeclaration:
				return true;

			default:
				return false;
		}
	}
}

// walks a bound body and gathers the expressions of its value-returning
// return statements, without side effects
class ExpressionBinder::return_expression_collector final : public SyntaxVisitor
{
	std::pmr::vector<const ExpressionSyntax*>& m_expressions;

public:
	explicit return_expression_collector(std::pmr::vector<const ExpressionSyntax*>& expressions)
		: m_expressions(expressions)
	{ }

	void visit_return_statement(const ReturnStatementSyntax* node) override
	{
		if (!(node->get_expression() == nullptr))
			m_expressions.push_back(node->get_expression());

		SyntaxVisitor::visit_return_statement(node);
	}
};

ExpressionBinder::ExpressionBinder(SemanticModel& model, DiagnosticsContext& diagnostics)
	: SemanticVisitor(model, diagnostics), m_factory(&model.get_table()) { }

void ExpressionBinder::visit_expression(const ExpressionSyntax* expression)
{
	if (expression != nullptr)
		expression->accept(*this);
}

void ExpressionBinder::set_expression_type(const ExpressionSyntax* expression, StructSymbol* type)
{
	get_model().set_expression_type(expression, type);
}

StructSymbol* ExpressionBinder::get_expression_type(const ExpressionSyntax* expression)
{
	return get_model().get_expression_type(expression);
}

void ExpressionBinder::enter_translation_unit_scope(const TranslationUnitSyntax* unit, bool reportErrors)
{
	push_scope(nullptr);

	for (UsingDirectiveSyntax* const& directive : unit->get_usings())
	{
		if (reportErrors)
		{
			visit_using_directive(directive);
		}
		else if (directive != nullptr)
		{
			NamespaceSymbol* symbol = find_namespace_by_name(directive->get_qualifier());
			if (symbol != nullptr)
				import_namespace(directive, symbol, false);
		}
	}

	if (unit->has_namespace())
	{
		NamespaceSymbol* symbol = find_namespace_by_name(unit->get_namespace()->get_qualifier());
		if (symbol != nullptr)
		{
			push_scope(symbol);
			get_current_scope()->set_namespace(symbol);
		}
	}

	for (MemberDeclarationSyntax* const& member : unit->get_members())
	{
		SyntaxSymbol* symbol = get_symbol_table().lookup_symbol(member);
		if (symbol != nullptr)
			declare(symbol);
	}
}

void ExpressionBinder::leave_translation_unit_scope(const TranslationUnitSyntax* unit)
{
	if (unit->has_namespace())
	{
		NamespaceSymbol* symbol = find_namespace_by_name(unit->get_namespace()->get_qualifier());
		if (symbol != nullptr)
			pop_scope();
	}

	pop_scope();
}

void ExpressionBinder::visit_translation_unit(const TranslationUnitSyntax* node)
{
	enter_translation_unit_scope(node, true);

	for (MemberDeclarationSyntax* const& member : node->get_members())
		member->accept(*this);

	// lambdas still pending at this point never met an inferring point:
	// strict typing requires an explicit signature or a target delegate type
	for (const LambdaExpressionSyntax* pending : m_pendingLambdas)
		get_diagnostics().report_error(pending->get_location(), L"Cannot infer lambda parameter types: specify parameter types explicitly or provide a target delegate type");

	leave_translation_unit_scope(node);
}

void ExpressionBinder::visit_using_directive(const UsingDirectiveSyntax* node)
{
	NamespaceSymbol* symbol = find_namespace_by_name(node->get_qualifier());
	if (symbol == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Namespace '{}' was not found", node->get_qualifier_string()));
		return;
	}

	if (node != nullptr)
		import_namespace(node, symbol, true);
}

void ExpressionBinder::import_namespace(const UsingDirectiveSyntax* node, NamespaceSymbol* namespaceSymbol, bool reportErrors)
{
	SemanticScope* scope = get_current_scope();
	if (scope->get_imported_namespaces().count(namespaceSymbol) != 0)
	{
		if (reportErrors)
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Namespace '{}' is already imported", namespaceSymbol->get_name()));

		return;
	}

	scope->add_imported_namespace(namespaceSymbol);

	for (SyntaxSymbol* member : namespaceSymbol->members)
	{
		if (member == nullptr)
			continue;

		SyntaxSymbol* existing = scope->find_local(member->get_name_reference());
		if (existing != nullptr && existing != member)
		{
			bool overloadablePair = is_overloadable_declaration(existing->get_kind()) && is_overloadable_declaration(member->get_kind());
			if (overloadablePair)
			{
				scope->declare_symbol(member);
				continue;
			}

			bool isVariable = existing->get_kind() == SyntaxKind::VariableStatement;
			bool isParameter = existing->get_kind() == SyntaxKind::Parameter;
			if (!isVariable && !isParameter)
				m_ambiguousNames.insert(member->get_name());

			continue;
		}

		scope->declare_symbol(member);
	}
}

bool ExpressionBinder::is_ambiguous_name(std::wstring_view name) const
{
	return m_ambiguousNames.count(name) != 0;
}

NamespaceSymbol* ExpressionBinder::find_namespace_by_name(std::span<const SyntaxToken> name)
{
	NamespaceSymbol* current = get_symbol_table().get_root_namespace();
	for (const SyntaxToken& token : name)
	{
		NamespaceSymbol* next = current->lookup(token.get_lexeme());
		if (next == nullptr)
			return nullptr;

		current = next;
	}

	return current;
}

void ExpressionBinder::visit_type_declaration(const TypeDeclarationSyntax* node)
{
	StructSymbol* symbol = lookup_symbol<StructSymbol>(node);
	if (symbol == nullptr)
		return;

	push_scope(symbol);

	for (MemberDeclarationSyntax* const& member : node->get_members())
	{
		SyntaxSymbol* memberSymbol = get_symbol_table().lookup_symbol(member);
		if (memberSymbol != nullptr)
			get_current_scope()->declare_symbol(memberSymbol);
	}

	for (MemberDeclarationSyntax* const& member : node->get_members())
		member->accept(*this);

	pop_scope();
}

void ExpressionBinder::visit_struct_declaration(const StructDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	visit_type_declaration(node);
}

void ExpressionBinder::visit_interface_declaration(const InterfaceDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	visit_type_declaration(node);
}

void ExpressionBinder::visit_enum_declaration(const EnumDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* symbol = lookup_symbol<StructSymbol>(node);
	if (symbol == nullptr)
		return;

	push_scope(symbol);

	for (EnumFieldDeclarationSyntax* const& field : node->get_fields())
	{
		SyntaxSymbol* fieldSymbol = get_symbol_table().lookup_symbol(field);
		if (fieldSymbol != nullptr)
			get_current_scope()->declare_symbol(fieldSymbol);
	}

	pop_scope();
}

void ExpressionBinder::visit_constructor_declaration(const ConstructorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	ConstructorSymbol* symbol = lookup_symbol<ConstructorSymbol>(node);
	if (symbol == nullptr)
		return;

	const SyntaxSymbol* parent = symbol->get_parent();
	if ((parent == nullptr) || !parent->is_type())
		return;

	if ((node->get_body() == nullptr))
		return;

	push_scope(symbol);

	SemanticScope* scope = get_current_scope();

	for (TypeParameterSymbol* typeParameter : symbol->get_type_parameters())
		scope->declare_symbol(typeParameter);

	if (symbol->get_linking() == LINK_INSTANCE)
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
		scope->declare_symbol(m_factory.create_parameter(L"this", symbol, ownerType));
	}

	for (ParameterSymbol* parameter : symbol->get_parameters())
		scope->declare_symbol(parameter);

	node->get_body()->accept(*this);
	pop_scope();
}

void ExpressionBinder::visit_destructor_declaration(const DestructorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	DestructorSymbol* symbol = lookup_symbol<DestructorSymbol>(node);
	if (symbol == nullptr)
		return;

	const SyntaxSymbol* parent = symbol->get_parent();
	if ((parent == nullptr) || !parent->is_type())
		return;

	if (node->get_body() == nullptr)
		return;

	push_scope(symbol);

	SemanticScope* scope = get_current_scope();

	if (symbol->get_linking() == LINK_INSTANCE)
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
		scope->declare_symbol(m_factory.create_parameter(L"this", symbol, ownerType));
	}

	node->get_body()->accept(*this);
	pop_scope();
}

void ExpressionBinder::visit_function_declaration(const FunctionDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	if (m_boundFunctions.count(node) != 0 || m_bindingFunctions.count(node) != 0)
		return;

	MethodSymbol* symbol = lookup_symbol<MethodSymbol>(node);
	if (symbol == nullptr)
		return;

	m_bindingFunctions.insert(node);

	const SyntaxSymbol* parent = symbol->get_parent();
	bool instanceInType = parent != nullptr && parent->is_type() && symbol->get_linking() == LINK_INSTANCE;

	push_scope(symbol);

	SemanticScope* scope = get_current_scope();

	for (TypeParameterSymbol* typeParameter : symbol->get_type_parameters())
		scope->declare_symbol(typeParameter);

	if (instanceInType)
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
		scope->declare_symbol(m_factory.create_parameter(L"this", symbol, ownerType));
	}

	for (ParameterSymbol* parameter : symbol->get_parameters())
		scope->declare_symbol(parameter);

	// bodyless members (interface methods) have nothing to bind
	if (!(node->get_body() == nullptr))
	{
		node->get_body()->accept(*this);

		if ((symbol->get_return_type() == nullptr) && (node->get_return_type() == nullptr) && node->get_body()->get_kind() == SyntaxKind::StatementsBlock)
		{
			StructSymbol* inferred = infer_return_type_from_body(node->get_body());
			if (inferred == nullptr)
				inferred = get_symbol_table().get_void_primitive();

			symbol->set_return_type(inferred);
		}
	}

	pop_scope();

	m_bindingFunctions.erase(node);
	m_boundFunctions.insert(node);
}

void ExpressionBinder::visit_operator_declaration(const OperatorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	MethodSymbol* symbol = lookup_symbol<MethodSymbol>(node);
	if (symbol == nullptr)
		return;

	const SyntaxSymbol* parent = symbol->get_parent();
	if (parent == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Operator must be declared inside a struct or interface");
		return;
	}

	const gmt::vector<ParameterSymbol*>& parameters = symbol->get_parameters();

	push_scope(symbol);

	if (symbol->get_linking() == LINK_INSTANCE && parent->is_type())
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
		get_current_scope()->declare_symbol(m_factory.create_parameter(L"this", symbol, ownerType));
	}

	for (ParameterSymbol* parameter : parameters)
		get_current_scope()->declare_symbol(parameter);

	if ((node->get_body() == nullptr))
	{
		pop_scope();
		return;
	}

	node->get_body()->accept(*this);

	if (node->get_operator_token().get_type() == TokenType::Delimeter)
	{
		bool hasSingleParameter = parameters.size() == 1;
		if (!hasSingleParameter || parameters[0]->get_type() != get_symbol_table().get_string_primitive())
			get_diagnostics().report_error(node->get_location(), L"Access operator ('.') parameter must be of type 'string'");
	}

	pop_scope();
}

// TEMPORARY COMPILER LIMITATION: a scalar stored into a reference-shaped local
// slot keeps the slot's static shape and records a pointer to the eval-stack
// payload instead of a boxed heap cell. Virtual dispatch then cannot recover the
// concrete shape's vtable, and later expressions overwrite the payload. Reject
// the store until value-to-interface boxing exists in the emitter.
// TODO: fix
bool ExpressionBinder::is_unboxed_scalar_into_reference_storage(const StructSymbol* targetType, const StructSymbol* sourceType)
{
	if ((targetType == nullptr) || (sourceType == nullptr))
		return false;

	SemanticModel& model = get_model();
	if (model.is_error_type(targetType) || model.is_error_type(sourceType))
		return false;

	if (model.is_null_type(sourceType))
		return false;

	// nullability has its own wrap/unwrap conversion and is not broken this way
	if (targetType->get_kind() == SyntaxKind::NullableType)
		return false;

	return model.is_reference_shaped(targetType) && !model.is_reference_shaped(sourceType);
}

gmt::wstring ExpressionBinder::unboxed_scalar_storage_error(const StructSymbol* sourceType, std::wstring_view variableName)
{
	SemanticModel& model = get_model();
	return gmt::formatw(L"Cannot store scalar value of type '{}' in reference-typed local '{}': boxing value types is a temporary compiler limitation", model.get_type_display_name(sourceType), variableName);
}

gmt::wstring ExpressionBinder::unboxed_scalar_storage_target_error(const StructSymbol* sourceType, const StructSymbol* targetType)
{
	SemanticModel& model = get_model();
	return gmt::formatw(L"Cannot store scalar value of type '{}' in reference-shaped storage of type '{}': boxing value types is a temporary compiler limitation", model.get_type_display_name(sourceType), model.get_type_display_name(targetType));
}

void ExpressionBinder::visit_field_declaration(const FieldDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	FieldSymbol* symbol = lookup_symbol<FieldSymbol>(node);
	const ExpressionSyntax* initializer = node->get_expression();
	if ((symbol == nullptr) || (initializer == nullptr))
		return;

	StructSymbol* returnType = symbol->get_return_type();
	if (get_model().is_error_type(returnType))
		return;

	if (returnType == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Type of field '{}' could not be resolved", symbol->get_name()));
		return;
	}

	{
		LeftDenotationSymbol denotation(returnType, symbol);
		ScopePopGuard guard = push_scope_guarded(&denotation);
		visit_expression(initializer);
	}

	StructSymbol* initializerType = get_expression_type(initializer);
	if (get_model().is_error_type(initializerType))
		return;

	if (initializerType == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Initializer type for field '{}' could not be determined", symbol->get_name()));
		return;
	}

	TextLocation location = node->get_location();
	SemanticModel& model = get_model();

	if (!model.is_assignable_to(returnType, initializerType))
	{
		get_diagnostics().report_error(location, gmt::formatw(L"Cannot initialize field '{}' of type '{}' with a value of type '{}'", symbol->get_name(), model.get_type_display_name(returnType), model.get_type_display_name(initializerType)));
		return;
	}

	if (is_unboxed_scalar_into_reference_storage(returnType, initializerType))
	{
		get_diagnostics().report_error(location, unboxed_scalar_storage_target_error(initializerType, returnType));
		return;
	}

	record_conversion(initializer, returnType, initializerType);
}

void ExpressionBinder::visit_property_declaration(const PropertyDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	PropertySymbol* symbol = lookup_symbol<PropertySymbol>(node);
	if (symbol == nullptr)
		return;

	if (!(symbol->get_parent() == nullptr) && !symbol->get_parent()->is_type())
		return;

	StructSymbol* returnType = symbol->get_return_type();
	const ExpressionSyntax* initializer = node->get_expression();

	if (returnType == get_symbol_table().get_void_primitive())
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Property '{}' cannot have type 'void'", node->get_identifier().get_lexeme()));

	if (initializer != nullptr)
	{
		if (returnType == nullptr)
		{
			visit_expression(initializer);
		}
		else
		{
			LeftDenotationSymbol denotation(returnType, symbol);
			ScopePopGuard guard = push_scope_guarded(&denotation);
			visit_expression(initializer);
		}
	}

	if (initializer != nullptr && returnType != nullptr)
	{
		SemanticModel& model = get_model();
		StructSymbol* initializerType = get_expression_type(initializer);
		if (initializerType != nullptr)
		{
			if (model.is_assignable_to(returnType, initializerType))
			{
				if (is_unboxed_scalar_into_reference_storage(returnType, initializerType))
					get_diagnostics().report_error(initializer->get_location(), unboxed_scalar_storage_target_error(initializerType, returnType));
				else
					record_conversion(initializer, returnType, initializerType);
			}
			else if (!model.is_error_type(returnType) && !model.is_error_type(initializerType))
			{
				get_diagnostics().report_error(initializer->get_location(), gmt::formatw(L"Cannot initialize property '{}' of type '{}' with a value of type '{}'", symbol->get_name(), model.get_type_display_name(returnType), model.get_type_display_name(initializerType)));
			}
		}
	}

	push_scope(symbol);

	if (!(node->get_getter() == nullptr))
		visit_accessor_declaration(node->get_getter());

	if (!(node->get_setter() == nullptr))
		visit_accessor_declaration(node->get_setter());

	pop_scope();

	if (initializer != nullptr && symbol->get_backing_field() == nullptr && symbol->get_parent() != nullptr && symbol->get_parent()->get_kind() != SyntaxKind::InterfaceDeclaration)
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Property '{}' cannot have an initializer because it has no backing field", symbol->get_name()));
}

void ExpressionBinder::visit_indexator_declaration(const IndexatorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	IndexatorSymbol* symbol = lookup_symbol<IndexatorSymbol>(node);
	if (symbol == nullptr)
		return;

	if (symbol->get_return_type() == get_symbol_table().get_void_primitive())
		get_diagnostics().report_error(node->get_location(), L"Indexer cannot have type 'void'");

	push_scope(symbol);

	if (!(node->get_getter() == nullptr))
		visit_accessor_declaration(node->get_getter());

	if (!(node->get_setter() == nullptr))
		visit_accessor_declaration(node->get_setter());

	pop_scope();
}

void ExpressionBinder::visit_accessor_declaration(const AccessorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	AccessorSymbol* symbol = lookup_symbol<AccessorSymbol>(node);
	if (symbol == nullptr)
		return;

	push_scope(symbol);

	const SyntaxSymbol* parent = symbol->get_parent();
	if ((parent == nullptr) || !parent->is_member())
	{
		pop_scope();
		return;
	}

	const SyntaxSymbol* owner = parent->get_parent();
	bool isInstanceMember = symbol->get_linking() == LINK_INSTANCE && owner != nullptr;
	if (isInstanceMember && owner->is_type())
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(owner);
		get_current_scope()->declare_symbol(m_factory.create_parameter(L"this", symbol, ownerType));
	}

	for (ParameterSymbol* parameter : symbol->get_parameters())
		get_current_scope()->declare_symbol(parameter);

	if (!(node->get_body() == nullptr))
		node->get_body()->accept(*this);

	pop_scope();
}

void ExpressionBinder::visit_variable_statement(const VariableStatementSyntax* node)
{
	if (node == nullptr)
		return;

	VariableSymbol* symbol = lookup_symbol<VariableSymbol>(node);
	if (symbol == nullptr)
		return;

	const ExpressionSyntax* expression = node->get_expression();
	StructSymbol* symbolType = symbol->get_type();
	SemanticModel& model = get_model();

	get_current_scope()->declare_symbol(symbol);

	if (expression != nullptr)
	{
		LeftDenotationSymbol denotation(symbolType, symbol);
		ScopePopGuard guard = push_scope_guarded(&denotation);
		visit_expression(expression);
	}

	if (expression == nullptr)
		return;

	StructSymbol* expressionType = get_expression_type(expression);
	if (expressionType == nullptr)
		return;

	if (model.is_error_type(expressionType))
	{
		if (symbolType == nullptr)
			symbol->set_type(expressionType);

		return;
	}

	if (model.is_error_type(symbolType))
		return;

	if (model.is_null_type(expressionType))
	{
		if (symbolType == nullptr)
		{
			get_diagnostics().report_error(node->get_location(), L"Cannot infer a type from 'null'; annotate the variable");
			return;
		}

		if (!model.is_assignable_to(symbolType, expressionType))
		{
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Cannot assign 'null' to non-nullable type '{}'", model.get_type_display_name(symbolType)));
			return;
		}

		record_conversion(expression, symbolType, expressionType);
		return;
	}

	if (symbolType == nullptr)
	{
		symbol->set_type(expressionType);
		return;
	}

	if (!model.is_assignable_to(symbolType, expressionType))
	{
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Cannot assign value of type '{}' to variable '{}' of type '{}'", model.get_type_display_name(expressionType), symbol->get_name(), model.get_type_display_name(symbolType)));
		return;
	}

	if (is_unboxed_scalar_into_reference_storage(symbolType, expressionType))
	{
		get_diagnostics().report_error(node->get_location(), unboxed_scalar_storage_error(expressionType, symbol->get_name()));
		return;
	}

	record_conversion(expression, symbolType, expressionType);
}

StructSymbol* ExpressionBinder::infer_return_type_from_body(const BlockSyntax* body)
{
	gmt::inline_vector<const ExpressionSyntax*, 4> returns;
	return_expression_collector collector(returns.get_vector());
	body->accept(collector);

	for (const ExpressionSyntax* expression : returns.get_vector())
	{
		StructSymbol* expressionType = get_expression_type(expression);
		if ((expressionType == nullptr) || get_model().is_null_type(expressionType))
			continue;

		return expressionType;
	}

	return nullptr;
}

SyntaxSymbol* ExpressionBinder::find_target_return_owner()
{
	for (SemanticScope* scope = get_current_scope(); scope != nullptr; scope = scope->get_parent())
	{
		SyntaxSymbol* owner = scope->get_owner();
		if (owner == nullptr)
			continue;

		switch (owner->get_kind())
		{
			case SyntaxKind::FunctionDeclaration:
			case SyntaxKind::OperatorDeclaration:
			case SyntaxKind::ConstructorDeclaration:
			case SyntaxKind::DestructorDeclaration:
			case SyntaxKind::AccessorDeclaration:
			case SyntaxKind::FieldDeclaration:
			case SyntaxKind::PropertyDeclaration:
			case SyntaxKind::IndexatorDeclaration:
				return owner;

			default:
				break;
		}
	}

	return nullptr;
}

bool ExpressionBinder::is_pending_return_inference(SyntaxSymbol* owner)
{
	if (owner == nullptr || owner->get_kind() != SyntaxKind::FunctionDeclaration)
		return false;

	const SyntaxNode* decl = get_symbol_table().lookup_node(owner);
	if (decl == nullptr)
		return true; // anonymous lambda method

	if (decl->get_kind() != SyntaxKind::FunctionDeclaration)
		return false;

	return static_cast<const FunctionDeclarationSyntax*>(decl)->get_return_type() == nullptr;
}

void ExpressionBinder::ensure_method_return_type(MethodSymbol* method)
{
	if (method == nullptr || method->get_return_type() != nullptr)
		return;

	const SyntaxNode* decl = get_symbol_table().lookup_node(method);
	if (decl == nullptr || decl->get_kind() != SyntaxKind::FunctionDeclaration)
		return;

	const FunctionDeclarationSyntax* fnNode = static_cast<const FunctionDeclarationSyntax*>(decl);
	if (fnNode->get_return_type() != nullptr || fnNode->get_body() == nullptr)
		return;

	if (m_boundFunctions.count(fnNode) != 0 || m_bindingFunctions.count(fnNode) != 0)
		return;

	// collect enclosing type declaration (if any) and translation unit so the
	// forward-called function binds in its exact lexical scope
	const TypeDeclarationSyntax* ownerTypeNode = nullptr;
	const TranslationUnitSyntax* unitNode = nullptr;
	for (const SyntaxNode* ancestor = fnNode->get_parent(); ancestor != nullptr; ancestor = ancestor->get_parent())
	{
		SyntaxKind kind = ancestor->get_kind();
		if (ownerTypeNode == nullptr && (kind == SyntaxKind::StructDeclaration || kind == SyntaxKind::InterfaceDeclaration))
			ownerTypeNode = static_cast<const TypeDeclarationSyntax*>(ancestor);

		if (kind == SyntaxKind::CompilationUnit)
		{
			unitNode = static_cast<const TranslationUnitSyntax*>(ancestor);
			break;
		}
	}

	if (unitNode == nullptr)
		return;

	std::stack<SemanticScope> savedScopes = std::move(get_scope_stack());
	get_scope_stack() = std::stack<SemanticScope>{};
	gmt::unordered_set<std::wstring_view> savedAmbiguous = std::move(m_ambiguousNames);
	m_ambiguousNames.clear();

	enter_translation_unit_scope(unitNode, false);

	bool pushedType = false;
	if (ownerTypeNode != nullptr)
	{
		StructSymbol* ownerType = lookup_symbol<StructSymbol>(ownerTypeNode);
		if (ownerType != nullptr)
		{
			push_scope(ownerType);
			pushedType = true;
			for (MemberDeclarationSyntax* const& member : ownerTypeNode->get_members())
			{
				SyntaxSymbol* memberSymbol = get_symbol_table().lookup_symbol(member);
				if (memberSymbol != nullptr)
					get_current_scope()->declare_symbol(memberSymbol);
			}
		}
	}

	visit_function_declaration(fnNode);

	if (pushedType)
		pop_scope();

	leave_translation_unit_scope(unitNode);

	m_ambiguousNames = std::move(savedAmbiguous);
	get_scope_stack() = std::move(savedScopes);
}

void ExpressionBinder::apply_inferred_return_type(SyntaxSymbol* owner, StructSymbol* type)
{
	switch (owner->get_kind())
	{
		case SyntaxKind::FunctionDeclaration:
		case SyntaxKind::OperatorDeclaration:
		case SyntaxKind::ConstructorDeclaration:
		case SyntaxKind::DestructorDeclaration:
		case SyntaxKind::AccessorDeclaration:
			static_cast<MethodSymbol*>(owner)->set_return_type(type);
			break;

		case SyntaxKind::FieldDeclaration:
			static_cast<FieldSymbol*>(owner)->set_return_type(type);
			break;

		case SyntaxKind::PropertyDeclaration:
		case SyntaxKind::IndexatorDeclaration:
			static_cast<PropertySymbol*>(owner)->set_return_type(type);
			break;

		default:
			break;
	}
}

StructSymbol* ExpressionBinder::find_target_return_type()
{
	SyntaxSymbol* owner = find_target_return_owner();
	if (owner == nullptr)
		return nullptr;

	switch (owner->get_kind())
	{
		case SyntaxKind::FunctionDeclaration:
		case SyntaxKind::OperatorDeclaration:
		case SyntaxKind::ConstructorDeclaration:
		case SyntaxKind::DestructorDeclaration:
		case SyntaxKind::AccessorDeclaration:
			return static_cast<MethodSymbol*>(owner)->get_return_type();

		case SyntaxKind::FieldDeclaration:
			return static_cast<FieldSymbol*>(owner)->get_return_type();

		case SyntaxKind::PropertyDeclaration:
		case SyntaxKind::IndexatorDeclaration:
			return static_cast<PropertySymbol*>(owner)->get_return_type();

		default:
			return nullptr;
	}
}

StructSymbol* ExpressionBinder::resolve_left_denotation()
{
	for (SemanticScope* scope = get_current_scope(); scope != nullptr; scope = scope->get_parent())
	{
		SyntaxSymbol* owner = scope->get_owner();
		if (owner == nullptr)
			continue;

		if (owner->get_kind() == SyntaxKind::Argument)
			return static_cast<LeftDenotationSymbol*>(owner)->get_expected_type();
	}

	return nullptr;
}

void ExpressionBinder::visit_return_statement(const ReturnStatementSyntax* node)
{
	TextLocation location = node->get_location();
	const ExpressionSyntax* expression = node->get_expression();
	SemanticModel& model = get_model();

	SyntaxSymbol* returnOwner = find_target_return_owner();
	StructSymbol* returnType = find_target_return_type();
	if (returnType == nullptr)
	{
		if (is_pending_return_inference(returnOwner))
		{
			// infer the return type from the first return statement encountered,
			// so every subsequent return statement is checked against it
			if (expression == nullptr)
			{
				apply_inferred_return_type(returnOwner, get_symbol_table().get_void_primitive());
				return;
			}

			visit_expression(expression);
			StructSymbol* expressionType = get_expression_type(expression);
			if (model.is_error_type(expressionType))
			{
				apply_inferred_return_type(returnOwner, expressionType);
				return;
			}

			if (expressionType == nullptr)
			{
				get_diagnostics().report_error(location, L"Return expression type could not be determined");
				return;
			}

			if (model.is_null_type(expressionType))
			{
				get_diagnostics().report_error(location, L"Cannot infer return type from 'null'; declare an explicit return type");
				return;
			}

			apply_inferred_return_type(returnOwner, expressionType);
			return;
		}

		if (returnOwner != nullptr && returnOwner->get_kind() == SyntaxKind::FunctionDeclaration)
		{
			// the method declared an explicit return type that failed to resolve earlier
			if (expression != nullptr)
				visit_expression(expression);

			return;
		}

		get_diagnostics().report_error(location, L"'return' can only be used inside a method, constructor, accessor, or lambda");
		return;
	}

	if (returnType == get_symbol_table().get_void_primitive())
	{
		if (expression != nullptr)
		{
			visit_expression(expression);
			get_diagnostics().report_error(location, L"Void method cannot return a value");
		}

		return;
	}

	if (expression == nullptr)
	{
		get_diagnostics().report_error(location, gmt::formatw(L"Return statement must return a value of type '{}'", model.get_type_display_name(returnType)));
		return;
	}

	{
		LeftDenotationSymbol denotation(returnType, returnOwner);
		ScopePopGuard guard = push_scope_guarded(&denotation);
		visit_expression(expression);
	}

	StructSymbol* expressionType = get_expression_type(expression);
	if (model.is_error_type(returnType) || model.is_error_type(expressionType))
		return;

	if (expressionType == nullptr)
	{
		get_diagnostics().report_error(location, L"Return expression type could not be determined");
	}
	else if (returnType->get_kind() != SyntaxKind::TypeParameter)
	{
		if (!model.is_assignable_to(returnType, expressionType))
			get_diagnostics().report_error(location, gmt::formatw(L"Cannot return value of type '{}' from a function returning '{}'", model.get_type_display_name(expressionType), model.get_type_display_name(returnType)));
		else if (is_unboxed_scalar_into_reference_storage(returnType, expressionType))
			get_diagnostics().report_error(location, unboxed_scalar_storage_target_error(expressionType, returnType));
		else
			record_conversion(expression, returnType, expressionType);
	}
}

void ExpressionBinder::visit_expression_statement(const ExpressionStatementSyntax* node)
{
	visit_expression(node->get_expression());
}

void ExpressionBinder::visit_if_statement(const IfStatementSyntax* node)
{
	const ExpressionSyntax* condition = node->get_condition();

	if (condition != nullptr)
	{
		visit_expression(condition);
		StructSymbol* conditionType = get_expression_type(condition);

		if (conditionType == nullptr)
			get_diagnostics().report_error(node->get_location(), L"Condition of 'if' could not be determined");
		else if (!get_model().is_error_type(conditionType) && conditionType != get_symbol_table().get_boolean_primitive())
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Condition of 'if' must be of type 'bool', but got '{}'", get_model().get_type_display_name(conditionType)));
	}

	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());

	if (!(node->get_next() == nullptr))
		node->get_next()->accept(*this);
}

void ExpressionBinder::visit_unless_statement(const UnlessStatementSyntax* node)
{
	const ExpressionSyntax* condition = node->get_condition();

	if (condition != nullptr)
	{
		visit_expression(condition);
		StructSymbol* conditionType = get_expression_type(condition);

		if (conditionType == nullptr)
			get_diagnostics().report_error(node->get_location(), L"Condition of 'unless' could not be determined");
		else if (!get_model().is_error_type(conditionType) && conditionType != get_symbol_table().get_boolean_primitive())
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Condition of 'unless' must be of type 'bool', but got '{}'", get_model().get_type_display_name(conditionType)));
	}

	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());

	if (!(node->get_next() == nullptr))
		node->get_next()->accept(*this);
}

void ExpressionBinder::visit_else_statement(const ElseStatementSyntax* node)
{
	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());

	if (!(node->get_next() == nullptr))
		node->get_next()->accept(*this);
}

void ExpressionBinder::visit_while_statement(const WhileStatementSyntax* node)
{
	const ExpressionSyntax* condition = node->get_condition();

	if (condition != nullptr)
	{
		visit_expression(condition);
		StructSymbol* conditionType = get_expression_type(condition);

		if (conditionType == nullptr)
			get_diagnostics().report_error(node->get_location(), L"Condition of 'while' loop could not be determined");
		else if (!get_model().is_error_type(conditionType) && conditionType != get_symbol_table().get_boolean_primitive())
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Condition of 'while' loop must be of type 'bool', but got '{}'", get_model().get_type_display_name(conditionType)));
	}

	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());
}

void ExpressionBinder::visit_until_statement(const UntilStatementSyntax* node)
{
	const ExpressionSyntax* condition = node->get_condition();

	if (condition != nullptr)
	{
		visit_expression(condition);
		StructSymbol* conditionType = get_expression_type(condition);

		if (conditionType == nullptr)
			get_diagnostics().report_error(node->get_location(), L"Condition of 'until' loop could not be determined");
		else if (!get_model().is_error_type(conditionType) && conditionType != get_symbol_table().get_boolean_primitive())
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Condition of 'until' loop must be of type 'bool', but got '{}'", get_model().get_type_display_name(conditionType)));
	}

	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());
}

void ExpressionBinder::visit_for_in_statement(const ForInStatementSyntax* node)
{
	if (node == nullptr)
		return;

	VariableSymbol* variable = static_cast<VariableSymbol*>(lookup_symbol<VariableSymbol>(node));
	const ExpressionSyntax* rangeExpression = node->get_range_expression();

	if (rangeExpression != nullptr)
	{
		visit_expression(rangeExpression);
		StructSymbol* rangeType = get_expression_type(rangeExpression);
		StructSymbol* elementType = nullptr;

		if (get_model().is_error_type(rangeType))
		{
			if (variable != nullptr && (variable->get_type() == nullptr))
				variable->set_type(rangeType);
		}
		else if (rangeType != nullptr)
		{
			SymbolTable& table = get_symbol_table();

			// the same order the emitter uses: array, range, enumerable, indexable
			if (rangeType->get_kind() == SyntaxKind::ArrayType)
				elementType = static_cast<ArrayTypeSymbol*>(rangeType)->get_underlaying_type();
			else if (rangeType == table.get_standard_type(StandardTypes::RangeEnumerable))
				elementType = table.get_integer_primitive();

			// an implementing type yields the argument of the 'IEnumerable<E>' it declares
			if (elementType == nullptr)
			{
				GenericTypeSymbol* enumerable = get_model().resolve_enumerable(rangeType);
				if (enumerable != nullptr)
				{
					StructSymbol* trait = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IEnumerable));
					if (trait != nullptr && !trait->type_parameters.empty())
						elementType = enumerable->substitute_type_parameter(trait->type_parameters.front());
				}
			}

			if (elementType == nullptr)
			{
				PropertySymbol* countProperty = nullptr;
				IndexatorSymbol* indexator = nullptr;

				if (get_model().resolve_indexable(rangeType, countProperty, indexator))
				{
					GenericTypeSymbol* genericType = nullptr;
					if (rangeType->get_kind() == SyntaxKind::GenericType)
						genericType = static_cast<GenericTypeSymbol*>(rangeType);

					elementType = get_model().substitute_type(indexator->get_return_type(), genericType);
				}
			}
		}

		if (elementType != nullptr)
		{
			if (variable != nullptr && (variable->get_type() == nullptr))
				variable->set_type(elementType);
		}
		else if (!get_model().is_error_type(rangeType))
		{
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Cannot iterate over value of type '{}'; expected an array, range, 'IEnumerable', or indexable collection", get_model().get_type_display_name(rangeType)));
		}
	}

	if (variable != nullptr)
	{
		push_scope(variable);
		get_current_scope()->declare_symbol(variable);
	}

	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());

	if (variable != nullptr)
		pop_scope();
}

void ExpressionBinder::visit_try_statement(const TryStatementSyntax* node)
{
	if (!(node->get_try_block() == nullptr))
		visit_statements_block(node->get_try_block());

	for (CatchClauseSyntax* const& clause : node->get_catch_clauses())
		visit_catch_clause(clause);
}

void ExpressionBinder::visit_throw_statement(const ThrowStatementSyntax* node)
{
	if (node == nullptr)
		return;

	const ExpressionSyntax* expression = node->get_expression();

	// bare 'throw;' rethrows the in-flight exception
	if (expression == nullptr)
		return;

	visit_expression(expression);

	StructSymbol* thrownType = get_expression_type(expression);
	if (thrownType == nullptr)
		return;

	StructSymbol* throwable = static_cast<StructSymbol*>(get_symbol_table().get_standard_type(StandardTypes::IThrowable));
	if (!get_model().is_assignable_to(throwable, thrownType))
		get_diagnostics().report_error(expression->get_location(), gmt::formatw(L"Cannot throw value of type '{}': type must implement 'IThrowable'", get_model().get_type_display_name(thrownType)));
}

void ExpressionBinder::visit_catch_clause(const CatchClauseSyntax* node)
{
	if (node == nullptr)
		return;

	VariableSymbol* variable = lookup_symbol<VariableSymbol>(node);

	if (variable != nullptr)
	{
		push_scope(variable);
		get_current_scope()->declare_symbol(variable);
	}

	if (!(node->get_body() == nullptr))
		visit_statements_block(node->get_body());

	if (variable != nullptr)
		pop_scope();
}

void ExpressionBinder::visit_defer_statement(const DeferStatementSyntax* node)
{
	visit_expression(node->get_expression());
}

void ExpressionBinder::visit_defer_block(const DeferBlockSyntax* node)
{
	if (!(node->get_block() == nullptr))
		visit_statements_block(node->get_block());
}

void ExpressionBinder::visit_defer_variable(const DeferVariableSyntax* node)
{
	if (!(node->get_variable() == nullptr))
		visit_variable_statement(node->get_variable());
}

void ExpressionBinder::visit_statements_block(const StatementsBlockSyntax* node)
{
	push_scope(nullptr);

	for (StatementSyntax* const& statement : node->get_statements())
		statement->accept(*this);

	pop_scope();
}

void ExpressionBinder::visit_arrow_clause(const ArrowClauseSyntax* node)
{
	StructSymbol* returnType = find_target_return_type();
	const ExpressionSyntax* expression = node->get_expression();
	bool hasTarget = returnType != nullptr;
	hasTarget = hasTarget && returnType != get_symbol_table().get_void_primitive();

	std::optional<LeftDenotationSymbol> denotation;
	std::optional<ScopePopGuard> scope;
	if (expression != nullptr && hasTarget)
	{
		SyntaxSymbol* owner = find_target_return_owner();
		denotation.emplace(returnType, owner);
		scope.emplace(push_scope_guarded(&*denotation));
	}

	visit_expression(expression);

	scope.reset();

	// arrow bodies without an explicit return type infer it from the expression
	if (returnType == nullptr)
	{
		StructSymbol* inferredType = get_expression_type(expression);
		if (inferredType == nullptr)
		{
			get_diagnostics().report_error(node->get_location(), L"Expression body return type could not be determined");
			return;
		}

		SyntaxSymbol* owner = find_target_return_owner();
		if (owner != nullptr)
			apply_inferred_return_type(owner, inferredType);

		return;
	}

	// a void-returning arrow body silently drops the expression value
	if (returnType == get_symbol_table().get_void_primitive())
		return;

	SemanticModel& model = get_model();
	StructSymbol* expressionType = get_expression_type(expression);
	if (model.is_error_type(returnType) || model.is_error_type(expressionType))
		return;

	if (expressionType == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Expression body return type could not be determined");
		return;
	}

	if (!model.is_assignable_to(returnType, expressionType))
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Cannot return value of type '{}' from a function returning '{}'", model.get_type_display_name(expressionType), model.get_type_display_name(returnType)));
	else if (is_unboxed_scalar_into_reference_storage(returnType, expressionType))
		get_diagnostics().report_error(node->get_location(), unboxed_scalar_storage_target_error(expressionType, returnType));
	else
		record_conversion(expression, returnType, expressionType);
}


void ExpressionBinder::visit_if_expression(const IfExpressionSyntax* node)
{
	{
		LeftDenotationSymbol conditionDenotation(nullptr, nullptr);
		ScopePopGuard guard = push_scope_guarded(&conditionDenotation);
		visit_expression(node->get_condition());
	}

	visit_expression(node->get_then_expression());
	visit_expression(node->get_else_expression());

	if (node == nullptr)
		return;

	SemanticModel& model = get_model();
	StructSymbol* thenType = get_expression_type(node->get_then_expression());
	StructSymbol* elseType = get_expression_type(node->get_else_expression());

	bool thenError = model.is_error_type(thenType);
	bool elseError = model.is_error_type(elseType);

	StructSymbol* type = thenType;
	if (type == nullptr || (thenError && !elseError && elseType != nullptr))
	{
		type = elseType;
	}
	else if (elseError)
	{
		type = thenType;
	}
	else if (elseType != nullptr && !SemanticModel::are_types_equal(thenType, elseType))
	{
		const bool thenNullable = thenType->get_kind() == SyntaxKind::NullableType;
		const bool elseNullable = elseType->get_kind() == SyntaxKind::NullableType;
		if (thenNullable != elseNullable && (model.is_assignable_to(elseType, thenType) || model.is_assignable_to(thenType, elseType)))
			type = thenNullable ? thenType : elseType;
		else if (model.is_assignable_to(elseType, thenType))
			type = elseType;
		else if (!model.is_assignable_to(thenType, elseType))
		{
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Branches of conditional expression have incompatible types '{}' and '{}'", model.get_type_display_name(thenType), model.get_type_display_name(elseType)));
			type = get_symbol_table().get_error_type();
		}
	}

	set_expression_type(node, type);

	if (type == nullptr || model.is_error_type(type))
		return;

	if (thenType != nullptr && !thenError && model.is_assignable_to(type, thenType))
		record_conversion(node->get_then_expression(), type, thenType);

	if (elseType != nullptr && !elseError && model.is_assignable_to(type, elseType))
		record_conversion(node->get_else_expression(), type, elseType);
}
