#include <shard/pragmatic/TypeShape.hpp>

#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>

using namespace shard;

TypeShape::TypeShape(StructSymbol* baseType, std::span<StructSymbol* const> genericArguments)
	: m_baseType(baseType)
{
	m_genericArguments.assign(genericArguments.begin(), genericArguments.end());
}

void TypeShape::set_vtable(gmt::vector<MethodSymbol*> entries)
{
	m_vtable = std::move(entries);
}

StructSymbol* RuntimeTypeArgument::to_symbol(SymbolTable& table) const
{
	const TypeShape* resolved = shape();
	if (resolved == nullptr)
		return nullptr;

	StructSymbol* base = resolved->get_base_type();
	if (base == nullptr)
		return nullptr;

	if (is_nullable() && base->get_kind() != SyntaxKind::NullableType)
		return table.find_or_create_nullable_type(base);

	return base;
}