#include <shard/semantic/symbols/GenericMethodSymbol.hpp>

#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>
#include <gmt/Interner.hpp>

using namespace shard;

GenericMethodSymbol::GenericMethodSymbol(MethodSymbol* underlayingMethod, SyntaxSymbol* parent)
	: MethodSymbol(gmt::intern(underlayingMethod->get_name()), SyntaxKind::FunctionDeclaration, parent), m_underlayingMethod(underlayingMethod) { }

MethodSymbol* GenericMethodSymbol::get_underlaying_method() const
{
	return m_underlayingMethod;
}

bool GenericMethodSymbol::get_is_generic_instantiation() const
{
	return true;
}

const gmt::vector<ParameterSymbol*>& GenericMethodSymbol::get_parameters() const
{
	return m_underlayingMethod != nullptr ? m_underlayingMethod->get_parameters() : MethodSymbol::get_parameters();
}

std::span<StructSymbol* const> GenericMethodSymbol::get_type_arguments() const
{
	return m_typeArguments.span();
}

void GenericMethodSymbol::set_type_arguments(std::span<StructSymbol* const> typeArguments)
{
	m_typeArguments.clear();
	for (StructSymbol* argument : typeArguments)
		m_typeArguments.push_back(argument);
}
