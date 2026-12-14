#include <shard/semantic/symbols/GenericTypeSymbol.hpp>

#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

using namespace shard;

GenericTypeSymbol::GenericTypeSymbol(StructSymbol* underlayingType, SyntaxSymbol* parent)
	: StructSymbol(underlayingType->get_name_reference(), SyntaxKind::GenericType, parent)
	, m_underlayingType(underlayingType)
{
}

StructSymbol* GenericTypeSymbol::get_underlaying_type() const
{
	return m_underlayingType;
}

const gmt::FlatMap<gmt::StringReference, StructSymbol*>& GenericTypeSymbol::get_type_arguments() const
{
	return m_typeArguments;
}

bool GenericTypeSymbol::add_type_parameter(TypeParameterSymbol* typeParameter, StructSymbol* argumentType)
{
	const bool inserted = m_typeArguments.try_emplace(typeParameter->get_name_reference(), argumentType);
	if (!inserted)
		return false;

	const std::uint16_t index = typeParameter->get_type_argument_index();
	if (index < m_underlayingType->type_parameters.size() && m_underlayingType->type_parameters[index] == typeParameter)
	{
		while (m_indexedArguments.size() <= index)
			m_indexedArguments.push_back(nullptr);

		m_indexedArguments[index] = argumentType;
	}

	return true;
}

StructSymbol* GenericTypeSymbol::substitute_type_parameter(TypeParameterSymbol* typeParameter) const
{
	if (typeParameter == nullptr || m_underlayingType == nullptr)
		return nullptr;

	const auto& parameters = m_underlayingType->type_parameters;
	const std::uint16_t index = typeParameter->get_type_argument_index();
	if (index < parameters.size() && parameters[index] == typeParameter)
	{
		if (index < m_indexedArguments.size())
			return m_indexedArguments[index];

		StructSymbol* const* argument = m_typeArguments.find(typeParameter->get_name_reference());
		return argument != nullptr ? *argument : nullptr;
	}

	// type parameters substitute by name, so a foreign parameter that happens
	// to share a name with one of this type's own (a method's T against the
	// receiver's T) must not resolve through this construction
	bool owned = false;
	for (TypeParameterSymbol* parameter : parameters)
	{
		if (parameter == typeParameter)
		{
			owned = true;
			break;
		}
	}

	if (!owned)
		return nullptr;

	StructSymbol* const* argument = m_typeArguments.find(typeParameter->get_name_reference());
	if (argument == nullptr)
		return nullptr;

	return *argument;
}