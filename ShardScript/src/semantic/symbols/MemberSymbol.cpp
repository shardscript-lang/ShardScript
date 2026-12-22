#include <shard/semantic/symbols/MemberSymbol.hpp>

using namespace shard;

MemberSymbol::MemberSymbol(std::wstring_view name, const SyntaxKind kind, SyntaxSymbol* parent)
	: SyntaxSymbol(name, kind, parent) { }

MemberSymbol::MemberSymbol(gmt::StringReference name, const SyntaxKind kind, SyntaxSymbol* parent)
	: SyntaxSymbol(name, kind, parent) { }

SymbolLinking MemberSymbol::get_linking() const
{
	return m_linking;
}

void MemberSymbol::set_linking(SymbolLinking linking)
{
	m_linking = linking;
}

SymbolAccesibility MemberSymbol::get_accesibility() const
{
	return m_accesibility;
}

void MemberSymbol::set_accesibility(SymbolAccesibility accesibility)
{
	m_accesibility = accesibility;
}

std::span<const AttributeMetadata> MemberSymbol::get_attributes() const
{
	return m_attributes;
}

void MemberSymbol::set_attributes(std::span<const AttributeMetadata> attributes)
{
	m_attributes = attributes;
}

const AttributeMetadata* MemberSymbol::find_attribute(std::wstring_view name) const
{
	for (const AttributeMetadata& attribute : m_attributes)
	{
		if (attribute.get_name() == name)
			return &attribute;
	}

	return nullptr;
}

bool MemberSymbol::has_attribute(std::wstring_view name) const
{
	return find_attribute(name) != nullptr;
}

bool MemberSymbol::is_member() const
{
	return true;
}