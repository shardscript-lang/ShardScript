#pragma once
#include <shard/Definitions.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/semantic/symbols/MemberSymbol.hpp>

#include <gmt/Arena.hpp>
#include <gmt/Ref.hpp>

#include <cstdint>
#include <string_view>

namespace shard
{
	class StructSymbol;

	class SHARD_API FieldSymbol final : public MemberSymbol
	{
		StructSymbol* m_returnType = nullptr;
		bool m_isEnumValue = false;
		bool m_isWeak = false;
		std::int64_t m_enumValue = 0;
		std::uint32_t m_slotIndex = InvalidSlot;

	public:
		static constexpr std::uint32_t InvalidSlot = 0xFFFFFFFFu;

		FieldSymbol(std::wstring_view name, SyntaxSymbol* parent);
		FieldSymbol(gmt::StringReference name, SyntaxSymbol* parent);
		virtual ~FieldSymbol() = default;

		FieldSymbol(const FieldSymbol& other) = delete;
		FieldSymbol& operator=(const FieldSymbol& other) = delete;

		FieldSymbol(FieldSymbol&& other) = delete;
		FieldSymbol& operator=(FieldSymbol&& other) = delete;

		StructSymbol* get_return_type() const;
		void set_return_type(StructSymbol* return_type);

		bool get_is_enum_value() const;
		void set_is_enum_value(bool is_enum_value);

		bool get_is_weak() const;
		void set_is_weak(bool isWeak);

		std::int64_t get_enum_value() const;
		void set_enum_value(std::int64_t enum_value);

		bool has_slot_index() const;
		std::uint32_t get_slot_index() const;
		void set_slot_index(std::uint32_t slotIndex);
	};
}