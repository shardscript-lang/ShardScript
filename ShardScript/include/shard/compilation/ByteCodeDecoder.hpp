#pragma once
#include <shard/Definitions.hpp>
#include <shard/compilation/OperationCode.hpp>
#include <shard/semantic/SyntaxSymbol.hpp>

#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace shard
{
	class VirtualMachine;

	class SHARD_API ByteCodeDecoder
	{
		friend class VirtualMachine;

		// ---- fields ------------------------------------------------------------

		const std::byte* m_data;
		std::size_t m_size;
		const std::byte* m_base;
		const std::byte* m_end;
		const std::byte* m_ip;

		// ---- methods -----------------------------------------------------------

		[[noreturn]] static SHARD_NOINLINE void throw_read_out_of_bounds();
		[[noreturn]] static SHARD_NOINLINE void throw_advance_out_of_bounds();
		[[noreturn]] static SHARD_NOINLINE void throw_seek_below_bounds();
		[[noreturn]] static SHARD_NOINLINE void throw_seek_out_of_bounds();

		/// <summary>
		/// Reads one raw operand directly from the cached bytecode pointer.
		/// </summary>
		template <typename T>
		SHARD_FORCE_INLINE T absorb_value()
		{
			if (static_cast<std::size_t>(m_end - m_ip) < sizeof(T)) [[unlikely]]
				throw_read_out_of_bounds();

			T value{};
			std::memcpy(&value, m_ip, sizeof(T));
			m_ip += sizeof(T);
			return value;
		}

		template <typename T>
		SHARD_FORCE_INLINE T* absorb_symbol_fast()
		{
			return reinterpret_cast<T*>(absorb_value<std::size_t>());
		}

		SHARD_FORCE_INLINE void advance(std::size_t bytes)
		{
			if (static_cast<std::size_t>(m_end - m_ip) < bytes) [[unlikely]]
				throw_advance_out_of_bounds();

			m_ip += bytes;
		}

	public:
		// ---- ctors -------------------------------------------------------------

		ByteCodeDecoder(const gmt::vector<std::byte>& code);
		ByteCodeDecoder(const gmt::vector<std::byte>& code, std::size_t start);
		ByteCodeDecoder(const gmt::vector<std::byte>& code, std::size_t start, std::size_t length);

		// ---- methods -----------------------------------------------------------

		// ---- cursor ------------------------------------------------------------

		SHARD_FORCE_INLINE bool is_eof() const { return m_ip >= m_end; }
		std::size_t index() const;

		SHARD_FORCE_INLINE void set_cursor(std::int64_t amount)
		{
			if (amount < 0) [[unlikely]]
				throw_seek_below_bounds();

			const std::byte* target = m_data + static_cast<std::size_t>(amount);
			if (target < m_base) [[unlikely]]
				throw_seek_below_bounds();

			if (target > m_end) [[unlikely]]
				throw_seek_out_of_bounds();

			m_ip = target;
		}

		void skip_to_end();
		SHARD_FORCE_INLINE std::size_t get_cursor() const { return static_cast<std::size_t>(m_ip - m_data); }
		std::size_t peek_jump_at(std::size_t offset) const;

		// ---- operands ----------------------------------------------------------

		SHARD_FORCE_INLINE OpCode absorb_opcode() { return static_cast<OpCode>(absorb_value<std::uint16_t>()); }

		SHARD_FORCE_INLINE shard_bool_t absorb_boolean() { return absorb_value<shard_bool_t>(); }
		SHARD_FORCE_INLINE shard_byte_t absorb_byte() { return absorb_value<shard_byte_t>(); }
		SHARD_FORCE_INLINE shard_int_t absorb_int64() { return absorb_value<shard_int_t>(); }
		SHARD_FORCE_INLINE shard_nint_t absorb_int_ptr() { return absorb_value<shard_nint_t>(); }
		SHARD_FORCE_INLINE shard_float_t absorb_float64() { return absorb_value<shard_float_t>(); }
		SHARD_FORCE_INLINE shard_char_t absorb_char16() { return absorb_value<shard_char_t>(); }
		SHARD_FORCE_INLINE std::size_t absorb_string() { return absorb_value<std::size_t>(); }

		SHARD_FORCE_INLINE std::uint8_t absorb_uint8() { return absorb_value<std::uint8_t>(); }
		SHARD_FORCE_INLINE std::uint16_t absorb_variable_slot() { return absorb_value<std::uint16_t>(); }
		SHARD_FORCE_INLINE std::uint16_t absorb_uint16() { return absorb_value<std::uint16_t>(); }
		SHARD_FORCE_INLINE std::uint32_t absorb_uint32() { return absorb_value<std::uint32_t>(); }
		SHARD_FORCE_INLINE std::uint32_t absorb_field_slot() { return absorb_value<std::uint32_t>(); }
		SHARD_FORCE_INLINE std::size_t absorb_jump() { return absorb_value<std::size_t>(); }

		// ---- symbols -----------------------------------------------------------

		SyntaxSymbol* absorb_symbol();
		StructSymbol* absorb_type_symbol();
		DelegateTypeSymbol* absorb_delegate_type_symbol();
		FieldSymbol* absorb_field_symbol();
		ArrayTypeSymbol* absorb_array_symbol();
		MethodSymbol* absorb_method_symbol();
		ConstructorSymbol* absorb_constructor_symbol();
	};
}