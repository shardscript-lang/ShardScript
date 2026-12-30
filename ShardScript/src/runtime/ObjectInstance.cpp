#include <shard/runtime/ObjectInstance.hpp>

#include <shard/pragmatic/TypeShape.hpp>
#include <shard/runtime/GarbageCollector.hpp>
#include <shard/runtime/ObjectHeader.hpp>

#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Allocator.hpp>

#include <initializer_list>
#include <stdexcept>
#include <string>

using namespace shard;

namespace
{
	using ValueKind = TypeShape::ValueKind;

	constexpr std::uint32_t kind_bit(ValueKind kind)
	{
		return 1u << static_cast<unsigned>(kind);
	}

	constexpr std::uint32_t kinds_of(std::initializer_list<ValueKind> kinds)
	{
		std::uint32_t mask = 0;
		for (ValueKind kind : kinds)
			mask |= kind_bit(kind);

		return mask;
	}

	constexpr std::size_t integral_width(ValueKind kind)
	{
		// bytes a value of this kind occupies, 0 when it is not integral; indexed by
		// ValueKind so the hot accessors do not run a switch per read
		std::size_t IntegralWidths[] =
		{
			0,								// Unknown
			0,								// Void
			0,								// Boolean
			sizeof(std::uint8_t),			// Byte
			sizeof(wchar_t),				// Char
			sizeof(std::int64_t),			// Integer
			sizeof(std::int64_t),			// NativeInteger
			0,								// Float
			0,								// String
			sizeof(std::int64_t),			// Enum
			0,								// Array
			0,								// Reference
		};

		const std::size_t index = static_cast<std::size_t>(kind);
		return index < (sizeof(IntegralWidths) / sizeof(IntegralWidths[0])) ? IntegralWidths[index] : 0;
	}

	constexpr std::uint32_t IntegralKinds = kinds_of({ ValueKind::Byte, ValueKind::Char, ValueKind::Integer, ValueKind::NativeInteger, ValueKind::Enum });

	std::string narrow(std::wstring_view text)
	{
		std::string result;
		result.reserve(text.size());
		for (const wchar_t symbol : text)
			result.push_back(symbol < 128 ? static_cast<char>(symbol) : '?');

		return result;
	}

	std::string describe(const TypeShape* shape)
	{
		if (shape == nullptr || shape->get_base_type() == nullptr)
			return "?";

		return narrow(shape->get_base_type()->get_name());
	}
}

ObjectInstance::ObjectInstance()
	: m_shape(nullptr)
	, m_memory(nullptr)
{ }

ObjectInstance::ObjectInstance(const TypeShape* shape, std::byte* memory, GarbageCollector* collector)
	: m_shape(shape)
	, m_memory(memory)
	, m_collector(collector)
{ }

const TypeShape* ObjectInstance::get_concrete_shape() const
{
	if ((m_memory == nullptr) || (m_shape == nullptr) || !m_shape->is_reference())
		return m_shape;

	return header_of(m_memory)->shape;
}

std::uint32_t ObjectInstance::resolve_field_slot(FieldSymbol* field)
{
	if (field == nullptr)
		throw std::invalid_argument("field symbol is null");

	if (field->has_slot_index())
		return field->get_slot_index();

	if (field->get_linking() == LINK_STATIC)
		throw std::invalid_argument("cannot access static field as an instance slot");

	StructSymbol* owner = gmt::as<StructSymbol>(field->get_parent());
	if (owner == nullptr)
		throw std::invalid_argument("field symbol has no owning struct");

	std::uint32_t ordinal = 0;
	for (FieldSymbol* candidate : owner->fields)
	{
		if ((candidate == nullptr) || (candidate->get_return_type() == nullptr))
			continue;

		if (candidate->get_linking() == LINK_STATIC)
			continue;

		if (candidate == field)
		{
			field->set_slot_index(ordinal);
			return ordinal;
		}

		++ordinal;
	}

	throw std::invalid_argument("field symbol was not found in its owning struct");
}

ObjectInstance ObjectInstance::get_field(std::uint32_t slot) const
{
	if (m_shape == nullptr)
		throw std::runtime_error("field access has no type shape");
	
	if (m_memory == nullptr)
		throw std::runtime_error("field access has no object storage");

	const TypeShape::SlotInfo& info = m_shape->get_slot(slot);

	if (info.isInline)
		return ObjectInstance(info.fieldShape, m_memory + info.offset, m_collector);

	std::byte* fieldPointer = nullptr;
	std::memcpy(&fieldPointer, m_memory + info.offset, sizeof(std::byte*));
	return ObjectInstance(info.fieldShape, fieldPointer, m_collector);
}

ObjectInstance ObjectInstance::get_field(FieldSymbol* field) const
{
	return get_field(resolve_field_slot(field));
}

void ObjectInstance::set_field(std::uint32_t slot, const ObjectInstance& value)
{
	const TypeShape::SlotInfo& info = m_shape->get_slot(slot);
	std::byte* fieldAddress = m_memory + info.offset;

	if (info.isInline)
	{
		if (value == nullptr)
		{
			if (m_collector != nullptr)
				m_collector->clear_payload(fieldAddress, info.fieldShape, GarbageCollector::counts_field_references(m_memory));
			else
				std::memset(fieldAddress, 0, info.fieldShape->get_size());
		}
		else if (m_collector != nullptr)
		{
			m_collector->copy_payload(fieldAddress, value.get_memory(), info.fieldShape, GarbageCollector::counts_field_references(m_memory));
		}
		else
		{
			std::memcpy(fieldAddress, value.get_memory(), info.fieldShape->get_size());
		}

		return;
	}

	if (m_shape->is_native_layout())
	{
		// the payload is a native C struct: references are pointers inline, scalars
		// are the bytes themselves, and nothing here is reference counted
		std::byte* pointer = value == nullptr ? nullptr : value.get_memory();
		std::memcpy(fieldAddress, &pointer, sizeof(std::byte*));
		return;
	}

	// a weak field observes its target: it is neither counted nor released, and the
	// collector clears it when the target is reclaimed
	if (info.isWeak)
	{
		if (m_collector != nullptr)
			m_collector->store_weak_pointer(fieldAddress, value.get_memory());
		else
		{
			std::byte* pointer = value.get_memory();
			std::memcpy(fieldAddress, &pointer, sizeof(std::byte*));
		}

		return;
	}

	// a heap-resident object must be able to count what it holds: an instance that
	// lost its collector on the way here (a re-wrap that did not use retype) would
	// store the pointer silently uncounted, and the value it names could be freed
	// while this object still points at it
	if (m_collector == nullptr && info.fieldShape->is_reference() && !header_of(m_memory)->is_stack_pinned())
		throw std::logic_error("field store into a heap object from an instance without a collector");

	// fields of a heap object own the references they hold; a frame-resident
	// object is kept alive by the frame scan instead, so its stores are uncounted
	const bool counted = !header_of(m_memory)->is_stack_pinned();

	auto store = [&](std::byte* pointer)
	{
		if (m_collector != nullptr)
			m_collector->store_pointer(fieldAddress, pointer, counted);
		else
			std::memcpy(fieldAddress, &pointer, sizeof(std::byte*));
	};

	if (info.fieldShape->is_reference())
	{
		store(value.get_memory());
		return;
	}

	if (value == nullptr)
	{
		store(nullptr);
		return;
	}

	std::byte* fieldPointer = nullptr;
	std::memcpy(&fieldPointer, fieldAddress, sizeof(std::byte*));
	if (fieldPointer == nullptr)
	{
		if (m_collector == nullptr)
			throw std::runtime_error("cannot allocate a value cell without a garbage collector");

		ObjectInstance cell = m_collector->allocate_instance(info.fieldShape);
		fieldPointer = cell.get_memory();
		store(fieldPointer);
	}

	if (m_collector != nullptr)
		m_collector->copy_payload(fieldPointer, value.get_memory(), info.fieldShape, counted);
	else
		std::memcpy(fieldPointer, value.get_memory(), info.fieldShape->get_size());
}

void ObjectInstance::set_field(FieldSymbol* field, const ObjectInstance& value)
{
	set_field(resolve_field_slot(field), value);
}

void ObjectInstance::set_scalar_field(std::uint32_t slot, const ObjectInstance& value)
{
	// the cell is wired up on the first store and kept afterwards, so the byte
	// copy never changes a pointer and no reference count moves
	const TypeShape::SlotInfo& info = m_shape->get_slot(slot);
	std::byte* fieldAddress = m_memory + info.offset;

	if (info.fieldShape->is_reference())
		throw std::logic_error("scalar field store on a reference field");

	if (value == nullptr)
		throw std::logic_error("scalar field store of a null value");

	if (info.isInline)
	{
		std::memcpy(fieldAddress, value.get_memory(), info.fieldShape->get_size());
		return;
	}

	std::byte* fieldPointer = nullptr;
	std::memcpy(&fieldPointer, fieldAddress, sizeof(std::byte*));
	if (fieldPointer == nullptr)
	{
		if (m_collector == nullptr)
			throw std::runtime_error("cannot allocate a value cell without a garbage collector");

		ObjectInstance cell = m_collector->allocate_instance(info.fieldShape);
		fieldPointer = cell.get_memory();
		const bool counted = !header_of(m_memory)->is_stack_pinned();
		m_collector->store_pointer(fieldAddress, fieldPointer, counted);
	}

	std::memcpy(fieldPointer, value.get_memory(), info.fieldShape->get_size());
}

void ObjectInstance::set_scalar_field(FieldSymbol* field, const ObjectInstance& value)
{
	set_scalar_field(resolve_field_slot(field), value);
}

void ObjectInstance::init_reference_field(std::uint32_t slot, const ObjectInstance& value)
{
	// the emitter proved this is the first store into a fresh object, so the
	// fast path only counts the incoming reference
	const TypeShape::SlotInfo& info = m_shape->get_slot(slot);
	std::byte* fieldAddress = m_memory + info.offset;

	if (m_shape->is_native_layout())
	{
		set_field(slot, value);
		return;
	}

	if (info.isWeak)
	{
		set_field(slot, value);
		return;
	}

	std::byte* previous = nullptr;
	std::memcpy(&previous, fieldAddress, sizeof(std::byte*));
	if (previous != nullptr)
	{
		set_field(slot, value);
		return;
	}

	if (info.fieldShape->is_reference() && m_collector == nullptr && !header_of(m_memory)->is_stack_pinned())
		throw std::logic_error("field store into a heap object from an instance without a collector");

	if (!header_of(m_memory)->is_stack_pinned())
	{
		m_collector->store_pointer(fieldAddress, value.get_memory(), true);
	}
	else
	{
		std::byte* pointer = value.get_memory();
		std::memcpy(fieldAddress, &pointer, sizeof(std::byte*));
	}
}

void ObjectInstance::init_reference_field(FieldSymbol* field, const ObjectInstance& value)
{
	init_reference_field(resolve_field_slot(field), value);
}

void ObjectInstance::require_kind(std::uint32_t allowedKinds, const char* accessor) const
{
	if (m_memory == nullptr)
		throw std::logic_error(std::string("type error: ") + accessor + " on a null instance");

	if (m_shape == nullptr)
		throw std::logic_error(std::string("type error: ") + accessor + " without a type shape");

	if ((allowedKinds & kind_bit(m_shape->get_value_kind())) != 0)
		return;

	throw std::logic_error(std::string("type error: ") + accessor + " on '" + describe(m_shape) + "'");
}

void ObjectInstance::require_integral(std::size_t capacity, const char* accessor) const
{
	require_kind(IntegralKinds, accessor);

	const std::size_t width = integral_width(m_shape->get_value_kind());
	if (width > capacity)
		throw std::logic_error(std::string("type error: ") + accessor + " would narrow '" + describe(m_shape) + "' from " + std::to_string(width) + " to " + std::to_string(capacity) + " bytes");
}

bool ObjectInstance::as_boolean() const
{
	require_kind(kind_bit(ValueKind::Boolean), "as_boolean()");

	bool value;
	std::memcpy(&value, m_memory, sizeof(bool));
	return value;
}

std::int64_t ObjectInstance::as_integer() const
{
	require_integral(sizeof(std::int64_t), "as_integer()");

	// lesser integrals hold 1-2 bytes: read exactly those and zero-extend
	const std::size_t width = integral_width(m_shape->get_value_kind());
	if (width < sizeof(std::int64_t))
	{
		std::uint64_t narrowValue = 0;
		std::memcpy(&narrowValue, m_memory, width);
		return static_cast<std::int64_t>(narrowValue);
	}

	std::int64_t value;
	std::memcpy(&value, m_memory, sizeof(std::int64_t));
	return value;
}

double ObjectInstance::as_float() const
{
	require_kind(kind_bit(ValueKind::Float), "as_float()");

	double value;
	std::memcpy(&value, m_memory, sizeof(double));
	return value;
}

wchar_t ObjectInstance::as_char() const
{
	require_integral(sizeof(wchar_t), "as_char()");

	wchar_t value;
	std::memcpy(&value, m_memory, sizeof(wchar_t));
	return value;
}

std::uintptr_t ObjectInstance::as_nint() const
{
	require_integral(sizeof(std::uintptr_t), "as_nint()");

	std::uintptr_t value;
	std::memcpy(&value, m_memory, sizeof(std::uintptr_t));
	return value;
}

std::byte* ObjectInstance::as_pointer() const
{
	// a null reference legitimately yields a null pointer
	if (m_memory == nullptr)
		return nullptr;

	require_kind(kinds_of({ ValueKind::Reference, ValueKind::String, ValueKind::Array, ValueKind::Integer, ValueKind::NativeInteger }), "as_pointer()");

	if (m_shape->is_reference())
		return m_memory;

	std::byte* value;
	std::memcpy(&value, m_memory, sizeof(std::byte*));
	return value;
}

std::wstring_view ObjectInstance::as_string() const
{
	if (m_memory == nullptr)
		return std::wstring_view();

	require_kind(kind_bit(ValueKind::String), "as_string()");

	const std::int64_t length = as_length();
	if (length <= 0)
		return std::wstring_view();

	const wchar_t* data = reinterpret_cast<const wchar_t*>(m_memory + sizeof(std::int64_t));
	return std::wstring_view(data, static_cast<std::size_t>(length));
}

std::int64_t ObjectInstance::as_length() const
{
	require_kind(kinds_of({ ValueKind::String, ValueKind::Array }), "as_length()");

	std::int64_t length;
	std::memcpy(&length, m_memory, sizeof(std::int64_t));
	return length;
}

std::int64_t ObjectInstance::array_length() const
{
	if (m_memory == nullptr)
		return 0;

	return as_length();
}

std::byte* ObjectInstance::element_address(std::int64_t index) const
{
	return m_memory + sizeof(std::int64_t) + static_cast<std::size_t>(index) * sizeof(std::byte*);
}

const TypeShape* ObjectInstance::resolve_element_shape(const TypeShape* elementShape) const
{
	if (elementShape != nullptr)
		return elementShape;

	return m_shape != nullptr ? m_shape->get_element_shape() : nullptr;
}

ObjectInstance ObjectInstance::array_element(std::int64_t index, const TypeShape* elementShape) const
{
	if (m_memory == nullptr)
		return ObjectInstance::null();

	const TypeShape* shape = resolve_element_shape(elementShape);
	if (shape == nullptr)
		throw std::runtime_error("array element access without an element shape");

	if (m_shape != nullptr && m_shape->is_packed_value_array())
	{
		std::byte* inlineSlot = m_memory + sizeof(std::int64_t) + static_cast<std::size_t>(index) * shape->get_size();
		return ObjectInstance(shape, inlineSlot, m_collector);
	}

	std::byte* pointer = nullptr;
	std::memcpy(&pointer, element_address(index), sizeof(std::byte*));
	return ObjectInstance(shape, pointer, m_collector);
}

void ObjectInstance::set_array_element(std::int64_t index, ObjectInstance value, const TypeShape* elementShape)
{
	if (m_memory == nullptr)
		throw std::runtime_error("array element store on a null array");

	const TypeShape* shape = resolve_element_shape(elementShape);
	if (shape == nullptr)
		throw std::runtime_error("array element store without an element shape");

	if (m_shape != nullptr && m_shape->is_packed_value_array())
	{
		std::byte* inlineSlot = m_memory + sizeof(std::int64_t) + static_cast<std::size_t>(index) * shape->get_size();
		const bool counted = GarbageCollector::counts_field_references(m_memory);
		GarbageCollector* owner = m_collector != nullptr ? m_collector : value.get_collector();

		if (value == nullptr)
		{
			if (owner != nullptr)
				owner->clear_payload(inlineSlot, shape, counted);
			else
				std::memset(inlineSlot, 0, shape->get_size());
		}
		else if (owner != nullptr)
		{
			owner->copy_payload(inlineSlot, value.get_memory(), shape, counted);
		}
		else
		{
			std::memcpy(inlineSlot, value.get_memory(), shape->get_size());
		}

		return;
	}

	GarbageCollector* owner = m_collector != nullptr ? m_collector : value.get_collector();
	if (owner == nullptr)
		throw std::runtime_error("array element store from an instance without a collector");

	std::byte* address = element_address(index);
	const bool counted = GarbageCollector::counts_field_references(m_memory);

	if (shape->is_reference() || value == nullptr)
	{
		owner->store_pointer(address, value.get_memory(), counted);
		return;
	}

	std::byte* pointer = nullptr;
	std::memcpy(&pointer, address, sizeof(std::byte*));
	if (pointer == nullptr)
	{
		ObjectInstance cell = owner->allocate_instance(shape);
		pointer = cell.get_memory();
		owner->store_pointer(address, pointer, counted);
	}

	owner->copy_payload(pointer, value.get_memory(), shape, counted);
}

void ObjectInstance::clear_array_element(std::int64_t index)
{
	if (m_memory == nullptr)
		return;

	if (m_shape != nullptr && m_shape->is_packed_value_array())
	{
		const TypeShape* elemShape = m_shape->get_element_shape();
		if (elemShape != nullptr)
		{
			std::byte* inlineSlot = m_memory + sizeof(std::int64_t) + static_cast<std::size_t>(index) * elemShape->get_size();
			if (m_collector != nullptr)
				m_collector->clear_payload(inlineSlot, elemShape, GarbageCollector::counts_field_references(m_memory));
			else
				std::memset(inlineSlot, 0, elemShape->get_size());
		}

		return;
	}

	std::byte* address = element_address(index);
	if (m_collector != nullptr)
	{
		m_collector->store_pointer(address, nullptr, GarbageCollector::counts_field_references(m_memory));
		return;
	}

	std::byte* pointer = nullptr;
	std::memcpy(address, &pointer, sizeof(std::byte*));
}

std::uint8_t* ObjectInstance::byte_array_data() const
{
	if (array_length() <= 0)
		return nullptr;

	if (m_shape != nullptr && m_shape->is_packed_value_array())
		return reinterpret_cast<std::uint8_t*>(m_memory + sizeof(std::int64_t));

	return reinterpret_cast<std::uint8_t*>(array_element(0).get_memory());
}

void ObjectInstance::write_boolean(bool value)
{
	require_kind(kind_bit(ValueKind::Boolean), "write_boolean()");

	std::memcpy(m_memory, &value, sizeof(bool));
}

void ObjectInstance::write_integer(std::int64_t value)
{
	require_kind(kinds_of({ ValueKind::Integer, ValueKind::NativeInteger, ValueKind::Enum }), "write_integer()");

	std::memcpy(m_memory, &value, sizeof(std::int64_t));
}

void ObjectInstance::write_float(double value)
{
	require_kind(kind_bit(ValueKind::Float), "write_double()");

	std::memcpy(m_memory, &value, sizeof(double));
}

void ObjectInstance::write_char(wchar_t value)
{
	require_kind(kind_bit(ValueKind::Char), "write_char()");

	std::memcpy(m_memory, &value, sizeof(wchar_t));
}

void ObjectInstance::write_pointer(std::byte* value)
{
	require_kind(kinds_of({ ValueKind::Reference, ValueKind::String, ValueKind::Array, ValueKind::Integer, ValueKind::NativeInteger }), "write_pointer()");

	std::memcpy(m_memory, &value, sizeof(std::byte*));
}

void ObjectInstance::write_length(std::int64_t value)
{
	require_kind(kinds_of({ ValueKind::String, ValueKind::Array }), "write_length()");

	std::memcpy(m_memory, &value, sizeof(std::int64_t));
}

bool ObjectInstance::equals(const ObjectInstance& other) const
{
	if (is_null() || other.is_null())
		return is_null() && other.is_null();

	const TypeShape* leftShape = get_shape();
	const TypeShape* rightShape = other.get_shape();
	if (leftShape == nullptr || rightShape == nullptr)
		return get_memory() == other.get_memory();

	StructSymbol* leftType = leftShape->get_base_type();
	StructSymbol* rightType = rightShape->get_base_type();

	if (leftType != rightType)
	{
		// a value of a narrower numeric type compares against the wider one
		if (leftType != nullptr && rightType != nullptr)
		{
			if (leftType->get_name() == L"int" && rightType->get_name() == L"float")
				return static_cast<double>(as_integer()) == other.as_float();

			if (leftType->get_name() == L"float" && rightType->get_name() == L"int")
				return as_float() == static_cast<double>(other.as_integer());
		}

		return false;
	}

	if (leftType == nullptr)
		return get_memory() == other.get_memory();

	if (leftType->get_name() == L"int")
		return as_integer() == other.as_integer();

	if (leftType->get_name() == L"float")
		return as_float() == other.as_float();

	if (leftType->get_name() == L"bool")
		return as_boolean() == other.as_boolean();

	if (leftType->get_name() == L"char")
		return as_char() == other.as_char();

	if (leftType->get_name() == L"string")
		return as_string() == other.as_string();

	if (leftShape->is_reference())
		return get_memory() == other.get_memory();

	return std::memcmp(get_memory(), other.get_memory(), leftShape->get_size()) == 0;
}

void ObjectInstance::copy_to(void* destination, bool counted) const
{
	if (destination == nullptr)
		throw std::invalid_argument("copy_to destination cannot be null");

	if (m_shape == nullptr)
		throw std::logic_error("cannot copy_to raw storage without a type shape");

	auto* dest = static_cast<std::byte*>(destination);

	if (m_shape->is_reference())
	{
		if (counted)
		{
			if (m_collector == nullptr)
				throw std::logic_error("counted copy_to of a reference instance requires a collector");

			m_collector->store_pointer(dest, m_memory, true);
		}
		else
		{
			std::memcpy(dest, &m_memory, sizeof(std::byte*));
		}

		return;
	}

	if (m_memory == nullptr)
	{
		if (m_collector != nullptr)
		{
			m_collector->clear_payload(dest, m_shape, counted);
		}
		else
		{
			if (counted && (m_shape->has_non_weak_slots() || m_shape->has_weak_fields()))
				throw std::logic_error("counted copy_to of a value struct with reference fields requires a collector");

			std::memset(dest, 0, m_shape->get_size());
		}

		return;
	}

	if (m_collector != nullptr)
	{
		m_collector->copy_payload(dest, m_memory, m_shape, counted);
	}
	else
	{
		if (counted && (m_shape->has_non_weak_slots() || m_shape->has_weak_fields()))
			throw std::logic_error("counted copy_to of a value struct with reference fields requires a collector");

		if (dest != m_memory)
			std::memcpy(dest, m_memory, m_shape->get_size());
	}
}

void ObjectInstance::copy_to(ObjectInstance destination, bool counted) const
{
	if (destination.is_null() || destination.get_shape() == nullptr)
		throw std::invalid_argument("copy_to destination instance is null or has no type shape");

	const TypeShape* destShape = destination.get_shape();
	if (destShape->get_value_kind() == TypeShape::ValueKind::String || destShape->is_array())
		throw std::logic_error("copy_to cannot overwrite a variable-length string or array payload in place");

	GarbageCollector* collector = m_collector != nullptr ? m_collector : destination.get_collector();

	if (m_memory == nullptr)
	{
		if (collector != nullptr)
		{
			collector->clear_payload(destination.get_memory(), destShape, counted);
		}
		else
		{
			if (counted && (destShape->has_non_weak_slots() || destShape->has_weak_fields()))
				throw std::logic_error("counted copy_to of a struct with reference fields requires a collector");

			std::memset(destination.get_memory(), 0, destShape->get_size());
		}

		return;
	}

	if (m_shape != nullptr && m_shape != destShape && m_shape->get_size() != destShape->get_size())
		throw std::logic_error("copy_to shape mismatch between source and destination");

	if (collector != nullptr)
	{
		collector->copy_payload(destination.get_memory(), m_memory, destShape, counted);
	}
	else
	{
		if (counted && (destShape->has_non_weak_slots() || destShape->has_weak_fields()))
			throw std::logic_error("counted copy_to of a struct with reference fields requires a collector");

		if (destination.get_memory() != m_memory)
			std::memcpy(destination.get_memory(), m_memory, destShape->get_size());
	}
}

ObjectInstance ObjectInstance::clone() const
{
	if (m_memory == nullptr || m_shape == nullptr || m_shape->is_reference())
		return *this;

	if (m_collector == nullptr)
		throw std::logic_error("cannot clone a value instance without a garbage collector");

	ObjectInstance copy = m_collector->allocate_instance(m_shape);
	m_collector->copy_payload(copy.get_memory(), m_memory, m_shape, true);
	return copy;
}
