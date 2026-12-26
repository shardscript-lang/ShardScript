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

DestructorSymbol* GenericTypeSymbol::get_destructor() const
{
	return m_underlayingType != nullptr ? m_underlayingType->get_destructor() : nullptr;
}

std::span<StructSymbol* const> GenericTypeSymbol::get_type_arguments() const
{
	return m_indexedArguments.span();
}

bool GenericTypeSymbol::add_type_parameter(TypeParameterSymbol* typeParameter, StructSymbol* argumentType)
{
	if (typeParameter == nullptr || m_underlayingType == nullptr)
		return false;

	const auto& parameters = m_underlayingType->type_parameters;
	std::size_t slot = parameters.size();
	const std::uint16_t index = typeParameter->get_type_argument_index();
	if (index < parameters.size() && parameters[index] == typeParameter)
	{
		slot = index;
	}
	else
	{
		for (std::size_t i = 0; i < parameters.size(); ++i)
		{
			if (parameters[i] == typeParameter)
			{
				slot = i;
				break;
			}
		}
	}

	if (slot >= parameters.size())
		return false;

	while (m_indexedArguments.size() <= slot)
		m_indexedArguments.push_back(nullptr);

	if (m_indexedArguments[slot] != nullptr)
		return false;

	m_indexedArguments[slot] = argumentType;
	return true;
}

StructSymbol* GenericTypeSymbol::substitute_type_parameter(TypeParameterSymbol* typeParameter) const
{
	if (typeParameter == nullptr || m_underlayingType == nullptr)
		return nullptr;

	const auto& parameters = m_underlayingType->type_parameters;
	const std::uint16_t index = typeParameter->get_type_argument_index();
	if (index < parameters.size() && parameters[index] == typeParameter)
		return index < m_indexedArguments.size() ? m_indexedArguments[index] : nullptr;

	// type parameters substitute by identity, so a foreign parameter that happens
	// to share a name with one of this type's own (a method's T against the
	// receiver's T) must not resolve through this construction
	for (std::size_t i = 0; i < parameters.size(); ++i)
	{
		if (parameters[i] == typeParameter)
			return i < m_indexedArguments.size() ? m_indexedArguments[i] : nullptr;
	}

	return nullptr;
}