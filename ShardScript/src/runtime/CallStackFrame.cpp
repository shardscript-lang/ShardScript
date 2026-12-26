#include <shard/runtime/CallStackFrame.hpp>

#include <shard/pragmatic/FrameLayout.hpp>
#include <shard/pragmatic/PragmaticModel.hpp>
#include <shard/pragmatic/TypeShape.hpp>
#include <shard/runtime/GarbageCollector.hpp>

#include <shard/parsing/SyntaxKind.hpp>
#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

#include <gmt/Alignment.hpp>
#include <gmt/Allocator.hpp>
#include <gmt/Containers.hpp>
#include <gmt/SmallVector.hpp>

#include <algorithm>
#include <bit>
#include <stdexcept>

using namespace shard;

namespace
{
	// Frame-resident storage carries the same header a heap object does, marked
	// pinned: nothing in the frame is ever reference counted or reclaimed.
	void write_frame_object_header(std::byte* block, const TypeShape* shape)
	{
		auto* header = reinterpret_cast<ObjectHeader*>(block);
		header->shape = shape;
		header->control = ObjectHeader::STACK_PINNED;
		header->payloadBytes = shape != nullptr ? static_cast<std::uint32_t>(shape->get_size()) : 0;
	}
}

void CallStackFrame::throw_eval_overflow()
{
	throw std::overflow_error("eval stack overflow");
}

void CallStackFrame::throw_eval_underflow()
{
	throw std::underflow_error("eval stack underflow");
}

void CallStackFrame::throw_slot_out_of_range()
{
	throw std::runtime_error("local slot index is out of range");
}

std::size_t FrameBlockPool::class_of(std::size_t bytes)
{
	if (bytes <= 16)
		return 4;

	const std::size_t exponent = std::bit_width(bytes - 1);
	return exponent < MaxClasses ? exponent : MaxClasses - 1;
}

std::byte* FrameBlockPool::acquire(std::size_t bytes)
{
	const std::size_t cls = class_of(bytes);
	std::byte* block = m_heads[cls];
	if (block != nullptr)
	{
		m_heads[cls] = *reinterpret_cast<std::byte**>(block);
		return block;
	}

	return static_cast<std::byte*>(gmt::mem_alloc_aligned(std::size_t{ 1 } << cls, 64));
}

void FrameBlockPool::release(std::byte* block, std::size_t bytes)
{
	if (block == nullptr)
		return;

	const std::size_t cls = class_of(bytes);
	*reinterpret_cast<std::byte**>(block) = m_heads[cls];
	m_heads[cls] = block;
}

void FrameBlockPool::release_all()
{
	for (std::size_t cls = 0; cls < MaxClasses; ++cls)
	{
		std::byte* block = m_heads[cls];
		while (block != nullptr)
		{
			std::byte* next = *reinterpret_cast<std::byte**>(block);
			gmt::mem_free(block);
			block = next;
		}

		m_heads[cls] = nullptr;
	}
}

FrameBlockPool::~FrameBlockPool()
{
	release_all();
}

std::byte* CallStackFrame::allocate_local_cell(std::uint16_t slot)
{
	if (m_collector == nullptr)
		throw std::runtime_error("cannot allocate a local value cell without a garbage collector");

	ObjectInstance cell = m_collector->allocate_instance(m_localSlots[slot].shape);
	return cell.get_memory();
}

CallStackFrame* CallStackFrame::create(MethodSymbol* method, const FrameLayout* layout, SemanticModel& model, PragmaticModel& pragmatic, CallStackFrame* previous, GarbageCollector* collector, std::byte* externalReturnDestination, std::size_t externalReturnPayload, FrameBlockPool* pool, std::span<const RuntimeTypeArgument> typeArguments)
{
	(void)externalReturnPayload;
	const TypeShape* returnShape = nullptr;
	if (layout != nullptr && layout->has_return_shape())
	{
		returnShape = layout->get_return_shape();
	}
	else if (method != nullptr && method->get_return_type() != nullptr)
	{
		StructSymbol* declaredReturn = method->get_return_type();
		if (!model.contains_type_parameter(declaredReturn))
		{
			returnShape = pragmatic.find_or_create_type_shape(model, declaredReturn);
			if (layout != nullptr)
				layout->set_return_shape(returnShape);
		}
		else if (!typeArguments.empty())
		{
			if (declaredReturn->get_kind() == SyntaxKind::TypeParameter)
			{
				const std::uint16_t index = static_cast<TypeParameterSymbol*>(declaredReturn)->get_type_argument_index();
				if (index < typeArguments.size())
					returnShape = typeArguments[index].shape();
			}
			else
			{
				SymbolTable& table = model.get_table();
				gmt::small_vector<StructSymbol*, 8> argSymbols;
				for (const RuntimeTypeArgument& arg : typeArguments)
					argSymbols.push_back(arg.to_symbol(table));

				StructSymbol* resolved = model.substitute_type(declaredReturn, argSymbols.span());
				if (resolved != nullptr && !model.contains_type_parameter(resolved))
					returnShape = pragmatic.find_or_create_type_shape(model, resolved);
			}
		}
	}

	const std::uint16_t argumentCount = layout != nullptr ? layout->get_argument_count() : 0;
	const std::uint16_t variableCount = layout != nullptr ? layout->get_variable_count() : 0;
	const std::uint16_t localCount = static_cast<std::uint16_t>(argumentCount + variableCount);

	// a sealed layout carries its resolved slots; the runtime then only copies
	// the plan instead of re-resolving every slot through the shape cache
	const std::span<const FrameSlotPlan> plans = layout != nullptr
		? layout->ensure_slot_plans()
		: std::span<const FrameSlotPlan>();

	const bool planned = layout != nullptr
		&& layout->slot_plans_complete()
		&& plans.size() == static_cast<std::size_t>(localCount);

	auto local_shape = [&](std::size_t index) -> const TypeShape*
	{
		if (planned)
		{
			if (index < argumentCount)
				return layout->get_argument_shape(index);

			return layout->get_variable_shape(index - argumentCount);
		}

		StructSymbol* type = nullptr;
		if (layout != nullptr)
		{
			type = index < argumentCount
				? layout->get_argument_types()[index]
				: layout->get_variable_slots()[index - argumentCount].concreteType;
		}

		if (type == nullptr)
			return nullptr;

		// an open type has no layout of its own: the value stored in the slot
		// carries its own concrete shape, so the slot needs no shape here
		if (model.contains_type_parameter(type))
			return nullptr;

		return pragmatic.find_or_create_type_shape(model, type);
	};

	auto local_type = [&](std::size_t index) -> StructSymbol*
	{
		if (layout == nullptr)
			return nullptr;

		return index < argumentCount
			? layout->get_argument_types()[index]
			: layout->get_variable_slots()[index - argumentCount].concreteType;
	};

	auto owns_local_data = [&](std::size_t index, const TypeShape* shape) -> bool
	{
		if (shape == nullptr)
			return false;

		if (index < argumentCount)
			return !shape->is_reference();

		const FrameSlotRecipe& recipe = layout->get_variable_slots()[index - argumentCount];
		if (recipe.verdict != PlacementVerdict::Stack)
			return false;

		return !shape->is_reference() || shape->get_size() > 0;
	};

	auto data_bytes = [&](const TypeShape* shape) -> std::size_t
	{
		if (shape == nullptr)
			return 0;

		std::size_t bytes = OBJECT_HEADER_BYTES + gmt::align_up(shape->get_size(), sizeof(void*));
		if (!shape->is_reference() || !shape->has_inline_scalar_cells())
			return bytes;

		for (const TypeShape::SlotInfo& field : shape->slots_span())
		{
			if (field.fieldShape != nullptr && !field.isReference && !field.isNullable)
				bytes += OBJECT_HEADER_BYTES + gmt::align_up(field.fieldShape->get_size(), sizeof(void*));
		}

		return bytes;
	};

	std::size_t localsBytes = 0;
	if (planned)
	{
		localsBytes = layout->planned_locals_bytes();
	}
	else
	{
		for (std::size_t i = 0; i < localCount; ++i)
		{
			const TypeShape* shape = local_shape(i);
			if (owns_local_data(i, shape))
				localsBytes += data_bytes(shape);
		}
	}

	// Eval entries must always fit 64-bit scalars (int, float) even on 32-bit targets like wasm32.
	constexpr std::size_t MIN_EVAL_SLOT_PAYLOAD = sizeof(std::uint64_t);
	std::size_t evalSlotPayload = layout != nullptr ? layout->get_eval_slot_payload() : 0;
	if (layout == nullptr || !layout->is_complete())
		evalSlotPayload = (std::max)(evalSlotPayload, MIN_EVAL_SLOT_PAYLOAD);

	std::size_t evalStride = EntryHeaderSize + gmt::align_up((std::max)(evalSlotPayload, MIN_EVAL_SLOT_PAYLOAD), MIN_EVAL_SLOT_PAYLOAD);
	std::size_t evalCapacity = 64;
	if (layout != nullptr && layout->is_complete())
	{
		const std::size_t depth = static_cast<std::size_t>(layout->get_max_eval_depth());
		if (depth == 0 && (method == nullptr || method->get_calling_convention() != CallingConvention::Managed))
			evalCapacity = 0;
		else
			evalCapacity = (std::max)(depth, static_cast<std::size_t>(8));
	}

	const std::size_t objectBytes = gmt::align_up(sizeof(CallStackFrame), alignof(CallStackFrame::LocalSlot));
	const std::size_t metadataBytes = static_cast<std::size_t>(localCount) * sizeof(CallStackFrame::LocalSlot);
	const std::size_t typeArgsBytes = gmt::align_up(typeArguments.size() * sizeof(RuntimeTypeArgument), alignof(void*));
	const std::size_t totalBytes = objectBytes + metadataBytes + typeArgsBytes + localsBytes + evalStride * evalCapacity;

	std::byte* block = pool != nullptr
		? pool->acquire(totalBytes)
		: static_cast<std::byte*>(gmt::mem_alloc_aligned(totalBytes, 64));

	CallStackFrame* frame = new (block) CallStackFrame();
	frame->m_blockBytes = totalBytes;
	frame->m_layout = layout;
	frame->m_method = method;
	frame->m_previous = previous;
	frame->m_collector = collector;
	frame->m_argumentCount = argumentCount;
	frame->m_variableCount = variableCount;
	frame->m_localCount = localCount;
	frame->m_returnShape = returnShape;
	frame->m_returnSlot = ObjectInstance(returnShape, nullptr, collector);

	frame->m_localSlots = reinterpret_cast<LocalSlot*>(block + objectBytes);
	frame->m_typeArguments = !typeArguments.empty()
		? reinterpret_cast<RuntimeTypeArgument*>(reinterpret_cast<std::byte*>(frame->m_localSlots) + metadataBytes)
		: nullptr;
	frame->m_typeArgumentCount = static_cast<std::uint16_t>(typeArguments.size());
	if (!typeArguments.empty())
		std::memcpy(frame->m_typeArguments, typeArguments.data(), typeArguments.size() * sizeof(RuntimeTypeArgument));

	frame->m_localsRegion = reinterpret_cast<std::byte*>(frame->m_localSlots) + metadataBytes + typeArgsBytes;
	frame->m_evalRegion = frame->m_localsRegion + localsBytes;
	frame->m_evalTop = frame->m_evalRegion;
	frame->m_evalEnd = frame->m_evalRegion + evalStride * evalCapacity;
	frame->m_evalStride = evalStride;

	if (localsBytes > 0)
		std::memset(frame->m_localsRegion, 0, localsBytes);

	std::size_t initializationPins = 0;
	if (externalReturnDestination != nullptr)
	{
		frame->m_returnEntry = externalReturnDestination;
	}
	else if (returnShape != nullptr && !returnShape->is_reference() && returnShape->get_size() > 0)
	{
		// only a value return needs owned storage; a reference result is the
		// object the body already built
		if (collector == nullptr)
			throw std::runtime_error("a return destination requires a garbage collector");

		ObjectInstance destination = collector->allocate_instance(returnShape);
		collector->pin(destination);
		++initializationPins;
		frame->m_returnEntry = destination.get_memory();
	}

	std::size_t cursor = 0;
	if (planned)
	{
		for (std::size_t i = 0; i < localCount; ++i)
		{
			const FrameSlotPlan& plan = plans[i];
			LocalSlot& local = frame->m_localSlots[i];
			local.shape = plan.shape;
			local.dataAddress = nullptr;
			local.value = nullptr;

			const bool isNullable = has_flag(plan.flags, FrameSlotFlag::Nullable);
			const bool isOpen = has_flag(plan.flags, FrameSlotFlag::Open);
			local.flags = static_cast<std::uint8_t>((isNullable ? LocalSlot::FlagNullable : 0u) | (isOpen ? LocalSlot::FlagOpen : 0u));
			local.update_shape_cache();

			if (has_flag(plan.flags, FrameLayout::ReturnSlotFlag))
			{
				if (frame->m_returnEntry != nullptr)
				{
					local.dataAddress = frame->m_returnEntry;
					local.value = local.dataAddress;
					continue;
				}

				if ((collector != nullptr) && (local.shape != nullptr))
				{
					ObjectInstance cell = collector->allocate_instance(local.shape);
					collector->pin(cell);
					++initializationPins;
					local.value = cell.get_memory();
				}

				continue;
			}

			if (has_flag(plan.flags, FrameSlotFlag::OwnsData))
			{
				std::byte* slotBlock = frame->m_localsRegion + cursor;
				const std::size_t blockBytes = plan.dataBytes;
				write_frame_object_header(slotBlock, local.shape);

				local.dataAddress = slotBlock + OBJECT_HEADER_BYTES;
				cursor += blockBytes;

				if (!isNullable)
					local.value = local.dataAddress;

				if (local.shape->is_reference() && local.shape->has_inline_scalar_cells())
				{
					std::size_t fieldCursor = OBJECT_HEADER_BYTES + gmt::align_up(local.shape->get_size(), sizeof(void*));
					for (const TypeShape::SlotInfo& field : local.shape->slots_span())
					{
						if ((field.fieldShape == nullptr) || field.isReference || field.isNullable)
							continue;

						std::byte* cell = slotBlock + fieldCursor;
						write_frame_object_header(cell, field.fieldShape);
						fieldCursor += OBJECT_HEADER_BYTES + gmt::align_up(field.fieldShape->get_size(), sizeof(void*));

						std::byte* cellPayload = cell + OBJECT_HEADER_BYTES;
						std::memcpy(local.dataAddress + field.offset, &cellPayload, sizeof(std::byte*));
					}
				}

				continue;
			}

			if (has_flag(plan.flags, FrameSlotFlag::HeapCell))
			{
				if (collector == nullptr)
					throw std::runtime_error("a heap local requires a garbage collector");

				ObjectInstance cell = collector->allocate_instance(local.shape);
				collector->pin(cell);
				++initializationPins;
				local.value = cell.get_memory();
			}
		}
	}
	else
	{
		for (std::size_t i = 0; i < localCount; ++i)
		{
			LocalSlot& local = frame->m_localSlots[i];
			local.shape = local_shape(i);
			local.dataAddress = nullptr;
			local.value = nullptr;

			StructSymbol* type = local_type(i);
			const bool isNullable = (type != nullptr) && (type->get_kind() == SyntaxKind::NullableType);
			const bool isOpen = (type == nullptr) || (type->get_kind() == SyntaxKind::TypeParameter);
			local.flags = static_cast<std::uint8_t>((isNullable ? LocalSlot::FlagNullable : 0u) | (isOpen ? LocalSlot::FlagOpen : 0u));
			local.update_shape_cache();

			// a returned value is built where the caller reads it: the frame's return slot,
			// which already carries the declared shape's header
			if ((i >= argumentCount) && (local.shape != nullptr) && !isNullable
				&& (frame->m_layout != nullptr)
				&& (frame->m_layout->get_variable_slots()[i - argumentCount].verdict == PlacementVerdict::ReturnSlot))
			{
				if (frame->m_returnEntry != nullptr)
				{
					local.dataAddress = frame->m_returnEntry;
					local.value = local.dataAddress;
					continue;
				}

				// no return storage to borrow (a zero-size or void return): the value
				// travels as a heap object instead of landing in a recycled frame
				if (collector != nullptr)
				{
					ObjectInstance cell = collector->allocate_instance(local.shape);
					collector->pin(cell);
					++initializationPins;
					local.value = cell.get_memory();
				}

				continue;
			}

			if (owns_local_data(i, local.shape))
			{
				// in-place storage: the object keeps its own header, so a reference to
				// it identifies itself as frame storage wherever it travels
				std::byte* slotBlock = frame->m_localsRegion + cursor;
				const std::size_t blockBytes = data_bytes(local.shape);
				write_frame_object_header(slotBlock, local.shape);

				local.dataAddress = slotBlock + OBJECT_HEADER_BYTES;
				cursor += blockBytes;

				if (!isNullable)
					local.value = local.dataAddress;

				if (local.shape->is_reference() && local.shape->has_inline_scalar_cells())
				{
					std::size_t fieldCursor = OBJECT_HEADER_BYTES + gmt::align_up(local.shape->get_size(), sizeof(void*));
					for (const TypeShape::SlotInfo& field : local.shape->slots_span())
					{
						if ((field.fieldShape == nullptr) || field.isReference || field.isNullable)
							continue;

						std::byte* cell = slotBlock + fieldCursor;
						write_frame_object_header(cell, field.fieldShape);
						fieldCursor += OBJECT_HEADER_BYTES + gmt::align_up(field.fieldShape->get_size(), sizeof(void*));

						std::byte* cellPayload = cell + OBJECT_HEADER_BYTES;
						std::memcpy(local.dataAddress + field.offset, &cellPayload, sizeof(std::byte*));
					}
				}

				continue;
			}

			if ((i >= argumentCount) && (local.shape != nullptr) && !local.shape->is_reference() && !isNullable)
			{
				if (collector == nullptr)
					throw std::runtime_error("a heap local requires a garbage collector");

				ObjectInstance cell = collector->allocate_instance(local.shape);
				collector->pin(cell);
				++initializationPins;
				local.value = cell.get_memory();
			}
		}
	}

	if (initializationPins > 0)
		collector->unpin(initializationPins);

	return frame;
}

void CallStackFrame::destroy(CallStackFrame* frame, FrameBlockPool* pool)
{
	if (frame == nullptr)
		return;

	const std::size_t bytes = frame->m_blockBytes;
	frame->~CallStackFrame();

	if (pool != nullptr)
		pool->release(reinterpret_cast<std::byte*>(frame), bytes);
	else
		gmt::mem_free(frame);
}


ObjectInstance CallStackFrame::get_local_address(std::uint16_t slot)
{
	// the caller is about to construct a value here: reused storage starts a new
	// object's life, and a slot that owns none yet gets a cell of its own
	return ensure_local_storage(slot);
}

ObjectInstance CallStackFrame::ensure_local_storage(std::uint16_t slot)
{
	LocalSlot& local = m_localSlots[slot];

	// reused storage is handed out for a construction, which starts a new object
	if (local.dataAddress != nullptr)
	{
		header_of(local.dataAddress)->clear_finalized();
		return ObjectInstance(local.shape, local.dataAddress, m_collector);
	}

	if (local.value != nullptr)
	{
		header_of(local.value)->clear_finalized();
		return get_local(slot);
	}

	if ((m_collector == nullptr) || (local.shape == nullptr))
		return ObjectInstance::null();

	ObjectInstance instance = m_collector->allocate_instance(local.shape);
	local.value = instance.get_memory();
	return instance;
}

FrameEntryView CallStackFrame::get_local_view(std::uint16_t slot) const
{
	FrameEntryView view{};
	view.shape = m_localSlots[slot].shape;
	view.isReferenceStorage = true;
	view.payloadAddress = reinterpret_cast<std::byte*>(&m_localSlots[slot].value);
	return view;
}

std::byte* CallStackFrame::get_local_entry(std::uint16_t slot) const
{
	return reinterpret_cast<std::byte*>(&m_localSlots[slot].value);
}

FrameEntryView CallStackFrame::get_return_view() const
{
	FrameEntryView view{};
	view.shape = m_returnSlot.get_shape();
	view.isReferenceStorage = false;
	view.payloadAddress = m_returnSlot.get_memory();
	return view;
}

void CallStackFrame::complete_return(ObjectInstance value)
{
	if (value == nullptr || value.get_memory() == nullptr)
	{
		m_returnSlot = ObjectInstance(m_returnShape, nullptr, m_collector);
		return;
	}

	if (m_returnShape != nullptr && !m_returnShape->is_reference())
	{
		if (m_returnEntry != nullptr && value.get_memory() != m_returnEntry)
			std::memcpy(m_returnEntry, value.get_memory(), m_returnShape->get_size());

		m_returnSlot = ObjectInstance(m_returnShape, m_returnEntry, m_collector);
		return;
	}

	// an open return type has no declared shape: the value carries its own.
	// A stack-pinned scalar must be copied out before this frame's block is released.
	const TypeShape* shape = m_returnShape != nullptr ? m_returnShape : value.get_shape();
	if (shape != nullptr && !shape->is_reference() && header_of(value.get_memory())->is_stack_pinned())
	{
		if (m_returnEntry != nullptr)
		{
			std::memcpy(m_returnEntry, value.get_memory(), shape->get_size());
			m_returnSlot = ObjectInstance(shape, m_returnEntry, m_collector);
			return;
		}

		if (m_collector != nullptr)
		{
			ObjectInstance cell = m_collector->allocate_instance(shape);
			std::memcpy(cell.get_memory(), value.get_memory(), shape->get_size());
			m_returnSlot = cell;
			return;
		}
	}

	m_returnSlot = ObjectInstance(shape, value.get_memory(), m_collector);
}

void CallStackFrame::set_return_result(ObjectInstance value)
{
	m_returnSlot = ObjectInstance(m_returnShape != nullptr ? m_returnShape : value.get_shape(), value.get_memory(), m_collector);
}

void CallStackFrame::write_return(const TypeShape* shape, const void* payload, std::size_t bytes)
{
	if (payload != nullptr && bytes > 0)
	{
		if (m_returnEntry != nullptr)
		{
			const std::size_t limit = get_return_payload_bytes();
			std::memcpy(m_returnEntry, payload, bytes < limit ? bytes : limit);
			m_returnSlot = ObjectInstance(m_returnShape, m_returnEntry, m_collector);
			return;
		}

		// an open return type carries no storage: the value gets a cell of its own
		if (m_collector != nullptr && shape != nullptr && bytes <= shape->get_size())
		{
			ObjectInstance cell = m_collector->allocate_instance(shape);
			std::memcpy(cell.get_memory(), payload, bytes);
			m_returnSlot = cell;
			return;
		}
	}

	m_returnSlot = ObjectInstance(m_returnShape, nullptr, m_collector);
}


