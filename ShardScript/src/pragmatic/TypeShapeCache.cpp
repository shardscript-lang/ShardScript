#include <shard/pragmatic/TypeShapeCache.hpp>

#include <shard/parsing/SyntaxKind.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/StandardTypes.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/ArrayTypeSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

#include <gmt/Allocator.hpp>
#include <gmt/Containers.hpp>
#include <gmt/Strings.hpp>

#include <atomic>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>

using namespace shard;

namespace shard
{
	std::size_t get_stack_trace_storage_size();
}

namespace
{
	StructSymbol* resolve_shape_key(SymbolTable& table, StructSymbol* baseType, std::span<StructSymbol* const> genericArgs, bool create)
	{
		if (baseType == nullptr)
			return nullptr;

		if (baseType->get_kind() == SyntaxKind::NullableType)
			baseType = static_cast<NullableTypeSymbol*>(baseType)->get_underlaying_type();

		if (baseType == nullptr)
			return nullptr;

		if (genericArgs.empty() || baseType->get_kind() == SyntaxKind::GenericType)
			return baseType;

		if (create)
			return table.find_or_create_generic_type(baseType, genericArgs);

		return table.find_generic_type(baseType, genericArgs);
	}

	std::optional<std::size_t> primitive_size(SymbolTable& table, StructSymbol* type)
	{
		if (type == table.get_boolean_primitive())
			return 1;

		if (type == table.get_byte_primitive())
			return 1;

		if (type == table.get_char_primitive())
			return sizeof(wchar_t);

		if (type == table.get_integer_primitive())
			return sizeof(std::int64_t);

		if (type == table.get_float_primitive())
			return sizeof(double);

		if (type == table.get_nint_primitive())
			return sizeof(void*);

		if (type == table.get_void_primitive())
			return 0;

		return std::nullopt;
	}

	TypeShape::ValueKind value_kind(SymbolTable& table, StructSymbol* type)
	{
		if (type == table.get_string_primitive())
			return TypeShape::ValueKind::String;

		if (type == table.get_boolean_primitive())
			return TypeShape::ValueKind::Boolean;

		if (type == table.get_byte_primitive())
			return TypeShape::ValueKind::Byte;

		if (type == table.get_char_primitive())
			return TypeShape::ValueKind::Char;

		if (type == table.get_integer_primitive())
			return TypeShape::ValueKind::Integer;

		if (type == table.get_nint_primitive())
			return TypeShape::ValueKind::NativeInteger;

		if (type == table.get_float_primitive())
			return TypeShape::ValueKind::Float;

		if (type == table.get_void_primitive())
			return TypeShape::ValueKind::Void;

		if (type->get_kind() == SyntaxKind::EnumDeclaration)
			return TypeShape::ValueKind::Enum;

		if (type->get_kind() == SyntaxKind::ArrayType)
			return TypeShape::ValueKind::Array;

		return TypeShape::ValueKind::Reference;
	}

	void reject_unsubstituted_type_parameter(StructSymbol* type)
	{
		// a type parameter has no layout of its own; reaching the layout layer
		// means some caller skipped substituting it with a concrete type argument
		if (type != nullptr && type->get_kind() == SyntaxKind::TypeParameter)
			throw std::runtime_error(std::string("cannot lay out a type shape for the unsubstituted type parameter '") + gmt::wide_to_utf8(type->get_name()).c_str() + "'");
	}
}

namespace
{
	constexpr std::size_t InitialBuckets = 64;
	std::atomic<std::uint64_t> g_nextShapeCacheId{ 1 };
}

TypeShapeCache::TypeShapeCache()
	: m_cacheId(g_nextShapeCacheId.fetch_add(1, std::memory_order_relaxed))
{
	rehash(InitialBuckets);
}

TypeShapeCache::~TypeShapeCache()
{
	for (ShapeBlock* block : m_shapeBlocks)
	{
		TypeShape* shapes = reinterpret_cast<TypeShape*>(block->storage);
		for (std::size_t i = 0; i < block->count; ++i)
			shapes[i].~TypeShape();

		gmt::mem_free(block);
	}

	m_shapeBlocks.clear();
}

std::size_t TypeShapeCache::hash_key(const void* key)
{
	std::uint64_t mixed = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(key) >> 3) * 0x9E3779B97F4A7C15ull;
	mixed ^= mixed >> 29;
	return static_cast<std::size_t>(mixed);
}

TypeShape* TypeShapeCache::allocate_shape(StructSymbol* keyType, std::span<StructSymbol* const> genericArgs)
{
	if (m_shapeBlocks.empty() || m_shapeBlocks.back()->count >= ShapeBlockCapacity)
	{
		void* raw = gmt::mem_alloc_aligned(sizeof(ShapeBlock), alignof(ShapeBlock));
		auto* block = new (raw) ShapeBlock{};
		m_shapeBlocks.push_back(block);
	}

	ShapeBlock* block = m_shapeBlocks.back();
	if (genericArgs.empty() && keyType != nullptr && keyType->get_kind() == SyntaxKind::GenericType)
		genericArgs = static_cast<GenericTypeSymbol*>(keyType)->get_type_arguments();

	TypeShape* slot = reinterpret_cast<TypeShape*>(block->storage) + block->count;
	++block->count;
	return new (slot) TypeShape(keyType, genericArgs);
}

TypeShape* TypeShapeCache::probe(const StructSymbol* keyType) const
{
	const std::size_t mask = m_buckets.size() - 1;
	std::size_t slot = hash_key(keyType) & mask;

	while (true)
	{
		const Bucket& bucket = m_buckets[slot];
		if (bucket.key == nullptr)
			return nullptr;

		if (bucket.key == keyType)
			return bucket.shape;

		slot = (slot + 1) & mask;
	}
}

void TypeShapeCache::rehash(std::size_t capacity)
{
	gmt::vector<Bucket> fresh(capacity, Bucket{});
	const std::size_t mask = capacity - 1;

	for (const Bucket& bucket : m_buckets)
	{
		if (bucket.key == nullptr)
			continue;

		std::size_t slot = hash_key(bucket.key) & mask;
		while (fresh[slot].key != nullptr)
			slot = (slot + 1) & mask;

		fresh[slot] = bucket;
	}

	m_buckets = std::move(fresh);
}

void TypeShapeCache::insert(const StructSymbol* keyType, TypeShape* shape)
{
	if ((m_count + 1) * 10 >= m_buckets.size() * 7)
		rehash(m_buckets.size() * 2);

	const std::size_t mask = m_buckets.size() - 1;
	std::size_t slot = hash_key(keyType) & mask;
	while (m_buckets[slot].key != nullptr)
		slot = (slot + 1) & mask;

	m_buckets[slot] = Bucket{ keyType, shape };
	++m_count;
}

void TypeShapeCache::remember(const TypeShape* shape) const
{
	const std::size_t slot = hash_key(shape->get_base_type()) & (MemoSize - 1);
	m_memo[slot] = shape;
}

TypeShape* TypeShapeCache::find_type_shape(SemanticModel& model, StructSymbol* baseType, std::span<StructSymbol* const> genericArgs) const
{
	if (genericArgs.empty() && baseType != nullptr && baseType->m_cachedShapeCacheId == m_cacheId)
		return baseType->m_cachedShape;

	StructSymbol* keyType = resolve_shape_key(model.get_table(), baseType, genericArgs, false);
	if (keyType == nullptr)
		return nullptr;

	if (keyType->m_cachedShapeCacheId == m_cacheId)
		return keyType->m_cachedShape;

	const std::size_t memoSlot = hash_key(keyType) & (MemoSize - 1);
	const TypeShape* cached = m_memo[memoSlot];
	if (cached != nullptr && cached->get_base_type() == keyType)
		return const_cast<TypeShape*>(cached);

	TypeShape* shape = probe(keyType);
	if (shape == nullptr)
		return nullptr;

	keyType->m_cachedShapeCacheId = m_cacheId;
	keyType->m_cachedShape = shape;
	remember(shape);
	return shape;
}

TypeShape* TypeShapeCache::find_or_create_type_shape(SemanticModel& model, StructSymbol* baseType, std::span<StructSymbol* const> genericArgs)
{
	if (genericArgs.empty() && baseType != nullptr && baseType->m_cachedShapeCacheId == m_cacheId)
		return baseType->m_cachedShape;

	StructSymbol* keyType = resolve_shape_key(model.get_table(), baseType, genericArgs, true);
	if (keyType == nullptr)
		throw std::runtime_error("cannot build a type shape for a null base type");

	if (keyType->m_cachedShapeCacheId == m_cacheId)
		return keyType->m_cachedShape;

	reject_unsubstituted_type_parameter(keyType);

	const std::size_t memoSlot = hash_key(keyType) & (MemoSize - 1);
	const TypeShape* cached = m_memo[memoSlot];
	if (cached != nullptr && cached->get_base_type() == keyType)
	{
		TypeShape* resolved = const_cast<TypeShape*>(cached);
		keyType->m_cachedShapeCacheId = m_cacheId;
		keyType->m_cachedShape = resolved;
		return resolved;
	}

	TypeShape* existing = probe(keyType);
	if (existing != nullptr)
	{
		keyType->m_cachedShapeCacheId = m_cacheId;
		keyType->m_cachedShape = existing;
		remember(existing);
		return existing;
	}

	TypeShape* shape = allocate_shape(keyType, genericArgs);

	// the shape becomes findable before it is built: a self-referential type
	// reaches this same key while its slots are still being laid out, and the
	// partially built shape is what breaks that cycle
	insert(keyType, shape);
	keyType->m_cachedShapeCacheId = m_cacheId;
	keyType->m_cachedShape = shape;

	build(shape, model);
	remember(shape);
	return shape;
}

void TypeShapeCache::build(TypeShape* shape, SemanticModel& model)
{
	StructSymbol* baseType = shape->m_baseType;
	const gmt::vector<StructSymbol*>& genericArgs = shape->m_genericArguments;

	if (baseType == nullptr)
		throw std::runtime_error("cannot build a type shape for a null base type");

	SymbolTable& table = model.get_table();

	std::optional<std::size_t> baseTypePrimitiveSize = primitive_size(table, baseType);
	bool isEnum = baseType->get_kind() == SyntaxKind::EnumDeclaration;
	TypeShape::ShapeFlag flags = (!baseTypePrimitiveSize.has_value() && !isEnum)
		? TypeShape::ShapeFlag::Reference
		: TypeShape::ShapeFlag::None;

	// an FFI struct publishes a packed C layout: its fields sit inline and the
	// collector must leave the payload alone
	const bool isStackTrace = baseType == table.get_standard_type(StandardTypes::StackTrace);
	const bool nativeLayout = is_native_layout(baseType) || isStackTrace;
	if (nativeLayout)
		flags = flags | TypeShape::ShapeFlag::NativeLayout;

	TypeShape::ValueKind kind = value_kind(table, baseType);
	shape->set_kind(kind, flags, 0);

	if (baseType->get_kind() == SyntaxKind::ArrayType)
	{
		ArrayTypeSymbol* arrayType = static_cast<ArrayTypeSymbol*>(baseType);
		TypeShape* elementShape = find_or_create_type_shape(model, arrayType->get_underlaying_type());

		const bool nullableElements = arrayType->get_underlaying_type()->get_kind() == SyntaxKind::NullableType;
		if (nullableElements)
			flags = flags | TypeShape::ShapeFlag::NullableElements;

		shape->set_kind(kind, flags, 0);
		shape->m_elementShape = elementShape;

		const bool packedValues = elementShape != nullptr && !elementShape->is_reference() && !nullableElements;
		if (packedValues)
			shape->set_internal_bit(TypeShape::PackedValueArrayBit);

		const std::size_t elementStride = packedValues ? elementShape->get_size() : sizeof(void*);
		shape->m_size = static_cast<std::uint32_t>(sizeof(std::int64_t) + elementStride * arrayType->get_length());
		return;
	}

	if (baseType->get_kind() == SyntaxKind::EnumDeclaration)
	{
		shape->m_size = static_cast<std::uint32_t>(sizeof(std::int64_t));
		return;
	}

	GenericTypeSymbol* within = nullptr;
	StructSymbol* fieldOwner = baseType;

	if (baseType->get_kind() == SyntaxKind::GenericType)
	{
		within = static_cast<GenericTypeSymbol*>(baseType);
		fieldOwner = within->get_underlaying_type();
	}
	else if (!baseType->type_parameters.empty() && !genericArgs.empty())
	{
		within = table.find_or_create_generic_type(baseType, genericArgs);
	}

	// a generic construction shares the definition's destructor symbol
	if (fieldOwner->destructor != nullptr)
		shape->set_destructor(fieldOwner->destructor);

	if (!fieldOwner->fields.empty())
		shape->m_slots.reserve(fieldOwner->fields.size());

	bool hasNonWeakSlots = false;
	bool hasWeakFields = false;

	std::size_t offset = 0;
	for (FieldSymbol* field : fieldOwner->fields)
	{
		if ((field == nullptr) || (field->get_return_type() == nullptr))
			continue;

		if (field->get_linking() == LINK_STATIC)
			continue;

		StructSymbol* fieldType = field->get_return_type();
		if (within != nullptr)
			fieldType = model.substitute_type(fieldType, within);

		if (fieldType == nullptr)
			continue;

		TypeShape::SlotInfo slot{};
		slot.isNullable = fieldType->get_kind() == SyntaxKind::NullableType;
		slot.isWeak = field->get_is_weak();

		slot.fieldShape = find_or_create_type_shape(model, fieldType);
		slot.isReference = slot.fieldShape != nullptr && slot.fieldShape->is_reference();
		slot.isInline = slot.fieldShape != nullptr && !slot.isReference && !slot.isNullable;

		if (!nativeLayout)
		{
			const std::size_t fieldSize = slot.isInline ? slot.fieldShape->get_size() : sizeof(void*);
			const std::size_t align = fieldSize >= 8 ? 8 : (fieldSize >= 4 ? 4 : (fieldSize >= 2 ? 2 : 1));
			offset = (offset + align - 1) & ~(align - 1);
		}

		slot.offset = static_cast<std::uint32_t>(offset);

		if (slot.isWeak)
			hasWeakFields = true;
		else if (!slot.isInline)
			hasNonWeakSlots = true;

		// non-nullable scalar fields sit directly inside the object payload; only
		// references and nullable scalar cells occupy a pointer slot
		offset += slot.isInline ? slot.fieldShape->get_size() : sizeof(void*);
		field->set_slot_index(static_cast<std::uint32_t>(shape->m_slots.size()));
		shape->m_slots.push_back(slot);
	}

	if (shape->m_slots.size() > 0xFFFF)
		throw std::length_error("type shape exceeds the 65535 field slot limit");

	shape->set_kind(kind, flags, shape->m_slots.size());
	if (hasNonWeakSlots)
		shape->set_internal_bit(TypeShape::HasNonWeakSlotsBit);

	if (hasWeakFields)
		shape->set_internal_bit(TypeShape::HasWeakFieldsBit);

	if (nativeLayout)
	{
		const std::uint32_t declared = isStackTrace
			? static_cast<std::uint32_t>(get_stack_trace_storage_size())
			: get_declared_native_bytes(fieldOwner);
		shape->m_size = declared > 0 ? declared : static_cast<std::uint32_t>(offset);
	}
	else if (offset == 0)
	{
		shape->m_size = baseTypePrimitiveSize.has_value()
			? static_cast<std::uint32_t>(baseTypePrimitiveSize.value())
			: static_cast<std::uint32_t>(offset);
	}
	else
	{
		shape->m_size = static_cast<std::uint32_t>(offset);
	}

	// a fieldless struct occupies one byte by convention: an empty payload has no
	// address to hand out, and in-place frame storage is gated on size > 0
	if (offset == 0 && !nativeLayout && fieldOwner->get_kind() == SyntaxKind::StructDeclaration)
	{
		const bool builtinStorage = model.is_primitive_type(baseType)
			|| baseType == table.get_void_primitive()
			|| baseType == table.get_null_primitive();

		if (!builtinStorage)
			shape->m_size = 1;
	}
}
