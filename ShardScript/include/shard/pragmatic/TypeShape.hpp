#pragma once
#include <shard/Definitions.hpp>

#include <shard/runtime/ObjectHeader.hpp>

#include <shard/semantic/symbols/DestructorSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>
#include <gmt/Ref.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace shard
{
	class SymbolTable;

	class SHARD_API TypeShape
	{
	public:
		// ---- types -------------------------------------------------------------

		/// <summary>
		/// What storage behind an instance holds; the accessors refuse to read a kind it is not.
		/// </summary>
		enum class ValueKind : std::uint8_t
		{
			Unknown,
			Void,
			Boolean,
			Byte,
			Char,
			Integer,
			NativeInteger,
			Float,
			String,
			Enum,
			Array,
			Reference,
		};

		/// <summary>
		/// The bits that do not fit in <see cref="ValueKind"/> but are read on the same hot path.
		/// </summary>
		enum class ShapeFlag : std::uint8_t
		{
			None = 0,
			Reference = 1 << 0,
			NullableElements = 1 << 1,
			NativeLayout = 1 << 2,
		};

		/// <summary>
		/// One field of the payload: where it sits and how to read it.
		/// </summary>
		struct SlotInfo
		{
			TypeShape* fieldShape; // non-owning, owned by the creating TypeShapeCache
			std::uint32_t offset;
			bool isNullable = false;
			bool isWeak = false; // observes its target without keeping it alive
			bool isReference = false;
			bool isInline = false; // value bytes live directly at offset (no heap cell pointer)
		};

	private:
		friend class TypeShapeCache;
		friend class PragmaticModel;
		friend class GarbageCollector;
		friend class CallStackFrame;
		friend class FrameLayout;
		friend class ObjectInstance;

		// ---- fields ------------------------------------------------------------

		static constexpr std::uint32_t ValueKindShift = 0;
		static constexpr std::uint32_t ShapeFlagShift = 8;
		static constexpr std::uint32_t SlotCountShift = 16;
		static constexpr std::uint32_t SlotCountMask = 0xFFFFu;

		static constexpr std::uint8_t VtableCheckedBit = 1u << 3;
		static constexpr std::uint8_t HasNonWeakSlotsBit = 1u << 4;
		static constexpr std::uint8_t HasWeakFieldsBit = 1u << 5;
		static constexpr std::uint8_t HasInlineScalarCellsBit = 1u << 6;
		static constexpr std::uint8_t PackedValueArrayBit = 1u << 7;

		/// <summary>
		/// Hot runtime fields are packed into the first cache line (bytes 0..55): size, kind/flags,
		/// destructor, element shape, base type and field slots.
		/// </summary>
		std::uint32_t m_size = 0;
		std::uint32_t m_kindBits = 0;
		DestructorSymbol* m_destructor = nullptr;
		TypeShape* m_elementShape = nullptr;
		StructSymbol* m_baseType = nullptr;
		gmt::vector<SlotInfo> m_slots;

		gmt::vector<MethodSymbol*> m_vtable;
		gmt::vector<StructSymbol*> m_genericArguments;

		// ---- methods -----------------------------------------------------------

		SHARD_FORCE_INLINE void set_kind(ValueKind kind, ShapeFlag flags, std::size_t slotCount)
		{
			m_kindBits = (static_cast<std::uint32_t>(kind) << ValueKindShift)
				| (static_cast<std::uint32_t>(flags) << ShapeFlagShift)
				| ((static_cast<std::uint32_t>(slotCount) & SlotCountMask) << SlotCountShift);
		}

		SHARD_FORCE_INLINE void set_flags(ShapeFlag flags)
		{
			const std::uint32_t kept = m_kindBits & ~(0xFFu << ShapeFlagShift);
			m_kindBits = kept | (static_cast<std::uint32_t>(flags) << ShapeFlagShift);
		}

		SHARD_FORCE_INLINE void set_internal_bit(std::uint8_t bit)
		{
			m_kindBits |= (static_cast<std::uint32_t>(bit) << ShapeFlagShift);
		}

		SHARD_FORCE_INLINE bool has_internal_bit(std::uint8_t bit) const
		{
			return (m_kindBits & (static_cast<std::uint32_t>(bit) << ShapeFlagShift)) != 0;
		}

		SHARD_FORCE_INLINE bool is_vtable_checked() const { return has_internal_bit(VtableCheckedBit); }
		SHARD_FORCE_INLINE void mark_vtable_checked() { set_internal_bit(VtableCheckedBit); }
		SHARD_FORCE_INLINE bool has_non_weak_slots() const { return has_internal_bit(HasNonWeakSlotsBit); }
		SHARD_FORCE_INLINE bool has_weak_fields() const { return has_internal_bit(HasWeakFieldsBit); }
		SHARD_FORCE_INLINE bool has_inline_scalar_cells() const { return has_internal_bit(HasInlineScalarCellsBit); }

		SHARD_FORCE_INLINE std::span<const SlotInfo> slots_span() const
		{
			return std::span<const SlotInfo>(m_slots.data(), m_slots.size());
		}

	public:
		// ---- ctors -------------------------------------------------------------

		TypeShape(StructSymbol* baseType, std::span<StructSymbol* const> genericArguments);

		TypeShape(const TypeShape&) = delete;
		TypeShape& operator=(const TypeShape&) = delete;

		// ---- methods -----------------------------------------------------------

		// ---- identity ----------------------------------------------------------

		SHARD_FORCE_INLINE StructSymbol* get_base_type() const { return m_baseType; }
		SHARD_FORCE_INLINE const gmt::vector<StructSymbol*>& get_generic_arguments() const { return m_genericArguments; }
		const TypeShape* get_element_shape() const { return m_elementShape; }

		// ---- layout ------------------------------------------------------------

		SHARD_FORCE_INLINE std::size_t get_size() const { return m_size; }

		/// <summary>
		/// The bytes one instance reserves: the header every object carries plus the payload the
		/// accessors read.
		/// </summary>
		SHARD_FORCE_INLINE std::size_t get_object_bytes() const { return m_size + OBJECT_HEADER_BYTES; }

		SHARD_FORCE_INLINE std::size_t get_slot_count() const { return (m_kindBits >> SlotCountShift) & SlotCountMask; }

		SHARD_FORCE_INLINE const SlotInfo& get_slot(std::uint32_t slotIndex) const
		{
			if (slotIndex >= m_slots.size())
				throw std::out_of_range("type shape slot index is out of range");

			return m_slots[slotIndex];
		}

		SHARD_FORCE_INLINE const SlotInfo& get_slot_unchecked(std::uint32_t slotIndex) const
		{
			return m_slots[slotIndex];
		}

		// ---- kind --------------------------------------------------------------

		SHARD_FORCE_INLINE bool is_reference() const
		{
			constexpr std::uint32_t mask = static_cast<std::uint32_t>(ShapeFlag::Reference) << ShapeFlagShift;
			return (m_kindBits & mask) != 0;
		}

		SHARD_FORCE_INLINE ValueKind get_value_kind() const
		{
			return static_cast<ValueKind>((m_kindBits >> ValueKindShift) & 0xFFu);
		}

		SHARD_FORCE_INLINE bool is_enum() const { return get_value_kind() == ValueKind::Enum; }
		SHARD_FORCE_INLINE bool is_array() const { return get_value_kind() == ValueKind::Array; }
		SHARD_FORCE_INLINE bool is_packed_value_array() const { return has_internal_bit(PackedValueArrayBit); }

		SHARD_FORCE_INLINE bool has_nullable_elements() const
		{
			constexpr std::uint32_t mask = static_cast<std::uint32_t>(ShapeFlag::NullableElements) << ShapeFlagShift;
			return (m_kindBits & mask) != 0;
		}

		/// <summary>
		/// Fields are packed inline as the native C declaration lays them out, so the collector
		/// never scans such a payload.
		/// </summary>
		SHARD_FORCE_INLINE bool is_native_layout() const
		{
			constexpr std::uint32_t mask = static_cast<std::uint32_t>(ShapeFlag::NativeLayout) << ShapeFlagShift;
			return (m_kindBits & mask) != 0;
		}

		// ---- vtable ------------------------------------------------------------

		SHARD_FORCE_INLINE bool has_vtable() const { return !m_vtable.empty(); }
		SHARD_FORCE_INLINE std::size_t get_vtable_size() const { return m_vtable.size(); }

		SHARD_FORCE_INLINE MethodSymbol* get_vtable_entry(std::uint32_t slot) const
		{
			if (slot >= m_vtable.size())
				return nullptr;

			return m_vtable[slot];
		}

		void set_vtable(gmt::vector<MethodSymbol*> entries);

		// ---- destructor --------------------------------------------------------

		SHARD_FORCE_INLINE bool has_destructor() const { return m_destructor != nullptr; }
		SHARD_FORCE_INLINE DestructorSymbol* get_destructor() const { return m_destructor; }
		SHARD_FORCE_INLINE void set_destructor(DestructorSymbol* destructor) { m_destructor = destructor; }
	};

	// ---- flag helpers ----------------------------------------------------------

	constexpr TypeShape::ShapeFlag operator|(TypeShape::ShapeFlag left, TypeShape::ShapeFlag right)
	{
		return static_cast<TypeShape::ShapeFlag>(
			static_cast<std::uint8_t>(left) | static_cast<std::uint8_t>(right));
	}

	constexpr bool has_flag(TypeShape::ShapeFlag value, TypeShape::ShapeFlag bit)
	{
		return (static_cast<std::uint8_t>(value) & static_cast<std::uint8_t>(bit)) != 0;
	}

	/// <summary>
	/// One runtime generic type argument carried across a call: a concrete TypeShape
	/// paired with a 1-bit nullability tag so T and T? stay distinguishable without
	/// splitting TypeShape identity in the cache.
	/// </summary>
	struct SHARD_API RuntimeTypeArgument
	{
		static constexpr std::uintptr_t NullableTag = 1u;

		std::uintptr_t bits = 0;

		RuntimeTypeArgument() = default;

		RuntimeTypeArgument(const TypeShape* shape, bool nullable = false)
			: bits(reinterpret_cast<std::uintptr_t>(shape) | (nullable ? NullableTag : 0u))
		{ }

		SHARD_FORCE_INLINE const TypeShape* shape() const
		{
			return reinterpret_cast<const TypeShape*>(bits & ~NullableTag);
		}

		SHARD_FORCE_INLINE bool is_nullable() const
		{
			return (bits & NullableTag) != 0;
		}

		SHARD_FORCE_INLINE bool is_null() const
		{
			return shape() == nullptr;
		}

		StructSymbol* to_symbol(SymbolTable& table) const;

		SHARD_FORCE_INLINE bool operator==(const RuntimeTypeArgument& other) const { return bits == other.bits; }
		SHARD_FORCE_INLINE bool operator!=(const RuntimeTypeArgument& other) const { return bits != other.bits; }
	};

	static_assert(sizeof(RuntimeTypeArgument) == sizeof(std::uintptr_t), "RuntimeTypeArgument must remain pointer-sized");
}