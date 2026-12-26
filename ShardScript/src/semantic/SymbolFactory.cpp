#include <shard/semantic/SymbolFactory.hpp>

#include <shard/lexical/SyntaxFacts.hpp>
#include <shard/parsing/SyntaxKind.hpp>
#include <shard/parsing/nodes/directives/NamespaceDirectiveSyntax.hpp>
#include <shard/parsing/nodes/lists/ParametersListSyntax.hpp>
#include <shard/parsing/nodes/loops/ForInStatementSyntax.hpp>
#include <shard/parsing/nodes/members/AccessorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/ConstructorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/DestructorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/DelegateDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/EnumDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/FieldDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/FunctionDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/IndexatorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/InterfaceDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/OperatorDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/PropertyDeclarationSyntax.hpp>
#include <shard/parsing/nodes/members/StructDeclarationSyntax.hpp>
#include <shard/parsing/nodes/statements/VariableStatementSyntax.hpp>
#include <shard/parsing/nodes/types/ArrayTypeSyntax.hpp>
#include <shard/parsing/nodes/types/GenericTypeSyntax.hpp>
#include <shard/parsing/nodes/types/NullableTypeSyntax.hpp>

#include <shard/libframework/FuncCallState.hpp>
#include <shard/pragmatic/TypeShape.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DestructorSymbol.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/EnumSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/IndexatorSymbol.hpp>
#include <shard/semantic/symbols/InterfaceSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NamespaceSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/OperatorSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>
#include <shard/semantic/symbols/VariableSymbol.hpp>

#include <gmt/Containers.hpp>

#include <string>

using namespace shard;

namespace
{
	gmt::wstring concat(std::wstring_view left, std::wstring_view right)
	{
		gmt::wstring result;
		result.reserve(left.size() + right.size());
		result.append(left);
		result.append(right);
		return result;
	}

	constexpr std::wstring_view FlagSeparator = L" | ";

	void enum_to_string(FuncCallState& context)
	{
		const ObjectInstance receiver = context.get_argument(0);
		const std::int64_t value = receiver.as_integer();
		const TypeShape* shape = receiver.get_shape();
		StructSymbol* baseType = shape != nullptr ? shape->get_base_type() : nullptr;

		if (baseType == nullptr || baseType->get_kind() != SyntaxKind::EnumDeclaration)
		{
			context.set_return_string(std::to_wstring(value));
			return;
		}

		EnumSymbol* enumSymbol = static_cast<EnumSymbol*>(baseType);

		// an exact value wins for plain enums and for named flag combinations
		for (FieldSymbol* field : enumSymbol->fields)
		{
			if (field != nullptr && field->get_is_enum_value() && field->get_enum_value() == value)
			{
				context.set_return_string(field->get_name());
				return;
			}
		}

		if (!enumSymbol->get_is_flags() || value == 0)
		{
			context.set_return_string(std::to_wstring(value));
			return;
		}

		auto take_flag = [value](FieldSymbol* field, std::int64_t& remaining) -> FieldSymbol*
		{
			if (field == nullptr || !field->get_is_enum_value())
				return nullptr;

			const std::int64_t fieldValue = field->get_enum_value();
			if (fieldValue == 0 || (value & fieldValue) != fieldValue)
				return nullptr;

			// bits already named by an earlier field are not repeated
			if ((remaining & fieldValue) != fieldValue)
				return nullptr;

			remaining &= ~fieldValue;
			return field;
		};

		std::int64_t remaining = value;
		std::size_t totalLength = 0;
		std::size_t componentCount = 0;
		for (FieldSymbol* field : enumSymbol->fields)
		{
			FieldSymbol* matched = take_flag(field, remaining);
			if (matched == nullptr)
				continue;

			totalLength += matched->get_name().size();
			if (componentCount > 0)
				totalLength += FlagSeparator.size();

			++componentCount;
		}

		std::wstring remainderText;
		if (remaining != 0)
		{
			remainderText = std::to_wstring(remaining);
			totalLength += remainderText.size();
			if (componentCount > 0)
				totalLength += FlagSeparator.size();

			++componentCount;
		}

		if (componentCount == 0)
		{
			context.set_return_string(std::to_wstring(value));
			return;
		}

		std::wstring result;
		result.reserve(totalLength);

		remaining = value;
		bool first = true;
		for (FieldSymbol* field : enumSymbol->fields)
		{
			FieldSymbol* matched = take_flag(field, remaining);
			if (matched == nullptr)
				continue;

			if (!first)
				result.append(FlagSeparator);

			result.append(matched->get_name());
			first = false;
		}

		if (!remainderText.empty())
		{
			if (!first)
				result.append(FlagSeparator);

			result.append(remainderText);
		}

		context.set_return_string(result);
	}

	void make_enum_printable(SymbolTable& table, EnumSymbol* symbol)
	{
		StructSymbol* printable = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::IPrintable));
		if (printable == nullptr)
			return;

		MethodSymbol* toString = table.emplace<MethodSymbol>(L"to_string", symbol);
		toString->set_return_type(table.get_string_primitive());
		toString->set_accesibility(ACS_PUBLIC);
		toString->set_linking(LINK_INSTANCE);
		toString->set_calling_convention(CallingConvention::NativeSync);
		toString->set_function_pointer(reinterpret_cast<void*>(&enum_to_string));
		toString->set_effects_computed(true);

		symbol->on_symbol_declared(toString);
		symbol->interfaces.push_back(printable);
	}
}

void SymbolFactory::apply_modifiers(std::span<const SyntaxToken> modifiers, MemberSymbol& symbol)
{
	SymbolAccesibility accesibility = symbol.get_accesibility();
	SymbolLinking linking = symbol.get_linking();

	for (const SyntaxToken& modifier : modifiers)
	{
		switch (modifier.get_type())
		{
			case TokenType::PublicKeyword:
			{
				accesibility = SymbolAccesibility::Public;
				break;
			}

			case TokenType::PrivateKeyword:
			{
				accesibility = SymbolAccesibility::Private;
				break;
			}

			case TokenType::StaticKeyword:
			{
				linking = LINK_STATIC;
				break;
			}

			default:
				break;
		}
	}

	symbol.set_accesibility(accesibility);
	symbol.set_linking(linking);
}

NamespaceSymbol* shard::SymbolFactory::create_namespace(const NamespaceDirectiveSyntax* node)
{
	NamespaceSymbol* current = m_table->get_root_namespace();
	for (const SyntaxToken& token : node->get_qualifier())
		current = current->lookup_or_create(token.get_lexeme(), *m_table);

	return current;
}

NamespaceSymbol* SymbolFactory::create_namespace(std::wstring_view qualifiedName)
{
	NamespaceSymbol* current = m_table->get_root_namespace();

	std::size_t start = 0;
	while (true)
	{
		const std::size_t separator = qualifiedName.find(L"::", start);
		if (separator == std::wstring_view::npos)
		{
			if (start < qualifiedName.size())
				current = current->lookup_or_create(qualifiedName.substr(start), *m_table);

			break;
		}

		current = current->lookup_or_create(qualifiedName.substr(start, separator - start), *m_table);
		start = separator + 2;
	}

	return current;
}

StructSymbol* SymbolFactory::create_struct(const StructDeclarationSyntax* node, SyntaxSymbol* parent)
{
	StructSymbol* symbol = m_table->emplace<StructSymbol>(node->get_identifier().get_lexeme(), SyntaxKind::StructDeclaration, parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<StructSymbol>(node, symbol);
}

StructSymbol* SymbolFactory::create_struct(std::wstring_view name, SyntaxSymbol* parent)
{
	StructSymbol* symbol = m_table->emplace<StructSymbol>(name, SyntaxKind::StructDeclaration, parent);
	symbol->set_accesibility(ACS_PRIVATE);
	return symbol;
}

InterfaceSymbol* SymbolFactory::create_interface(const InterfaceDeclarationSyntax* node, SyntaxSymbol* parent)
{
	InterfaceSymbol* symbol = m_table->emplace<InterfaceSymbol>(node->get_identifier().get_lexeme(), parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<InterfaceSymbol>(node, symbol);
}

InterfaceSymbol* SymbolFactory::create_interface(std::wstring_view name, SyntaxSymbol* parent, SymbolAccesibility accesibility)
{
	InterfaceSymbol* symbol = m_table->emplace<InterfaceSymbol>(name, parent);
	symbol->set_accesibility(accesibility);
	return symbol;
}

EnumSymbol* SymbolFactory::create_enum(const EnumDeclarationSyntax* node, SyntaxSymbol* parent)
{
	EnumSymbol* symbol = m_table->emplace<EnumSymbol>(node->get_identifier().get_lexeme(), parent);
	symbol->set_is_flags(node->get_is_flags());
	apply_modifiers(node->get_modifiers(), *symbol);
	make_enum_printable(*m_table, symbol);
	return m_table->bind_symbol<EnumSymbol>(node, symbol);
}

EnumSymbol* SymbolFactory::create_enum(std::wstring_view name, SyntaxSymbol* parent, bool isFlags)
{
	EnumSymbol* symbol = m_table->emplace<EnumSymbol>(name, parent);
	symbol->set_is_flags(isFlags);
	symbol->set_accesibility(ACS_PRIVATE);
	make_enum_printable(*m_table, symbol);
	return symbol;
}

FieldSymbol* SymbolFactory::create_field(const FieldDeclarationSyntax* node, SyntaxSymbol* parent)
{
	FieldSymbol* symbol = m_table->emplace<FieldSymbol>(node->get_identifier().get_lexeme(), parent);
	symbol->set_accesibility(ACS_PRIVATE);

	for (const SyntaxToken& modifier : node->get_modifiers())
	{
		if (modifier.get_type() == TokenType::WeakKeyword)
		{
			symbol->set_is_weak(true);
			break;
		}
	}

	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<FieldSymbol>(node, symbol);
}

FieldSymbol* SymbolFactory::create_field(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* type, SymbolLinking linking)
{
	FieldSymbol* symbol = m_table->emplace<FieldSymbol>(name, parent);
	symbol->set_return_type(type);
	symbol->set_linking(linking);
	symbol->set_accesibility(ACS_PRIVATE);
	return symbol;
}

FieldSymbol* SymbolFactory::create_enum_field(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* enumType, std::int64_t value)
{
	FieldSymbol* symbol = m_table->emplace<FieldSymbol>(name, parent);
	symbol->set_return_type(enumType);
	symbol->set_linking(LINK_STATIC);
	symbol->set_accesibility(ACS_PUBLIC);
	symbol->set_is_enum_value(true);
	symbol->set_enum_value(value);
	return symbol;
}

FieldSymbol* SymbolFactory::create_backing_field(PropertySymbol* property, SyntaxSymbol* parent)
{
	static constexpr std::wstring_view suffix = L">k__BackingField";
	const std::wstring_view propertyName = property->get_name();

	gmt::wstring backingName;
	backingName.reserve(1 + propertyName.size() + suffix.size());
	backingName.append(L"<");
	backingName.append(propertyName);
	backingName.append(suffix);

	FieldSymbol* backingField = create_field(backingName, parent, property->get_return_type(), property->get_linking());
	property->set_backing_field(backingField);
	return backingField;
}

PropertySymbol* SymbolFactory::create_property(const PropertyDeclarationSyntax* node, SyntaxSymbol* parent)
{
	PropertySymbol* symbol = m_table->emplace<PropertySymbol>(node->get_identifier().get_lexeme(), SyntaxKind::PropertyDeclaration, parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<PropertySymbol>(node, symbol);
}

PropertySymbol* SymbolFactory::create_property(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* returnType, SymbolLinking linking)
{
	PropertySymbol* symbol = m_table->emplace<PropertySymbol>(name, SyntaxKind::PropertyDeclaration, parent);
	symbol->set_return_type(returnType);
	symbol->set_linking(linking);
	symbol->set_accesibility(ACS_PRIVATE);
	return symbol;
}

MethodSymbol* SymbolFactory::create_method(const FunctionDeclarationSyntax* node, SyntaxSymbol* parent)
{
	MethodSymbol* symbol = m_table->emplace<MethodSymbol>(node->get_identifier().get_lexeme(), parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<MethodSymbol>(node, symbol);
}

MethodSymbol* SymbolFactory::create_method(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* returnType, SymbolLinking linking)
{
	MethodSymbol* symbol = m_table->emplace<MethodSymbol>(name, parent);
	symbol->set_return_type(returnType);
	symbol->set_linking(linking);
	symbol->set_accesibility(ACS_PRIVATE);
	return symbol;
}

OperatorSymbol* SymbolFactory::create_operator(const OperatorDeclarationSyntax* node, SyntaxSymbol* parent)
{
	const TokenType operatorToken = node->get_operator_token().get_type();
	OperatorSymbol* symbol = m_table->emplace<OperatorSymbol>(get_operator_method_name(operatorToken), operatorToken, parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<OperatorSymbol>(node, symbol);
}

ConstructorSymbol* SymbolFactory::create_constructor(const ConstructorDeclarationSyntax* node, SyntaxSymbol* parent)
{
	ConstructorSymbol* symbol = m_table->emplace<ConstructorSymbol>(parent);
	symbol->set_return_type(m_table->get_void_primitive());
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<ConstructorSymbol>(node, symbol);
}

ConstructorSymbol* SymbolFactory::create_constructor(SyntaxSymbol* parent, SymbolAccesibility accesibility)
{
	ConstructorSymbol* symbol = m_table->emplace<ConstructorSymbol>(parent);
	symbol->set_return_type(m_table->get_void_primitive());
	symbol->set_accesibility(accesibility);
	return symbol;
}

DestructorSymbol* SymbolFactory::create_destructor(const DestructorDeclarationSyntax* node, SyntaxSymbol* parent)
{
	DestructorSymbol* symbol = m_table->emplace<DestructorSymbol>(parent);
	symbol->set_return_type(m_table->get_void_primitive());
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<DestructorSymbol>(node, symbol);
}

DestructorSymbol* SymbolFactory::create_destructor(SyntaxSymbol* parent, SymbolAccesibility accesibility)
{
	DestructorSymbol* symbol = m_table->emplace<DestructorSymbol>(parent);
	symbol->set_return_type(m_table->get_void_primitive());
	symbol->set_linking(LINK_INSTANCE);
	symbol->set_accesibility(accesibility);
	return symbol;
}

AccessorSymbol* SymbolFactory::create_accessor(const AccessorDeclarationSyntax* node, PropertySymbol* property)
{
	const std::wstring_view propertyName = property->get_name();
	const std::wstring_view keyword = node->get_keyword().get_lexeme();

	gmt::wstring accessorName;
	accessorName.reserve(propertyName.size() + 1 + keyword.size());
	accessorName.append(propertyName);
	accessorName.append(L"_");
	accessorName.append(keyword);

	AccessorSymbol* symbol = m_table->emplace<AccessorSymbol>(accessorName, property);
	symbol->set_accesibility(property->get_accesibility());
	apply_modifiers(node->get_modifiers(), *symbol);
	symbol->set_linking(property->get_linking());

	switch (node->get_keyword().get_type())
	{
		case TokenType::GetKeyword:
		{
			symbol->set_return_type(property->get_return_type());
			property->set_getter(symbol);
			break;
		}

		case TokenType::SetKeyword:
		{
			// indexator setters receive the index parameters first and the
			// implicit 'value' parameter last, matching the call-site layout;
			// the type binder appends them in that order
			if (property->get_kind() != SyntaxKind::IndexatorDeclaration)
			{
				ParameterSymbol* valueParam = create_parameter(L"value", symbol, property->get_return_type());
				symbol->on_symbol_declared(valueParam);
			}

			symbol->set_return_type(m_table->get_void_primitive());
			property->set_setter(symbol);
			break;
		}

		default:
			break;
	}

	return m_table->bind_symbol<AccessorSymbol>(node, symbol);
}

AccessorSymbol* SymbolFactory::create_getter(PropertySymbol* property)
{
	AccessorSymbol* symbol = m_table->emplace<AccessorSymbol>(concat(L"get_", property->get_name()), property);
	symbol->set_accesibility(ACS_PUBLIC);
	symbol->set_linking(property->get_linking());
	symbol->set_return_type(property->get_return_type());

	property->set_getter(symbol);
	return symbol;
}

AccessorSymbol* SymbolFactory::create_setter(PropertySymbol* property)
{
	AccessorSymbol* symbol = m_table->emplace<AccessorSymbol>(concat(L"set_", property->get_name()), property);
	symbol->set_accesibility(ACS_PUBLIC);
	symbol->set_linking(property->get_linking());
	symbol->set_return_type(m_table->get_void_primitive());

	ParameterSymbol* valueParam = create_parameter(L"value", symbol, property->get_return_type());
	symbol->on_symbol_declared(valueParam);

	property->set_setter(symbol);
	return symbol;
}

IndexatorSymbol* SymbolFactory::create_indexator(const IndexatorDeclarationSyntax* node, SyntaxSymbol* parent)
{
	IndexatorSymbol* symbol = m_table->emplace<IndexatorSymbol>(L"index", parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	return m_table->bind_symbol<IndexatorSymbol>(node, symbol);
}

IndexatorSymbol* SymbolFactory::create_indexator(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* returnType)
{
	IndexatorSymbol* symbol = m_table->emplace<IndexatorSymbol>(name, parent);
	symbol->set_return_type(returnType);
	symbol->set_accesibility(ACS_PUBLIC);
	symbol->set_linking(LINK_INSTANCE);
	return symbol;
}

IndexatorSymbol* SymbolFactory::create_indexator(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* returnType, gmt::vector<ParameterSymbol*> parameters)
{
	IndexatorSymbol* symbol = create_indexator(name, parent, returnType);
	for (ParameterSymbol* const& parameter : parameters)
		symbol->on_symbol_declared(parameter);

	return symbol;
}

ParameterSymbol* SymbolFactory::create_parameter(const ParameterSyntax* node, SyntaxSymbol* parent)
{
	ParameterSymbol* symbol = m_table->emplace<ParameterSymbol>(node->get_identifier().get_lexeme(), parent);
	return m_table->bind_symbol<ParameterSymbol>(node, symbol);
}

ParameterSymbol* SymbolFactory::create_parameter(std::wstring_view name, SyntaxSymbol* parent)
{
	return m_table->emplace<ParameterSymbol>(name, parent);
}

ParameterSymbol* SymbolFactory::create_parameter(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* type)
{
	ParameterSymbol* symbol = m_table->emplace<ParameterSymbol>(name, parent);
	symbol->set_type(type);
	return symbol;
}

ParameterSymbol* SymbolFactory::create_parameter(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* type, EscapeContract escapeContract)
{
	ParameterSymbol* symbol = m_table->emplace<ParameterSymbol>(gmt::intern(name), parent, escapeContract);
	symbol->set_type(type);
	return symbol;
}

VariableSymbol* SymbolFactory::create_variable(const VariableStatementSyntax* node, SyntaxSymbol* parent)
{
	VariableSymbol* symbol = m_table->emplace<VariableSymbol>(node->get_identifier().get_lexeme(), parent);
	return m_table->bind_symbol<VariableSymbol>(node, symbol);
}

VariableSymbol* SymbolFactory::create_variable(const ForInStatementSyntax* node, SyntaxSymbol* parent)
{
	VariableSymbol* symbol = m_table->emplace<VariableSymbol>(node->get_identifier().get_lexeme(), parent);
	return m_table->bind_symbol<VariableSymbol>(node, symbol);
}

VariableSymbol* SymbolFactory::create_variable(std::wstring_view name, SyntaxSymbol* parent)
{
	return m_table->emplace<VariableSymbol>(name, parent);
}

VariableSymbol* SymbolFactory::create_variable(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* type)
{
	VariableSymbol* symbol = m_table->emplace<VariableSymbol>(name, parent);
	symbol->set_type(type);
	return symbol;
}

TypeParameterSymbol* SymbolFactory::create_type_parameter(std::wstring_view name, StructSymbol* parent)
{
	TypeParameterSymbol* symbol = m_table->emplace<TypeParameterSymbol>(name, parent);
	symbol->set_type_argument_index(static_cast<std::uint16_t>(parent->type_parameters.size()));
	return symbol;
}

TypeParameterSymbol* SymbolFactory::create_type_parameter(std::wstring_view name, MethodSymbol* parent)
{
	TypeParameterSymbol* symbol = m_table->emplace<TypeParameterSymbol>(name, parent);
	symbol->set_type_argument_index(static_cast<std::uint16_t>(parent->get_type_parameters().size()));
	return symbol;
}

DelegateTypeSymbol* SymbolFactory::create_delegate(const DelegateDeclarationSyntax* node, SyntaxSymbol* parent)
{
	DelegateTypeSymbol* symbol = m_table->emplace<DelegateTypeSymbol>(node->get_identifier().get_lexeme(), parent);
	apply_modifiers(node->get_modifiers(), *symbol);
	symbol->set_return_type(m_table->get_void_primitive());

	if (!(node->get_parameters_list() == nullptr))
	{
		auto& parameters = const_cast<gmt::vector<ParameterSymbol*>&>(symbol->get_parameters());
		for (ParameterSyntax* const& parameter : node->get_parameters_list()->get_parameters())
			parameters.push_back(create_parameter(parameter, symbol));
	}

	return m_table->bind_symbol<DelegateTypeSymbol>(node, symbol);
}

DelegateTypeSymbol* SymbolFactory::create_delegate(MethodSymbol* method, SyntaxSymbol* parent)
{
	DelegateTypeSymbol* symbol = m_table->emplace<DelegateTypeSymbol>(method->get_name(), parent);
	symbol->set_accesibility(ACS_PUBLIC);
	symbol->set_return_type(method->get_return_type());
	symbol->set_is_async(method->get_is_async());

	for (ParameterSymbol* const& parameter : method->get_parameters())
		symbol->on_symbol_declared(parameter);

	for (TypeParameterSymbol* const& typeParameter : method->get_type_parameters())
		symbol->on_symbol_declared(typeParameter);

	return symbol;
}

DelegateTypeSymbol* SymbolFactory::create_delegate(std::wstring_view name, SyntaxSymbol* parent, StructSymbol* returnType, gmt::vector<ParameterSymbol*> parameters)
{
	DelegateTypeSymbol* symbol = m_table->emplace<DelegateTypeSymbol>(name, parent);
	symbol->set_accesibility(ACS_PUBLIC);
	symbol->set_return_type(returnType);
	symbol->set_parameters(parameters);
	return symbol;
}

ArrayTypeSymbol* SymbolFactory::create_array_type(const ArrayTypeSyntax* node, StructSymbol* underlayingType)
{
	ArrayTypeSymbol* symbol = m_table->find_or_create_array_type(underlayingType);
	return m_table->bind_symbol<ArrayTypeSymbol>(node, symbol);
}

ArrayTypeSymbol* SymbolFactory::create_array_type(StructSymbol* underlayingType)
{
	return m_table->find_or_create_array_type(underlayingType);
}

ArrayTypeSymbol* SymbolFactory::create_array_type(StructSymbol* underlayingType, std::size_t size)
{
	return m_table->find_or_create_array_type(underlayingType, size);
}

NullableTypeSymbol* SymbolFactory::create_nullable_type(const NullableTypeSyntax* node, StructSymbol* underlayingType)
{
	NullableTypeSymbol* symbol = m_table->find_or_create_nullable_type(underlayingType);
	return m_table->bind_symbol<NullableTypeSymbol>(node, symbol);
}

NullableTypeSymbol* SymbolFactory::create_nullable_type(StructSymbol* underlayingType)
{
	return m_table->find_or_create_nullable_type(underlayingType);
}

GenericTypeSymbol* SymbolFactory::create_generic_type(const GenericTypeSyntax* node, StructSymbol* underlayingType)
{
	GenericTypeSymbol* symbol = m_table->find_or_create_generic_type(underlayingType, {});
	return m_table->bind_symbol<GenericTypeSymbol>(node, symbol);
}

GenericTypeSymbol* SymbolFactory::create_generic_type(StructSymbol* underlayingType)
{
	return m_table->find_or_create_generic_type(underlayingType, {});
}

GenericTypeSymbol* SymbolFactory::create_generic_type(StructSymbol* underlayingType, std::span<StructSymbol* const> typeArguments)
{
	return m_table->find_or_create_generic_type(underlayingType, typeArguments);
}
