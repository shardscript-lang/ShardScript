#include <shard/semantic/DeclarationCollector.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/TokenType.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DestructorSymbol.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/EnumSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/IndexatorSymbol.hpp>
#include <shard/semantic/symbols/InterfaceSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NamespaceSymbol.hpp>
#include <shard/semantic/symbols/OperatorSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>
#include <shard/semantic/symbols/VariableSymbol.hpp>

#include <shard/parsing/nodes/ExpressionSyntax.hpp>
#include <shard/parsing/nodes/MemberDeclarationSyntax.hpp>
#include <shard/parsing/nodes/StatementSyntax.hpp>
#include <shard/parsing/nodes/TranslationUnitSyntax.hpp>
#include <shard/parsing/nodes/blocks/StatementsBlockSyntax.hpp>
#include <shard/parsing/nodes/directives/NamespaceDirectiveSyntax.hpp>
#include <shard/parsing/nodes/expressions/LambdaExpressionSyntax.hpp>
#include <shard/parsing/nodes/expressions/LiteralExpressionsSyntax.hpp>
#include <shard/parsing/nodes/lists/AttributesListSyntax.hpp>
#include <shard/parsing/nodes/lists/ParametersListSyntax.hpp>
#include <shard/parsing/nodes/lists/TypeParametersListSyntax.hpp>
#include <shard/parsing/nodes/loops/ForInStatementSyntax.hpp>
#include <shard/parsing/nodes/members/AccessorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/ConstructorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/DestructorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/DelegateDeclarationSyntax.hpp>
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
#include <shard/parsing/nodes/statements/TryStatementSyntax.hpp>
#include <shard/parsing/nodes/statements/VariableStatementSyntax.hpp>

#include <gmt/Strings.hpp>

#include <optional>
#include <string>
#include <limits>
#include <ranges>

using namespace shard;

namespace
{
	inline bool is_namespace_scope(const SyntaxSymbol* const symbol)
	{
		return symbol->get_kind() == SyntaxKind::NamespaceDirective;
	}

	inline bool is_interface_scope(const SyntaxSymbol* const symbol)
	{
		return (symbol != nullptr) && symbol->get_kind() == SyntaxKind::InterfaceDeclaration;
	}

	inline bool has_access_operator(StructSymbol* const type)
	{
		if (type == nullptr)
			return false;
		
		return std::ranges::any_of(type->operators,
			[](TokenType token) { return token == TokenType::Delimeter; },
			&OperatorSymbol::get_operator_token
		);
	}

	inline std::optional<std::int64_t> parse_integer_literal(std::wstring_view text)
	{
		if (text.empty())
			return std::nullopt;

		int base = 10;
		std::size_t index = 0;

		if (text.size() > 2 && text[0] == L'0')
		{
			switch (text[1])
			{
				case L'x':
				case L'X':
				{
					base = 16;
					index = 2;
					break;
				}

				case L'b':
				case L'B':
				{
					base = 2;
					index = 2;
					break;
				}

				case L'd':
				case L'D':
				{
					index = 2;
					break;
				}

				default:
					break;
			}
		}

		std::int64_t value = 0;
		bool anyDigit = false;

		for (; index < text.size(); ++index)
		{
			const wchar_t symbol = text[index];
			if (symbol == L'`')
				continue;

			int digit;
			if (symbol >= L'0' && symbol <= L'9')
			{
				digit = symbol - L'0';
			}
			else if (base == 16 && symbol >= L'a' && symbol <= L'f')
			{
				digit = symbol - L'a' + 10;
			}
			else if (base == 16 && symbol >= L'A' && symbol <= L'F')
			{
				digit = symbol - L'A' + 10;
			}
			else
			{
				return std::nullopt;
			}

			if (digit >= base || value > (std::numeric_limits<std::int64_t>::max() - digit) / base)
				return std::nullopt;

			value = value * base + digit;
			anyDigit = true;
		}

		if (!anyDigit)
			return std::nullopt;

		return value;
	}

	inline std::optional<std::int64_t> read_enum_field_value(const ExpressionSyntax* expression)
	{
		if (expression == nullptr || expression->get_kind() != SyntaxKind::LiteralExpression)
			return std::nullopt;

		const auto* literal = static_cast<const LiteralExpressionSyntax*>(expression);
		if (literal->get_literal().get_type() != TokenType::NumberLiteral)
			return std::nullopt;

		return parse_integer_literal(literal->get_literal().get_lexeme());
	}
}

DeclarationCollector::DeclarationCollector(SemanticModel& model, DiagnosticsContext& diagnostics)
	: SemanticVisitor(model, diagnostics), m_factory(&model.get_table()) { }

SyntaxSymbol* DeclarationCollector::get_declaration_parent()
{
	SemanticScope* scope = get_current_scope();

	if (!(scope->get_owner() == nullptr))
		return scope->get_owner(); 

	if (!(scope->get_namespace() == nullptr))
		return scope->get_namespace();

	return nullptr;
}

void DeclarationCollector::collect_attributes(MemberSymbol* symbol, const AttributesListSyntax* list)
{
	if (symbol == nullptr || list == nullptr || !symbol->get_attributes().empty())
		return;

	const std::span<AttributeSyntax* const> attributes = list->get_attributes();
	if (attributes.empty())
		return;

	SymbolTable& table = get_symbol_table();
	std::span<AttributeMetadata> stored = table.emplace_array<AttributeMetadata>(attributes.size());

	for (std::size_t i = 0; i < attributes.size(); ++i)
	{
		const AttributeSyntax* attribute = attributes[i];
		if (attribute == nullptr)
			continue;

		stored[i].name = gmt::intern(attribute->get_name().get_lexeme());

		const std::span<const SyntaxToken> rawArgs = attribute->get_arguments();
		if (!rawArgs.empty())
		{
			std::span<gmt::StringReference> internedArgs = table.emplace_array<gmt::StringReference>(rawArgs.size());
			for (std::size_t argIndex = 0; argIndex < rawArgs.size(); ++argIndex)
				internedArgs[argIndex] = gmt::intern(rawArgs[argIndex].get_lexeme());

			stored[i].arguments = internedArgs;
		}
		else
		{
			stored[i].arguments = {};
		}
	}

	symbol->set_attributes(stored);
}

void DeclarationCollector::collect_type_parameters(StructSymbol* owner, const TypeParametersListSyntax* list, std::uint16_t ownerParameterOffset)
{
	if (list == nullptr)
		return;

	if (owner->type_parameters.empty())
	{
		for (TypeParameterSyntax* const& parameter : list->get_parameters())
		{
			TypeParameterSymbol* symbol = m_factory.create_type_parameter(parameter->get_identifier().get_lexeme(), owner);
			symbol->set_type_argument_index(ownerParameterOffset + symbol->get_type_argument_index());
			declare(symbol);
		}
	}
	else
	{
		for (TypeParameterSymbol* const& typeParameter : owner->type_parameters)
		{
			if ((get_current_scope()->find_local(typeParameter->get_name_reference()) == nullptr))
				get_current_scope()->declare_symbol(typeParameter);
		}
	}
}

void DeclarationCollector::collect_type_parameters(MethodSymbol* owner, const TypeParametersListSyntax* list, std::uint16_t ownerParameterOffset)
{
	if (list == nullptr)
		return;

	if (owner->get_type_parameters().empty())
	{
		for (TypeParameterSyntax* const& parameter : list->get_parameters())
		{
			TypeParameterSymbol* symbol = m_factory.create_type_parameter(parameter->get_identifier().get_lexeme(), owner);
			symbol->set_type_argument_index(ownerParameterOffset + symbol->get_type_argument_index());
			declare(symbol);
		}
	}
	else
	{
		for (TypeParameterSymbol* const& typeParameter : owner->get_type_parameters())
		{
			if ((get_current_scope()->find_local(typeParameter->get_name_reference()) == nullptr))
				get_current_scope()->declare_symbol(typeParameter);
		}
	}
}

void DeclarationCollector::declare_parameters(SyntaxSymbol* symbol, const gmt::vector<ParameterSymbol*>& existing, std::span<ParameterSyntax* const> parameters)
{
	if (symbol == nullptr)
		return;

	if (existing.empty())
	{
		for (ParameterSyntax* const& parameter : parameters)
		{
			ParameterSymbol* parameterSymbol = lookup_symbol<ParameterSymbol>(parameter);
			if (parameterSymbol == nullptr)
				parameterSymbol = m_factory.create_parameter(parameter, symbol);

			declare(parameterSymbol);
		}

		return;
	}

	// a later pass over an already-declared callable: its parameters are on the symbol,
	// so put them in the fresh scope without announcing them a second time
	for (ParameterSymbol* parameter : existing)
	{
		if (get_current_scope()->find_local(parameter->get_name_reference()) == nullptr)
			get_current_scope()->declare_symbol(parameter);
	}
}

void DeclarationCollector::visit_translation_unit(const TranslationUnitSyntax* node)
{
	if (node == nullptr)
		return;

	// nullref owner by convention represents the compilation unit itself
	push_scope(nullptr);

	if (node->has_namespace())
	{
		const NamespaceDirectiveSyntax* namespaceDirective = node->get_namespace();
		NamespaceSymbol* namespaceSymbol = lookup_symbol<NamespaceSymbol>(namespaceDirective);

		if (namespaceSymbol == nullptr)
		{
			namespaceSymbol = m_factory.create_namespace(namespaceDirective);
			get_symbol_table().bind_symbol<NamespaceSymbol>(namespaceDirective, namespaceSymbol);
		}

		get_current_scope()->set_namespace(namespaceSymbol);
	}

	for (MemberDeclarationSyntax* const& member : node->get_members())
		member->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_struct_declaration(const StructDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	StructSymbol* symbol = lookup_symbol<StructSymbol>(node);
	const bool isNewDeclaration = (symbol == nullptr);

	if (isNewDeclaration)
	{
		symbol = m_factory.create_struct(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		const SyntaxSymbol* parent = symbol->get_parent();
		if (parent != nullptr && !is_namespace_scope(parent))
		{
			get_diagnostics().report_error(node->get_location(), L"Structs can only be declared inside a namespace");
		}
	}

	push_scope(symbol);
	collect_type_parameters(symbol, node->get_type_parameters());

	for (MemberDeclarationSyntax* const& member : node->get_members())
		member->accept(*this);

	if (isNewDeclaration && symbol->get_linking() == LINK_INSTANCE && symbol->constructors.empty())
		declare(m_factory.create_constructor(symbol, ACS_PUBLIC));

	pop_scope();
}

void DeclarationCollector::visit_interface_declaration(const InterfaceDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	InterfaceSymbol* symbol = lookup_symbol<InterfaceSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_interface(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		const SyntaxSymbol* parent = symbol->get_parent();
		if (parent != nullptr && !is_namespace_scope(parent))
		{
			get_diagnostics().report_error(node->get_location(), L"Interfaces can only be declared inside a namespace");
		}
	}

	push_scope(symbol);
	collect_type_parameters(symbol, node->get_type_parameters());

	for (MemberDeclarationSyntax* const& member : node->get_members())
		member->accept(*this);

	for (MemberDeclarationSyntax* const& member : node->get_members())
	{
		SyntaxSymbol* memberSymbol = lookup_symbol<SyntaxSymbol>(member);
		if (memberSymbol == nullptr)
			continue;

		if (memberSymbol->is_member())
			static_cast<MemberSymbol*>(memberSymbol)->set_accesibility(ACS_PUBLIC);

		if (memberSymbol->is_method())
		{
			MethodSymbol* method = static_cast<MethodSymbol*>(memberSymbol);
			method->set_is_virtual(true);
		}

		// properties and indexers on an interface expose virtual accessors
		bool isProperty = memberSymbol->get_kind() == SyntaxKind::PropertyDeclaration;
		bool isIndexator = memberSymbol->get_kind() == SyntaxKind::IndexatorDeclaration;
		if (isProperty || isIndexator)
		{
			PropertySymbol* property = static_cast<PropertySymbol*>(memberSymbol);

			AccessorSymbol* getter = property->get_getter();
			if (getter != nullptr)
			{
				getter->set_is_virtual(true);
				getter->set_accesibility(ACS_PUBLIC);
			}

			AccessorSymbol* setter = property->get_setter();
			if (setter != nullptr)
			{
				setter->set_is_virtual(true);
				setter->set_accesibility(ACS_PUBLIC);
			}
		}
	}

	pop_scope();
}

void DeclarationCollector::visit_delegate_declaration(const DelegateDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	DelegateTypeSymbol* symbol = lookup_symbol<DelegateTypeSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_delegate(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		const SyntaxSymbol* parent = symbol->get_parent();
		if (parent != nullptr && !is_namespace_scope(parent))
		{
			get_diagnostics().report_error(node->get_location(), L"Delegates can only be declared inside a namespace");
		}
	}

	push_scope(symbol);
	collect_type_parameters(symbol, node->get_type_parameters());

	if (!(node->get_return_type() == nullptr))
		node->get_return_type()->accept(*this);

	if (!(node->get_parameters_list() == nullptr))
		node->get_parameters_list()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_enum_declaration(const EnumDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	EnumSymbol* symbol = lookup_symbol<EnumSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_enum(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		const SyntaxSymbol* parent = symbol->get_parent();
		if (parent != nullptr && !is_namespace_scope(parent))
		{
			get_diagnostics().report_error(node->get_location(), L"Enums can only be declared inside a namespace");
		}
	}

	push_scope(symbol);

	const auto fields = node->get_fields();
	std::int64_t previousValue = 0;
	for (std::size_t i = 0; i < fields.size(); ++i)
	{
		const EnumFieldDeclarationSyntax* fieldNode = fields[i];
		std::int64_t value = 0;

		if (!(fieldNode->get_expression() == nullptr))
		{
			if (symbol->get_is_flags())
			{
				get_diagnostics().report_error(fieldNode->get_identifier(), L"Flags enum fields cannot have initializers");
				continue;
			}

			std::optional<std::int64_t> parsed = read_enum_field_value(fieldNode->get_expression());
			if (!parsed.has_value())
			{
				get_diagnostics().report_error(fieldNode->get_identifier(), L"Enum field initializer must be a constant integer literal");
				continue;
			}

			value = *parsed;
			previousValue = value;
		}
		else if (symbol->get_is_flags())
		{
			value = static_cast<std::int64_t>(1) << static_cast<std::int64_t>(i);
			previousValue = value;
		}
		else
		{
			value = i == 0 ? 0 : previousValue + 1;
			previousValue = value;
		}

		FieldSymbol* fieldSymbol = m_factory.create_enum_field(fieldNode->get_identifier().get_lexeme(), symbol, symbol, value);
		declare(fieldSymbol);
		get_symbol_table().bind_symbol<FieldSymbol>(fieldNode, fieldSymbol);
	}

	pop_scope();
}

void DeclarationCollector::visit_field_declaration(const FieldDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	FieldSymbol* symbol = lookup_symbol<FieldSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_field(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		const SyntaxSymbol* parent = symbol->get_parent();
		if ((parent == nullptr) || !parent->is_type())
		{
			get_diagnostics().report_error(node->get_location(), L"Fields cannot be declared outside of a struct");
		}
		else if (parent->get_kind() == SyntaxKind::InterfaceDeclaration)
		{
			get_diagnostics().report_error(node->get_location(), L"Interfaces cannot contain fields");
		}
		else
		{
			StructSymbol* ownerType = gmt::as<StructSymbol>(parent);

			if (symbol->get_linking() == LINK_INSTANCE && ownerType->get_linking() == LINK_STATIC)
				get_diagnostics().report_error(node->get_location(), L"Cannot declare a non-static field in a static type");

			if (has_access_operator(ownerType) && symbol->get_accesibility() == ACS_PUBLIC)
				get_diagnostics().report_error(node->get_location(), L"Type declaring access operator ('.') cannot have public fields");
		}
	}

	push_scope(symbol);

	if (!(node->get_type() == nullptr))
		node->get_type()->accept(*this);

	if (!(node->get_expression() == nullptr))
		node->get_expression()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_function_declaration(const FunctionDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	MethodSymbol* symbol = lookup_symbol<MethodSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_method(node, get_declaration_parent());
		symbol->set_calling_convention(CallingConvention::Managed);
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		for (const SyntaxToken& modifier : node->get_modifiers())
		{
			if (modifier.get_type() == TokenType::AsyncKeyword)
				symbol->set_is_async(true);
		}
	}

	push_scope(symbol);

	std::uint16_t ownerParameterOffset = 0;
	if (!(symbol->get_parent() == nullptr) && symbol->get_parent()->is_type())
		ownerParameterOffset = static_cast<std::uint16_t>(gmt::as<StructSymbol>(symbol->get_parent())->type_parameters.size());

	collect_type_parameters(symbol, node->get_type_parameters(), ownerParameterOffset);

	if (!(node->get_parameters_list() == nullptr))
		declare_parameters(symbol, symbol->get_parameters(), node->get_parameters_list()->get_parameters());

	const SyntaxSymbol* parent = symbol->get_parent();
	if ((parent == nullptr) || is_namespace_scope(parent))
	{
		if (symbol->get_linking() == LINK_INSTANCE)
			symbol->set_linking(LINK_STATIC);
	}
	else if (parent->is_type())
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
		if (symbol->get_linking() == LINK_INSTANCE && ownerType->get_linking() == LINK_STATIC)
			get_diagnostics().report_error(node->get_location(), L"Cannot declare a non-static method in a static type");
	}
	else if (parent->is_member())
	{
		get_diagnostics().report_error(node->get_location(), L"Methods cannot be declared inside another member");
	}
	else
	{
		get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Method '{}' cannot be declared in this scope", symbol->get_name()));
	}

	if ((node->get_body() == nullptr))
	{
		bool parentIsInterface = parent != nullptr;
		parentIsInterface = parentIsInterface && parent->get_kind() == SyntaxKind::InterfaceDeclaration;

		if (!parentIsInterface)
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Method '{}' must declare a body", symbol->get_name()));
	}
	else
	{
		bool parentIsInterface = parent != nullptr;
		parentIsInterface = parentIsInterface && parent->get_kind() == SyntaxKind::InterfaceDeclaration;

		if (parentIsInterface)
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Interface method '{}' cannot declare a body", symbol->get_name()));
	}

	if (!(node->get_return_type() == nullptr))
		node->get_return_type()->accept(*this);

	if (!(node->get_parameters_list() == nullptr))
		node->get_parameters_list()->accept(*this);

	if (!(node->get_body() == nullptr))
		node->get_body()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_operator_declaration(const OperatorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	OperatorSymbol* symbol = lookup_symbol<OperatorSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_operator(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		if (symbol->get_accesibility() != ACS_PUBLIC)
			get_diagnostics().report_error(node->get_location(), L"Operator overloads must be declared public");

		if (node->get_operator_token().get_type() != TokenType::Delimeter && symbol->get_linking() != LINK_STATIC)
			get_diagnostics().report_error(node->get_location(), L"Operator overloads must be declared static");
	}

	push_scope(symbol);

	StructSymbol* ownerType = nullptr;
	if (!(symbol->get_parent() == nullptr) && symbol->get_parent()->is_type())
		ownerType = gmt::as<StructSymbol>(symbol->get_parent());

	if (!(node->get_parameters_list() == nullptr))
		declare_parameters(symbol, symbol->get_parameters(), node->get_parameters_list()->get_parameters());

	const SyntaxSymbol* parent = symbol->get_parent();
	if (parent == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Operator must be declared inside a type");
	}
	else
	{
		if (!parent->is_type())
		{
			get_diagnostics().report_error(node->get_location(), L"Operators cannot be declared outside of a struct");
		}
		else
		{
			if (is_interface_scope(parent))
			{
				get_diagnostics().report_error(node->get_location(), L"Operators cannot be declared inside an interface");
			}
			else if (ownerType != nullptr && ownerType->get_linking() == LINK_STATIC && node->get_operator_token().get_type() != TokenType::Delimeter)
			{
				get_diagnostics().report_error(node->get_location(), L"Cannot declare an operator overload in a static type");
			}
		}

		if (!is_interface_scope(parent) && (node->get_body() == nullptr))
			get_diagnostics().report_error(node->get_location(), L"Operator overload must declare a body");
	}

	if (!(node->get_return_type() == nullptr))
		node->get_return_type()->accept(*this);

	if (!(node->get_parameters_list() == nullptr))
		node->get_parameters_list()->accept(*this);

	if (ownerType != nullptr && node->get_operator_token().get_type() == TokenType::Delimeter)
	{
		std::size_t dotCount = 0;
		for (OperatorSymbol* const& op : ownerType->operators)
		{
			if (op->get_operator_token() == TokenType::Delimeter)
				++dotCount;
		}

		if (dotCount > 1)
			get_diagnostics().report_error(node->get_location(), L"Type can only declare one access operator ('.') overload");

		if (symbol->get_return_type() == get_symbol_table().get_void_primitive())
			get_diagnostics().report_error(node->get_location(), L"Access operator ('.') cannot return 'void'");

		for (FieldSymbol* const& field : ownerType->fields)
		{
			if (field->get_accesibility() == ACS_PUBLIC)
			{
				get_diagnostics().report_error(node->get_location(), L"Type declaring access operator ('.') cannot have public fields");
				break;
			}
		}

		if ((node->get_parameters_list() == nullptr) || node->get_parameters_list()->get_parameters().size() != 1)
			get_diagnostics().report_error(node->get_location(), L"Access operator ('.') must take exactly one parameter");
	}

	if (!(node->get_body() == nullptr))
		node->get_body()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_constructor_declaration(const ConstructorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	ConstructorSymbol* symbol = lookup_symbol<ConstructorSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_constructor(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);
	}

	push_scope(symbol);

	if (!(node->get_parameters_list() == nullptr))
		declare_parameters(symbol, symbol->get_parameters(), node->get_parameters_list()->get_parameters());

	const SyntaxSymbol* parent = symbol->get_parent();
	if (parent == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Constructor must be declared inside a type");
	}
	else
	{
		if (!parent->is_type())
		{
			get_diagnostics().report_error(node->get_location(), L"Constructors cannot be declared outside of a struct");
		}
		else
		{
			if (symbol->get_linking() == LINK_STATIC)
				get_diagnostics().report_error(node->get_location(), L"Constructors cannot be static");

			if (is_interface_scope(parent))
				get_diagnostics().report_error(node->get_location(), L"Constructors cannot be declared inside an interface");
			else if ((node->get_body() == nullptr))
				get_diagnostics().report_error(node->get_location(), L"Constructor must declare a body");
		}
	}

	if (!(node->get_parameters_list() == nullptr))
		node->get_parameters_list()->accept(*this);

	if (!(node->get_body() == nullptr))
		node->get_body()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_destructor_declaration(const DestructorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	DestructorSymbol* symbol = lookup_symbol<DestructorSymbol>(node);
	if (symbol == nullptr)
	{
		SyntaxSymbol* declarationParent = get_declaration_parent();
		bool alreadyHasDestructor = false;
		if (declarationParent != nullptr && declarationParent->is_type())
			alreadyHasDestructor = gmt::as<StructSymbol>(declarationParent)->destructor != nullptr;

		symbol = m_factory.create_destructor(node, declarationParent);
		collect_attributes(symbol, node->get_attributes());

		if (alreadyHasDestructor)
			get_diagnostics().report_error(node->get_location(), L"Type can only declare one destructor");
		else
			declare(symbol);
	}

	push_scope(symbol);

	const SyntaxSymbol* parent = symbol->get_parent();
	if (parent == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Destructor must be declared inside a type");
	}
	else
	{
		if (!parent->is_type())
		{
			get_diagnostics().report_error(node->get_location(), L"Destructors cannot be declared outside of a struct");
		}
		else
		{
			if (symbol->get_linking() != LINK_INSTANCE)
				get_diagnostics().report_error(node->get_location(), L"'drop' is an instance member");

			if (is_interface_scope(parent))
				get_diagnostics().report_error(node->get_location(), L"Destructors cannot be declared inside an interface");
			else if (node->get_body() == nullptr)
				get_diagnostics().report_error(node->get_location(), L"'drop' needs a body");
		}
	}

	if (!(node->get_body() == nullptr))
		node->get_body()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_property_declaration(const PropertyDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	PropertySymbol* symbol = lookup_symbol<PropertySymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_property(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		bool isInterfaceProperty = is_interface_scope(symbol->get_parent());

		bool hasAutoAccessor = false;
		if (!(node->get_getter() == nullptr) && (node->get_getter()->get_body() == nullptr))
			hasAutoAccessor = true;

		if (!(node->get_setter() == nullptr) && (node->get_setter()->get_body() == nullptr))
			hasAutoAccessor = true;

		bool isAutoProperty = !isInterfaceProperty && hasAutoAccessor;

		if (isAutoProperty)
		{
			SyntaxSymbol* owner = const_cast<SyntaxSymbol*>(symbol->get_parent());
			declare(m_factory.create_backing_field(symbol, owner));
		}

		if (isInterfaceProperty && (node->get_expression() != nullptr))
			get_diagnostics().report_error(node->get_location(), gmt::formatw(L"Interface property '{}' cannot have an initializer", symbol->get_name()));

		const SyntaxSymbol* parent = symbol->get_parent();
		if ((parent == nullptr) || !parent->is_type())
		{
			get_diagnostics().report_error(node->get_location(), L"Properties cannot be declared outside of a type");
		}
		else
		{
			StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
			if (symbol->get_linking() == LINK_INSTANCE && ownerType->get_linking() == LINK_STATIC)
				get_diagnostics().report_error(node->get_location(), L"Cannot declare a non-static property in a static type");
		}
	}

	push_scope(symbol);

	if (!(node->get_getter() == nullptr))
		node->get_getter()->accept(*this);

	if (!(node->get_setter() == nullptr))
		node->get_setter()->accept(*this);

	if (!(node->get_expression() == nullptr))
		node->get_expression()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_indexator_declaration(const IndexatorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	IndexatorSymbol* symbol = lookup_symbol<IndexatorSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_indexator(node, get_declaration_parent());
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);
	}

	push_scope(symbol);

	if (!(node->get_parameters_list() == nullptr))
		declare_parameters(symbol, symbol->get_parameters(), node->get_parameters_list()->get_parameters());

	const SyntaxSymbol* parent = symbol->get_parent();
	if (parent == nullptr)
	{
		get_diagnostics().report_error(node->get_location(), L"Indexer must be declared inside a type");
	}
	else if (!parent->is_type())
	{
		get_diagnostics().report_error(node->get_location(), L"Indexers cannot be declared outside of a type");
	}
	else
	{
		StructSymbol* ownerType = gmt::as<StructSymbol>(parent);
		if (symbol->get_linking() == LINK_INSTANCE && ownerType->get_linking() == LINK_STATIC)
			get_diagnostics().report_error(node->get_location(), L"Cannot declare a non-static indexer in a static type");
	}

	if (!(node->get_parameters_list() == nullptr))
		node->get_parameters_list()->accept(*this);

	if (!(node->get_getter() == nullptr))
		node->get_getter()->accept(*this);

	if (!(node->get_setter() == nullptr))
		node->get_setter()->accept(*this);

	if ((node->get_getter() == nullptr) && (node->get_setter() == nullptr))
		get_diagnostics().report_error(node->get_location(), L"Indexer must have at least one accessor");

	pop_scope();
}

void DeclarationCollector::visit_accessor_declaration(const AccessorDeclarationSyntax* node)
{
	if (node == nullptr)
		return;

	const SyntaxNode* parentNode = node->get_parent();
	if (parentNode->get_kind() != SyntaxKind::PropertyDeclaration && parentNode->get_kind() != SyntaxKind::IndexatorDeclaration)
	{
		get_diagnostics().report_error(node->get_location(), L"Accessors cannot be declared outside of a property or indexer");
		return;
	}

	PropertySymbol* propertySymbol = nullptr;
	if (parentNode->get_kind() == SyntaxKind::PropertyDeclaration)
	{
		propertySymbol = lookup_symbol<PropertySymbol>(parentNode);
	}
	else
	{
		IndexatorSymbol* indexator = lookup_symbol<IndexatorSymbol>(parentNode);
		if (indexator != nullptr)
			propertySymbol = indexator;
	}

	if (propertySymbol == nullptr)
		return;

	if (is_interface_scope(propertySymbol->get_parent()) && (node->get_body() != nullptr))
		get_diagnostics().report_error(node->get_location(), L"Interface accessor cannot declare a body");

	AccessorSymbol* symbol = lookup_symbol<AccessorSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_accessor(node, propertySymbol);
		collect_attributes(symbol, node->get_attributes());
		declare(symbol);

		if ((symbol->get_parent() == nullptr))
			get_diagnostics().report_error(node->get_location(), L"Accessor must be declared inside a property or indexer");
	}

	if (node->get_body() != nullptr)
	{
		push_scope(symbol);
		node->get_body()->accept(*this);
		pop_scope();
	}
}

void DeclarationCollector::visit_variable_statement(const VariableStatementSyntax* node)
{
	if (node == nullptr)
		return;

	VariableSymbol* symbol = lookup_symbol<VariableSymbol>(node);
	if (symbol == nullptr)
	{
		symbol = m_factory.create_variable(node, get_owner_symbol());
		declare(symbol);
	}

	push_scope(symbol);

	if (!(node->get_expression() == nullptr))
		node->get_expression()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_for_in_statement(const ForInStatementSyntax* node)
{
	if (node == nullptr)
		return;

	VariableSymbol* symbol = lookup_symbol<VariableSymbol>(node);
	if (symbol == nullptr)
		symbol = m_factory.create_variable(node, get_owner_symbol());

	// the loop variable is scoped to the loop itself, so sibling loops may
	// reuse the same identifier
	push_scope(symbol);
	declare(symbol);

	if (!(node->get_range_expression() == nullptr))
		node->get_range_expression()->accept(*this);

	if (!(node->get_block() == nullptr))
		node->get_block()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_try_statement(const TryStatementSyntax* node)
{
	if (node == nullptr)
		return;

	if (!(node->get_try_block() == nullptr))
		node->get_try_block()->accept(*this);

	for (CatchClauseSyntax* const& clause : node->get_catch_clauses())
	{
		if (clause->get_identifier().get_type() == TokenType::Unknown)
		{
			if (!(clause->get_body() == nullptr))
				clause->get_body()->accept(*this);

			continue;
		}

		// Scope the catch variable to the catch clause itself so sibling catch
		// clauses in the same function may reuse the same identifier.
		VariableSymbol* symbol = lookup_symbol<VariableSymbol>(clause);

		if (symbol == nullptr)
		{
			symbol = m_factory.create_variable(clause->get_identifier().get_lexeme(), get_owner_symbol());
			get_symbol_table().bind_symbol<VariableSymbol>(clause, symbol);
		}

		push_scope(symbol);
		declare(symbol);

		if (!(clause->get_body() == nullptr))
			clause->get_body()->accept(*this);

		pop_scope();
	}
}

void DeclarationCollector::visit_lambda_expression(const LambdaExpressionSyntax* node)
{
	if (node == nullptr)
		return;

	SyntaxSymbol* owner = get_owner_symbol();

	// the lambda becomes a synthetic capture box: its body is the box's single
	// instance method and captured variables materialize as the box's fields
	StructSymbol* captureBox = get_symbol_table().emplace<StructSymbol>(L"CaptureBox", SyntaxKind::StructDeclaration, owner);
	captureBox->set_accesibility(ACS_PRIVATE);

	MethodSymbol* anonymousMethod = m_factory.create_method(L"Invoke", captureBox, nullptr, LINK_INSTANCE);
	captureBox->on_symbol_declared(anonymousMethod);

	push_scope(anonymousMethod);

	if (!(node->get_parameters() == nullptr))
	{
		const auto parameters = node->get_parameters()->get_parameters();
		for (ParameterSyntax* const& parameter : parameters)
			declare(m_factory.create_parameter(parameter, anonymousMethod));
	}

	DelegateTypeSymbol* delegateType = m_factory.create_delegate(anonymousMethod, owner);
	get_symbol_table().bind_symbol<DelegateTypeSymbol>(node, delegateType);

	// the delegate signature mirrors the anonymous method; the method itself
	// is bound to the parameters list node, so the expression binder can
	// recover it when binding the body
	if (!(node->get_parameters() == nullptr))
		get_symbol_table().bind_symbol<MethodSymbol>(node->get_parameters(), anonymousMethod);

	if (!(node->get_body() == nullptr))
		node->get_body()->accept(*this);

	pop_scope();
}

void DeclarationCollector::visit_statements_block(const StatementsBlockSyntax* node)
{
	if (node == nullptr)
		return;

	// statement blocks introduce an anonymous scope
	// so locals shadow outer bindings instead of colliding with them
	push_scope(nullptr);

	for (StatementSyntax* const& statement : node->get_statements())
		statement->accept(*this);

	pop_scope();
}
