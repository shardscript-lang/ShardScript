#pragma once
#include <shard/Definitions.hpp>

#include <shard/pragmatic/TypeShape.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <gmt/Containers.hpp>
#include <gmt/FlatMap.hpp>
#include <gmt/Ref.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace shard
{
	/// <summary>
	/// Shapes outlive every value that points at them, so they live in a stable contiguous store and
	/// are addressed through a flat open-addressed index instead of one heap node per shape.
	/// </summary>
	class SHARD_API TypeShapeCache
	{
		// ---- types -------------------------------------------------------------

		static constexpr std::size_t ShapeBlockCapacity = 64;
		static constexpr std::size_t MemoSize = 8;

		struct ShapeBlock
		{
			alignas(TypeShape) std::byte storage[sizeof(TypeShape) * ShapeBlockCapacity];
			std::size_t count = 0;
		};

		struct Bucket
		{
			const StructSymbol* key = nullptr;
			TypeShape* shape = nullptr;
		};

		// ---- fields ------------------------------------------------------------

		std::uint64_t m_cacheId = 0;

		/// <summary>
		/// Fixed-capacity contiguous chunks so TypeShape* addresses never relocate once allocated
		/// while avoiding per-node heap allocations.
		/// </summary>
		gmt::vector<ShapeBlock*> m_shapeBlocks;

		/// <summary>
		/// Flat open-addressed key-to-shape index storing keys inline to avoid chasing into shape
		/// blocks on probe collisions.
		/// </summary>
		gmt::vector<Bucket> m_buckets;
		std::size_t m_count = 0;

		/// <summary>
		/// Last-hit memo for open-world generic lookups.
		/// </summary>
		mutable const TypeShape* m_memo[MemoSize] = {};

		gmt::FlatMap<const StructSymbol*, std::uint32_t> m_nativeLayouts;

		// ---- methods -----------------------------------------------------------

		static std::size_t hash_key(const void* key);
		TypeShape* allocate_shape(StructSymbol* keyType, std::span<StructSymbol* const> genericArgs);
		TypeShape* probe(const StructSymbol* keyType) const;
		void rehash(std::size_t capacity);
		void insert(const StructSymbol* keyType, TypeShape* shape);
		void remember(const TypeShape* shape) const;

		void build(TypeShape* shape, SemanticModel& model);

	public:
		// ---- ctors -------------------------------------------------------------

		TypeShapeCache();
		~TypeShapeCache();

		TypeShapeCache(const TypeShapeCache&) = delete;
		TypeShapeCache& operator=(const TypeShapeCache&) = delete;

		// ---- methods -----------------------------------------------------------

		TypeShape* find_type_shape(SemanticModel& model, StructSymbol* baseType, std::span<StructSymbol* const> genericArgs = {}) const;

		// ---- native layout -----------------------------------------------------

		/// <summary>
		/// Declares that a type payload is a C value rather than a set of slots, so the
		/// collector neither boxes nor scans it. Zero bytes means derive the size from the fields.
		/// </summary>
		void declare_native_layout(StructSymbol* type, std::uint32_t declaredBytes = 0)
		{
			if (type == nullptr)
				return;

			std::uint32_t* existing = m_nativeLayouts.find(type);
			if (existing != nullptr)
				*existing = declaredBytes;
			else
				m_nativeLayouts.try_emplace(type, declaredBytes);
		}

		bool is_native_layout(const StructSymbol* type) const
		{
			return type != nullptr && m_nativeLayouts.find(type) != nullptr;
		}

		std::uint32_t get_declared_native_bytes(const StructSymbol* type) const
		{
			if (type == nullptr)
				return 0;

			const std::uint32_t* found = m_nativeLayouts.find(type);
			return found != nullptr ? *found : 0;
		}

		TypeShape* find_or_create_type_shape(SemanticModel& model, StructSymbol* baseType, std::span<StructSymbol* const> genericArgs = {});
	};
}