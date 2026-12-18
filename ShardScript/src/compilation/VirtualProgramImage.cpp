#include <shard/compilation/VirtualProgramImage.hpp>

#include <cstring>

using namespace shard;

BytecodeSection& VirtualProgramImage::get_text_section()
{
	return m_textSection;
}

const BytecodeSection& VirtualProgramImage::get_text_section() const
{
	return m_textSection;
}

DataSection& VirtualProgramImage::get_data_section()
{
	return m_dataSection;
}

const DataSection& VirtualProgramImage::get_data_section() const
{
	return m_dataSection;
}

std::uint32_t VirtualProgramImage::add_string_literal(std::size_t offset, std::size_t length)
{
	const std::uint32_t index = static_cast<std::uint32_t>(m_stringLiterals.size());
	m_stringLiterals.push_back(StringLiteral{ offset, length });
	return index;
}

std::uint32_t VirtualProgramImage::intern_string_literal(std::wstring_view value)
{
	const gmt::StringReference key = gmt::intern(value);
	auto existing = m_stringLiteralIndex.find(key);
	if (existing != m_stringLiteralIndex.end())
		return existing->second;

	const std::size_t dataOrigin = m_dataSection.size();
	const std::size_t payloadBytes = value.size() * sizeof(wchar_t);
	const std::size_t totalBytes = payloadBytes + sizeof(wchar_t);
	const std::size_t neededCapacity = dataOrigin + totalBytes;
	if (neededCapacity > m_dataSection.capacity())
		m_dataSection.reserve((std::max)(neededCapacity, m_dataSection.capacity() * 2));

	m_dataSection.resize(neededCapacity);
	if (payloadBytes > 0)
		std::memcpy(m_dataSection.data() + dataOrigin, value.data(), payloadBytes);

	const wchar_t nul = L'\0';
	std::memcpy(m_dataSection.data() + dataOrigin + payloadBytes, &nul, sizeof(wchar_t));

	const std::uint32_t index = add_string_literal(dataOrigin, value.size());
	m_stringLiteralIndex.emplace(key, index);
	return index;
}

const VirtualProgramImage::StringLiteral& VirtualProgramImage::get_string_literal(std::uint32_t index) const
{
	return m_stringLiterals.at(index);
}

std::size_t VirtualProgramImage::get_string_literal_count() const
{
	return m_stringLiterals.size();
}

void VirtualProgramImage::set_entry_point(MethodSymbol* method)
{
	m_entryPoint = method;
}

MethodSymbol* VirtualProgramImage::get_entry_point() const
{
	return m_entryPoint;
}

void VirtualProgramImage::set_static_initializer(MethodSymbol* method)
{
	m_staticInitializer = method;
}

MethodSymbol* VirtualProgramImage::get_static_initializer() const
{
	return m_staticInitializer;
}