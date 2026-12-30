#pragma once
#include <shard/Definitions.hpp>

#include <gmt/Ref.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace shard
{
	class TypeShape;
	class FieldSymbol;
	class GarbageCollector;

	class SHARD_API ObjectInstance
	{
		const TypeShape* m_shape;
		std::byte* m_memory;
		GarbageCollector* m_collector = nullptr;

		std::byte* element_address(std::int64_t index) const;
		const TypeShape* resolve_element_shape(const TypeShape* elementShape) const;

		// reading storage as a kind it does not hold is a defect, so fault loudly
		void require_kind(std::uint32_t allowedKinds, const char* accessor) const;
		void require_integral(std::size_t capacity, const char* accessor) const;

	public:
		ObjectInstance();
		ObjectInstance(const TypeShape* shape, std::byte* memory, GarbageCollector* collector = nullptr);

		static ObjectInstance null() { return ObjectInstance(nullptr, nullptr); }

		bool is_null() const { return m_memory == nullptr; }
		friend bool operator==(const ObjectInstance& value, std::nullptr_t) noexcept { return value.is_null(); }
		friend bool operator!=(const ObjectInstance& value, std::nullptr_t) noexcept { return !value.is_null(); }
		friend bool operator==(std::nullptr_t, const ObjectInstance& value) noexcept { return value.is_null(); }
		friend bool operator!=(std::nullptr_t, const ObjectInstance& value) noexcept { return !value.is_null(); }

		SHARD_FORCE_INLINE GarbageCollector* get_collector() const { return m_collector; }
		SHARD_FORCE_INLINE const TypeShape* get_shape() const { return m_shape; }
		SHARD_FORCE_INLINE std::byte* get_memory() const { return m_memory; }

		// The type behind a reference instance: the slot may be declared wider than the
		// value, and the header is the authority (a scalar has none).
		const TypeShape* get_concrete_shape() const;

		ObjectInstance retype(const TypeShape* shape) const { return ObjectInstance(shape, m_memory, m_collector); }

		static std::uint32_t resolve_field_slot(FieldSymbol* field);

		ObjectInstance get_field(std::uint32_t slot) const;
		ObjectInstance get_field(FieldSymbol* field) const;
		void set_field(std::uint32_t slot, const ObjectInstance& value);
		void set_field(FieldSymbol* field, const ObjectInstance& value);

		void set_scalar_field(std::uint32_t slot, const ObjectInstance& value);
		void set_scalar_field(FieldSymbol* field, const ObjectInstance& value);
		void init_reference_field(std::uint32_t slot, const ObjectInstance& value);
		void init_reference_field(FieldSymbol* field, const ObjectInstance& value);

		bool as_boolean() const;
		std::int64_t as_integer() const;
		double as_float() const;
		wchar_t as_char() const;
		std::uintptr_t as_nint() const;
		std::byte* as_pointer() const;
		std::wstring_view as_string() const;

		// Value equality as the language defines it for containers: primitives by value
		// (with int/float widening), references by identity, structs by their bytes.
		// Promoted from the two library copies that had to agree on it.
		bool equals(const ObjectInstance& other) const;

		/// <summary>
		/// Writes this value into raw storage: for a reference type, stores the object pointer
		/// (sizeof(void*)) into destination; for a value type, copies inline payload bytes
		/// (shape->get_size()). When counted is true, destination must be zeroed or hold a valid
		/// previous value so overwritten references are released cleanly.
		/// </summary>
		void copy_to(void* destination, bool counted = true) const;

		/// <summary>
		/// Copies this value's payload into destination's storage. Handles null sources safely
		/// using destination's shape and updates reference counts when counted is true.
		/// </summary>
		void copy_to(ObjectInstance destination, bool counted = true) const;

		/// <summary>
		/// Returns an independent handle to this value: for null or reference types, returns
		/// itself; for value types, allocates a fresh heap cell and copies the payload (retaining
		/// any nested reference fields).
		/// </summary>
		ObjectInstance clone() const;

		// the length header of a variable length object (string, array)
		std::int64_t as_length() const;

		// --- arrays: a length header followed by pointer-sized element slots; a value
		// element's slot points at its own cell. Bounds checking stays with the caller.
		std::int64_t array_length() const;	// 0 for a null array
		ObjectInstance array_element(std::int64_t index, const TypeShape* elementShape = nullptr) const;
		void set_array_element(std::int64_t index, ObjectInstance value, const TypeShape* elementShape = nullptr);
		void clear_array_element(std::int64_t index);

		// the storage of a 'byte[]': one shared block every element slot points into
		std::uint8_t* byte_array_data() const;

		void write_boolean(bool value);
		void write_integer(std::int64_t value);
		void write_float(double value);
		void write_char(wchar_t value);
		void write_pointer(std::byte* value);
		void write_length(std::int64_t value);
	};
}
