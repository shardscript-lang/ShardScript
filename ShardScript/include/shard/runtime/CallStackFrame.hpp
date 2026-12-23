#pragma once
#include <shard/Definitions.hpp>

#include <shard/pragmatic/FrameLayout.hpp>
#include <shard/pragmatic/PragmaticModel.hpp>
#include <shard/pragmatic/TypeShape.hpp>

#include <shard/runtime/ObjectHeader.hpp>
#include <shard/runtime/ObjectInstance.hpp>

#include <shard/semantic/SemanticModel.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>

#include <gmt/Containers.hpp>
#include <gmt/Ref.hpp>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <vector>

namespace shard
{
	// ---- forward declarations --------------------------------------------------

	/// <summary>
	/// The collector keeps frames in an intrusive list and reads their slots, so it needs this
	/// header; the declaration stays here because that is a genuine cycle.
	/// </summary>
	class GarbageCollector;

	// ---- frame value types -----------------------------------------------------

	/// <summary>
	/// Why a frame stopped running: it returned, it raised, or it is waiting on a task.
	/// </summary>
	enum class InterruptionReason
	{
		None,
		ValueReturned,
		ExceptionRaised,
		Awaiting
	};

	/// <summary>
	/// One catch region: where its handler starts, and the stack depths to restore when unwinding
	/// enters it.
	/// </summary>
	struct ExceptionHandlerRecord
	{
		std::size_t handlerOffset;
		std::size_t deferStackBase;
		std::size_t evalDepthBase;
	};

	/// <summary>
	/// How one eval entry is stored: either the value itself sits in the entry, or the entry holds
	/// a pointer to it.
	/// </summary>
	struct FrameEntryView
	{
		const TypeShape* shape;
		bool isReferenceStorage;
		std::byte* payloadAddress;
	};

	/// <summary>
	/// Free lists of frame blocks, one per size class, so a call and its locals are carved from
	/// recycled storage instead of the heap.
	/// </summary>
	class SHARD_API FrameBlockPool
	{
		// ---- fields ------------------------------------------------------------

		static constexpr std::size_t MaxClasses = 32;
		std::byte* m_heads[MaxClasses] = {};

		// ---- methods -----------------------------------------------------------

		static std::size_t class_of(std::size_t bytes);

	public:
		// ---- ctors -------------------------------------------------------------

		FrameBlockPool() = default;
		~FrameBlockPool();

		FrameBlockPool(const FrameBlockPool&) = delete;
		FrameBlockPool& operator=(const FrameBlockPool&) = delete;

		// ---- methods -----------------------------------------------------------

		std::byte* acquire(std::size_t bytes);
		void release(std::byte* block, std::size_t bytes);
		void release_all();
	};

	/// <summary>
	/// One call in flight: the method it runs, the block it was given, its eval stack, its locals,
	/// its return storage and its unwinding state. Frames are chained twice, along the call stack
	/// and along the collector's list of active frames.
	/// </summary>
	class SHARD_API CallStackFrame
	{
		friend class VirtualMachine;

		// ---- types -------------------------------------------------------------

		/// <summary>
		/// One local or argument slot, its backing storage, current value pointer, and cached scalar size.
		/// </summary>
		struct alignas(32) LocalSlot
		{
			static constexpr std::uint8_t FlagNullable = 1u << 0;
			static constexpr std::uint8_t FlagOpen = 1u << 1;
			static constexpr std::uint8_t FlagInlineValue = 1u << 2;

			const TypeShape* shape = nullptr;
			std::byte* dataAddress = nullptr;
			std::byte* value = nullptr;
			std::uint32_t valueSize = 0;
			std::uint8_t flags = 0;

			SHARD_FORCE_INLINE void update_shape_cache()
			{
				if ((shape != nullptr) && !shape->is_reference())
				{
					valueSize = static_cast<std::uint32_t>(shape->get_size());
					flags = static_cast<std::uint8_t>(flags | FlagInlineValue);
				}
				else
				{
					valueSize = 0;
					flags = static_cast<std::uint8_t>(flags & ~FlagInlineValue);
				}
			}
		};

		static_assert(sizeof(LocalSlot) == 32);

		// ---- fields ------------------------------------------------------------

		// ---- hot cache line 0 (64 bytes) ---------------------------------------

		std::byte* m_evalTop = nullptr;
		std::byte* m_evalEnd = nullptr;
		std::byte* m_evalRegion = nullptr;
		std::size_t m_evalStride = 0;
		LocalSlot* m_localSlots = nullptr;
		GarbageCollector* m_collector = nullptr;
		MethodSymbol* m_method = nullptr;
		std::uint16_t m_localCount = 0;
		std::uint16_t m_argumentCount = 0;
		InterruptionReason m_interruption = InterruptionReason::None;
		bool m_isVoid = false;

		// ---- warm lifecycle and frame links ------------------------------------

		CallStackFrame* m_previous = nullptr;
		CallStackFrame* m_activePrevious = nullptr;
		CallStackFrame* m_activeNext = nullptr;
		std::byte* m_localsRegion = nullptr;
		const TypeShape* m_returnShape = nullptr;
		std::byte* m_returnEntry = nullptr;
		const FrameLayout* m_layout = nullptr;
		std::size_t m_blockBytes = 0;
		std::uint16_t m_variableCount = 0;
		bool m_hasAsyncChildren = false;
		bool m_suspendedAtReturn = false;
		bool m_runnable = false;

		// ---- cold return, unwinding and async state ----------------------------

		ObjectInstance m_returnSlot;
		RuntimeTypeArgument* m_typeArguments = nullptr;
		std::uint16_t m_typeArgumentCount = 0;
		std::size_t m_instructionPointer = 0;
		std::byte* m_asyncState = nullptr;
		std::byte* m_awaitedState = nullptr;
		std::uint32_t m_pendingChildren = 0;
		ObjectInstance m_currentException;
		gmt::vector<std::size_t> m_deferStack;
		gmt::vector<ExceptionHandlerRecord> m_exceptionHandlers;

		// ---- ctors -------------------------------------------------------------

		CallStackFrame() = default;

		// ---- methods -----------------------------------------------------------

		[[noreturn]] static SHARD_NOINLINE void throw_eval_overflow();
		[[noreturn]] static SHARD_NOINLINE void throw_eval_underflow();
		[[noreturn]] static SHARD_NOINLINE void throw_slot_out_of_range();

		SHARD_FORCE_INLINE static void copy_scalar_payload(std::byte* destination, const void* source, std::size_t bytes)
		{
			if (bytes == sizeof(std::uint64_t)) [[likely]]
			{
				std::uint64_t word;
				std::memcpy(&word, source, sizeof(std::uint64_t));
				std::memcpy(destination, &word, sizeof(std::uint64_t));
				return;
			}

			if (bytes == sizeof(std::uint8_t))
			{
				std::uint8_t byteValue;
				std::memcpy(&byteValue, source, sizeof(std::uint8_t));
				std::memcpy(destination, &byteValue, sizeof(std::uint8_t));
				return;
			}

			if (bytes > 0)
				std::memcpy(destination, source, bytes);
		}

		SHARD_FORCE_INLINE void discard_entry()
		{
			std::byte* const top = m_evalTop;
			if (top <= m_evalRegion) [[unlikely]]
				throw_eval_underflow();

			m_evalTop = top - m_evalStride;
		}

		SHARD_FORCE_INLINE void pop_to_local(std::uint16_t slot)
		{
			std::byte* const top = m_evalTop;
			if ((top > m_evalRegion) && (slot < m_localCount)) [[likely]]
			{
				LocalSlot& local = m_localSlots[slot];
				std::byte* const topEntry = top - m_evalStride;
				const auto* const topHeader = reinterpret_cast<const ObjectHeader*>(topEntry);

				const bool inlineNonOpen = (local.flags & (LocalSlot::FlagInlineValue | LocalSlot::FlagOpen)) == LocalSlot::FlagInlineValue;
				if ((local.dataAddress != nullptr)
					& inlineNonOpen
					& (topHeader->control == ObjectHeader::STACK_PINNED)
					& (topHeader->shape == local.shape)) [[likely]]
				{
					m_evalTop = topEntry;
					local.value = local.dataAddress;
					copy_scalar_payload(local.dataAddress, topEntry + EntryHeaderSize, local.valueSize);
					return;
				}
			}

			set_local(slot, pop_entry());
		}

		SHARD_FORCE_INLINE bool has_async_children() const { return m_hasAsyncChildren; }

		SHARD_FORCE_INLINE ObjectInstance get_inline_or_value_storage(std::uint16_t slot, bool calleeNeedsBuffer)
		{
			LocalSlot& local = m_localSlots[slot];
			if (local.dataAddress != nullptr)
			{
				header_of(local.dataAddress)->clear_finalized();
				return ObjectInstance(local.shape, local.dataAddress, m_collector);
			}

			const bool isValueSlot = local.shape != nullptr && !local.shape->is_reference();
			if (calleeNeedsBuffer || isValueSlot)
				return ensure_local_storage(slot);

			return ObjectInstance::null();
		}

		SHARD_FORCE_INLINE FrameEntryView entry_view(std::byte* entry) const
		{
			return peek_entry(entry);
		}

		SHARD_FORCE_INLINE std::byte* entry_at(std::size_t depth) const
		{
			return m_evalRegion + m_evalStride * depth;
		}

		/// <summary>
		/// Materializes a slot whose storage has to come from the collector.
		/// </summary>
		std::byte* allocate_local_cell(std::uint16_t slot);

	public:
		// ---- fields ------------------------------------------------------------

		/// <summary>
		/// The eval region reserves one ObjectHeader per entry, so the entry header and the header
		/// of the value it holds are the same bytes.
		/// </summary>
		static constexpr std::size_t EntryHeaderSize = OBJECT_HEADER_BYTES;

		// ---- ctors -------------------------------------------------------------

		CallStackFrame(const CallStackFrame&) = delete;
		CallStackFrame& operator=(const CallStackFrame&) = delete;

		// ---- methods -----------------------------------------------------------

		// ---- lifetime ----------------------------------------------------------

		static CallStackFrame* create(MethodSymbol* method, const FrameLayout* layout, SemanticModel& model, PragmaticModel& pragmatic, CallStackFrame* previous, GarbageCollector* collector = nullptr, std::byte* externalReturnDestination = nullptr, std::size_t externalReturnPayload = 0, FrameBlockPool* pool = nullptr, std::span<const RuntimeTypeArgument> typeArguments = {});
		static void destroy(CallStackFrame* frame, FrameBlockPool* pool = nullptr);

		// ---- links -------------------------------------------------------------

		SHARD_FORCE_INLINE MethodSymbol* get_method() const { return m_method; }
		SHARD_FORCE_INLINE CallStackFrame* get_previous() const { return m_previous; }

		// ---- type arguments ----------------------------------------------------

		SHARD_FORCE_INLINE std::span<const RuntimeTypeArgument> get_type_arguments() const
		{
			return std::span<const RuntimeTypeArgument>(m_typeArguments, m_typeArgumentCount);
		}

		SHARD_FORCE_INLINE RuntimeTypeArgument get_type_argument(std::size_t index) const
		{
			return index < m_typeArgumentCount ? m_typeArguments[index] : RuntimeTypeArgument();
		}

		SHARD_FORCE_INLINE CallStackFrame* get_active_previous() const { return m_activePrevious; }
		SHARD_FORCE_INLINE CallStackFrame* get_active_next() const { return m_activeNext; }
		SHARD_FORCE_INLINE void set_active_previous(CallStackFrame* frame) { m_activePrevious = frame; }
		SHARD_FORCE_INLINE void set_active_next(CallStackFrame* frame) { m_activeNext = frame; }

		// ---- code --------------------------------------------------------------

		SHARD_FORCE_INLINE std::size_t get_instruction_pointer() const { return m_instructionPointer; }
		SHARD_FORCE_INLINE void set_instruction_pointer(std::size_t offset) { m_instructionPointer = offset; }

		SHARD_FORCE_INLINE InterruptionReason get_interruption() const { return m_interruption; }
		SHARD_FORCE_INLINE void set_interruption(InterruptionReason reason) { m_interruption = reason; }

		// ---- unwinding ---------------------------------------------------------

		SHARD_FORCE_INLINE ObjectInstance get_current_exception() const { return m_currentException; }
		SHARD_FORCE_INLINE void set_current_exception(ObjectInstance value) { m_currentException = value; }

		SHARD_FORCE_INLINE gmt::vector<std::size_t>& get_defer_stack() { return m_deferStack; }
		SHARD_FORCE_INLINE gmt::vector<ExceptionHandlerRecord>& get_exception_handlers() { return m_exceptionHandlers; }

		// ---- eval stack --------------------------------------------------------

		SHARD_FORCE_INLINE static FrameEntryView peek_entry(std::byte* entry)
		{
			const auto* objectHeader = reinterpret_cast<const ObjectHeader*>(entry);

			FrameEntryView view{};
			view.shape = objectHeader->shape;
			view.isReferenceStorage = (objectHeader->control & ObjectHeader::ENTRY_TAG) != 0;
			view.payloadAddress = entry + EntryHeaderSize;
			return view;
		}

		SHARD_FORCE_INLINE void push_entry(const TypeShape* shape, bool isReferenceStorage, const void* payload, std::size_t payloadBytes)
		{
			std::byte* const entry = m_evalTop;
			if (entry >= m_evalEnd) [[unlikely]]
				throw_eval_overflow();

			const std::size_t stride = m_evalStride;

			// the entry header doubles as the header of the value it holds; the region is frame
			// storage, so nothing here is ever reference counted
			auto* const objectHeader = reinterpret_cast<ObjectHeader*>(entry);
			objectHeader->shape = shape;
			objectHeader->control = ObjectHeader::STACK_PINNED
				| (isReferenceStorage ? ObjectHeader::ENTRY_TAG : 0u);
			objectHeader->payloadBytes = static_cast<std::uint32_t>(payloadBytes);

			copy_scalar_payload(entry + EntryHeaderSize, payload, payloadBytes);

			m_evalTop = entry + stride;
		}

		SHARD_FORCE_INLINE ObjectInstance pop_entry()
		{
			std::byte* const top = m_evalTop;
			if (top <= m_evalRegion) [[unlikely]]
				throw_eval_underflow();

			std::byte* const entry = top - m_evalStride;
			m_evalTop = entry;
			FrameEntryView view = entry_view(entry);
			if (view.isReferenceStorage)
			{
				std::byte* pointer;
				std::memcpy(&pointer, view.payloadAddress, sizeof(std::byte*));
				return ObjectInstance(view.shape, pointer, m_collector);
			}

			return ObjectInstance(view.shape, view.payloadAddress, m_collector);
		}

		SHARD_FORCE_INLINE ObjectInstance peek_entry() const
		{
			std::byte* const top = m_evalTop;
			if (top <= m_evalRegion) [[unlikely]]
				throw_eval_underflow();

			FrameEntryView view = entry_view(top - m_evalStride);
			if (view.isReferenceStorage)
			{
				std::byte* pointer;
				std::memcpy(&pointer, view.payloadAddress, sizeof(std::byte*));
				return ObjectInstance(view.shape, pointer, m_collector);
			}

			return ObjectInstance(view.shape, view.payloadAddress, m_collector);
		}

		SHARD_FORCE_INLINE ObjectInstance peek_entry_at(std::size_t depthFromTop) const
		{
			const std::size_t usedBytes = static_cast<std::size_t>(m_evalTop - m_evalRegion);
			const std::size_t offsetBytes = (depthFromTop + 1) * m_evalStride;
			if ((m_evalStride == 0) || (offsetBytes > usedBytes)) [[unlikely]]
				throw_eval_underflow();

			FrameEntryView view = entry_view(m_evalTop - offsetBytes);
			if (view.isReferenceStorage)
			{
				std::byte* pointer;
				std::memcpy(&pointer, view.payloadAddress, sizeof(std::byte*));
				return ObjectInstance(view.shape, pointer, m_collector);
			}

			return ObjectInstance(view.shape, view.payloadAddress, m_collector);
		}

		SHARD_FORCE_INLINE std::size_t get_eval_depth() const
		{
			return m_evalStride > 0 ? static_cast<std::size_t>(m_evalTop - m_evalRegion) / m_evalStride : 0;
		}

		SHARD_FORCE_INLINE void reset_eval_depth(std::size_t depth)
		{
			m_evalTop = m_evalRegion + m_evalStride * depth;
		}

		// ---- locals ------------------------------------------------------------

		SHARD_FORCE_INLINE std::uint16_t get_argument_count() const { return m_argumentCount; }
		SHARD_FORCE_INLINE std::uint16_t get_variable_count() const { return m_variableCount; }
		SHARD_FORCE_INLINE std::uint16_t get_local_count() const { return m_localCount; }

		SHARD_FORCE_INLINE ObjectInstance get_local(std::uint16_t slot) const
		{
			const LocalSlot& local = m_localSlots[slot];
			return ObjectInstance(local.shape, local.value, m_collector);
		}

		SHARD_FORCE_INLINE void set_local(std::uint16_t slot, ObjectInstance value)
		{
			if (slot >= m_localCount) [[unlikely]]
				throw_slot_out_of_range();

			LocalSlot& local = m_localSlots[slot];
			if ((value.get_shape() != nullptr) && ((local.shape == nullptr) || ((local.flags & LocalSlot::FlagOpen) != 0))) [[unlikely]]
			{
				local.shape = value.get_shape();
				local.update_shape_cache();
			}

			if ((local.flags & LocalSlot::FlagInlineValue) == 0)
			{
				local.value = value.get_memory();
				return;
			}

			if (value == nullptr) [[unlikely]]
			{
				local.value = nullptr;
				return;
			}

			std::byte* destination = local.dataAddress;
			if (destination == nullptr)
				destination = local.value;

			if (destination == nullptr) [[unlikely]]
				destination = allocate_local_cell(slot);

			local.value = destination;
			copy_scalar_payload(destination, value.get_memory(), local.valueSize);
		}

		SHARD_FORCE_INLINE void store_inline_local(std::uint16_t slot, const TypeShape* shape, const void* payload, std::size_t bytes)
		{
			LocalSlot& local = m_localSlots[slot];
			if (((local.flags & LocalSlot::FlagInlineValue) != 0) & (local.shape == shape) & (local.dataAddress != nullptr)) [[likely]]
			{
				local.value = local.dataAddress;
				copy_scalar_payload(local.dataAddress, payload, bytes);
				return;
			}

			if ((local.shape == nullptr) || ((local.flags & LocalSlot::FlagOpen) != 0)) [[unlikely]]
			{
				local.shape = shape;
				local.update_shape_cache();
			}

			std::byte* destination = local.dataAddress;
			if (destination == nullptr)
				destination = local.value;

			if (destination == nullptr) [[unlikely]]
				destination = allocate_local_cell(slot);

			local.value = destination;
			copy_scalar_payload(destination, payload, bytes);
		}

		/// <summary>
		/// An argument slot keeps the shape of the value the caller passed: the declared parameter
		/// type is only a static view, and native code reads the argument as the object it truly is.
		/// </summary>
		SHARD_FORCE_INLINE void set_argument(std::uint16_t slot, ObjectInstance value)
		{
			if (slot >= m_localCount) [[unlikely]]
				throw_slot_out_of_range();

			LocalSlot& local = m_localSlots[slot];
			if ((local.flags & LocalSlot::FlagInlineValue) == 0)
			{
				const TypeShape* concrete = value.get_concrete_shape();
				if (concrete != nullptr)
				{
					local.shape = concrete;
					local.update_shape_cache();
				}

				local.value = value.get_memory();
				return;
			}

			// a value argument with no storage of its own stays in the caller's
			if ((value == nullptr) || (local.dataAddress == nullptr))
			{
				local.value = value.get_memory();
				return;
			}

			copy_scalar_payload(local.dataAddress, value.get_memory(), local.valueSize);
			local.value = local.dataAddress;
		}

		SHARD_FORCE_INLINE void push_local(std::uint16_t slot)
		{
			const LocalSlot& local = m_localSlots[slot];
			std::byte* const pointer = local.value;
			if (((local.flags & LocalSlot::FlagInlineValue) != 0) && (pointer != nullptr)) [[likely]]
			{
				push_entry(local.shape, false, pointer, local.valueSize);
				return;
			}

			push_entry(local.shape, true, &pointer, sizeof(std::byte*));
		}

		ObjectInstance get_local_address(std::uint16_t slot);
		ObjectInstance ensure_local_storage(std::uint16_t slot);
		FrameEntryView get_local_view(std::uint16_t slot) const;
		std::byte* get_local_entry(std::uint16_t slot) const;

		// ---- return ------------------------------------------------------------

		void complete_return(ObjectInstance value);
		void set_return_result(ObjectInstance value);

		/// <summary>
		/// Writes a scalar result: straight into the frame's storage, or into a cell when the
		/// declared return type is open and carries no storage.
		/// </summary>
		void write_return(const TypeShape* shape, const void* payload, std::size_t bytes);

		FrameEntryView get_return_view() const;

		SHARD_FORCE_INLINE ObjectInstance get_return_slot() const { return m_returnSlot; }
		SHARD_FORCE_INLINE ObjectInstance get_return_destination() const { return ObjectInstance(m_returnShape, m_returnEntry, m_collector); }
		SHARD_FORCE_INLINE std::byte* get_return_entry() const { return m_returnEntry; }
		SHARD_FORCE_INLINE std::size_t get_return_payload_bytes() const { return m_returnShape != nullptr ? m_returnShape->get_size() : 0; }

		// ---- async -------------------------------------------------------------

		SHARD_FORCE_INLINE std::uint32_t get_pending_children() const { return m_pendingChildren; }
		SHARD_FORCE_INLINE void increment_pending_children() { ++m_pendingChildren; m_hasAsyncChildren = true; }
		SHARD_FORCE_INLINE void decrement_pending_children() { if (m_pendingChildren > 0) --m_pendingChildren; }

		SHARD_FORCE_INLINE std::byte* get_async_state() const { return m_asyncState; }
		SHARD_FORCE_INLINE void set_async_state(std::byte* state) { m_asyncState = state; }

		SHARD_FORCE_INLINE std::byte* get_awaited_state() const { return m_awaitedState; }
		SHARD_FORCE_INLINE void set_awaited_state(std::byte* state) { m_awaitedState = state; }

		SHARD_FORCE_INLINE bool get_suspended_at_return() const { return m_suspendedAtReturn; }
		SHARD_FORCE_INLINE void set_suspended_at_return(bool value) { m_suspendedAtReturn = value; }

		SHARD_FORCE_INLINE bool get_is_runnable() const { return m_runnable; }
		SHARD_FORCE_INLINE void set_is_runnable(bool value) { m_runnable = value; }

		// ---- traversal ---------------------------------------------------------

		template<typename F>
		void for_each_live_entry(F&& visitor)
		{
			for (std::byte* entry = m_evalRegion; entry < m_evalTop; entry += m_evalStride)
			{
				FrameEntryView view = entry_view(entry);
				if (view.shape != nullptr)
					visitor(view);
			}
		}

		template<typename F>
		void for_each_local(F&& visitor) const
		{
			for (std::size_t i = 0; i < m_localCount; ++i)
				visitor(get_local(static_cast<std::uint16_t>(i)));
		}
	};
}