#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SymbolBuilder.hpp>

#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DestructorSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/ParameterSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <shard/libframework/FuncCallState.hpp>
#include <shard/parsing/SyntaxNode.hpp>
#include <shard/parsing/TextLocation.hpp>
#include <shard/runtime/CallStackFrame.hpp>
#include <shard/runtime/VirtualMachine.hpp>

#include <gmt/Allocator.hpp>
#include <gmt/Containers.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>

using namespace shard;

namespace
{
	constexpr std::size_t STACK_TRACE_INLINE_CAPACITY = 16;
	constexpr std::int64_t INITIAL_OVERFLOW_CAPACITY = 16;

	struct StackTraceFrame
	{
		MethodSymbol* method = nullptr;
		TextLocation location{};
	};

	struct StackTraceStorage
	{
		std::int64_t count = 0;
		std::int64_t overflowCapacity = 0;
		StackTraceFrame* overflow = nullptr;
		std::array<StackTraceFrame, STACK_TRACE_INLINE_CAPACITY> inlineFrames{};
	};

	StackTraceStorage* storage_of(ObjectInstance instance)
	{
		if (instance.is_null() || instance.get_memory() == nullptr)
			return nullptr;

		return reinterpret_cast<StackTraceStorage*>(instance.get_memory());
	}

	const StackTraceStorage* storage_of_const(ObjectInstance instance)
	{
		if (instance.is_null() || instance.get_memory() == nullptr)
			return nullptr;

		return reinterpret_cast<const StackTraceStorage*>(instance.get_memory());
	}

	void reset_storage(StackTraceStorage* storage)
	{
		if (storage == nullptr)
			return;

		new (storage) StackTraceStorage{};
	}

	void release_storage(StackTraceStorage* storage)
	{
		if (storage == nullptr)
			return;

		if (storage->overflow != nullptr)
		{
			gmt::mem_free(storage->overflow);
			storage->overflow = nullptr;
		}

		storage->overflowCapacity = 0;
		storage->count = 0;
	}

	bool grow_overflow(StackTraceStorage& storage, std::int64_t requiredCapacity)
	{
		std::int64_t newCapacity = storage.overflowCapacity > 0
			? storage.overflowCapacity * 2
			: INITIAL_OVERFLOW_CAPACITY;

		if (newCapacity < requiredCapacity)
			newCapacity = requiredCapacity;

		const std::size_t bytes = static_cast<std::size_t>(newCapacity) * sizeof(StackTraceFrame);
		void* raw = gmt::mem_alloc_aligned(bytes, alignof(StackTraceFrame));

		if (raw == nullptr)
			return false;

		StackTraceFrame* newBuffer = static_cast<StackTraceFrame*>(raw);
		const std::int64_t inlineCount = static_cast<std::int64_t>(STACK_TRACE_INLINE_CAPACITY);
		const std::int64_t existingOverflowCount = storage.count > inlineCount
			? (storage.count - inlineCount)
			: 0;

		if (existingOverflowCount > 0 && storage.overflow != nullptr)
		{
			std::memcpy(
				newBuffer,
				storage.overflow,
				static_cast<std::size_t>(existingOverflowCount) * sizeof(StackTraceFrame));
		}

		if (storage.overflow != nullptr)
			gmt::mem_free(storage.overflow);

		storage.overflow = newBuffer;
		storage.overflowCapacity = newCapacity;
		return true;
	}

	bool append_frame(StackTraceStorage& storage, MethodSymbol* method, const TextLocation& location)
	{
		const std::int64_t inlineCount = static_cast<std::int64_t>(STACK_TRACE_INLINE_CAPACITY);

		if (storage.count < inlineCount)
		{
			StackTraceFrame& slot = storage.inlineFrames[static_cast<std::size_t>(storage.count)];
			slot.method = method;
			slot.location = location;
			++storage.count;
			return true;
		}

		const std::int64_t overflowIndex = storage.count - inlineCount;

		if (overflowIndex >= storage.overflowCapacity)
		{
			if (!grow_overflow(storage, overflowIndex + 1))
				return false;
		}

		StackTraceFrame& slot = storage.overflow[static_cast<std::size_t>(overflowIndex)];
		slot.method = method;
		slot.location = location;
		++storage.count;
		return true;
	}

	const StackTraceFrame* frame_at(const StackTraceStorage& storage, std::int64_t index)
	{
		if (index < 0 || index >= storage.count)
			return nullptr;

		const std::int64_t inlineCount = static_cast<std::int64_t>(STACK_TRACE_INLINE_CAPACITY);

		if (index < inlineCount)
			return &storage.inlineFrames[static_cast<std::size_t>(index)];

		if (storage.overflow == nullptr)
			return nullptr;

		return &storage.overflow[static_cast<std::size_t>(index - inlineCount)];
	}

	bool is_native_convention(CallingConvention convention)
	{
		if (convention == CallingConvention::NativeSync)
			return true;

		if (convention == CallingConvention::NativeAsync)
			return true;

		return convention == CallingConvention::CDecl;
	}

	void append_int(gmt::wstring& out, std::int64_t value)
	{
		wchar_t buffer[32];
		std::uint64_t magnitude = value < 0
			? (0ULL - static_cast<std::uint64_t>(value))
			: static_cast<std::uint64_t>(value);
		wchar_t* cursor = buffer + 32;

		if (magnitude == 0)
		{
			*--cursor = L'0';
		}
		else
		{
			while (magnitude > 0)
			{
				*--cursor = static_cast<wchar_t>(L'0' + (magnitude % 10));
				magnitude /= 10;
			}
		}

		if (value < 0)
			*--cursor = L'-';

		out.append(cursor, static_cast<std::size_t>((buffer + 32) - cursor));
	}

	void format_frame(gmt::wstring& out, const StackTraceFrame& frame)
	{
		out.append(L"    at ");

		if (frame.method != nullptr)
			out.append(frame.method->get_full_name());
		else
			out.append(L"<unknown>");

		const std::wstring_view fileName = frame.location.get_filename();
		const std::int32_t line = frame.location.get_line();

		if (!fileName.empty() && line > 0)
		{
			out.append(L" (");
			out.append(fileName);
			out.push_back(L':');
			append_int(out, static_cast<std::int64_t>(line));
			out.push_back(L')');
		}
		else if (line > 0)
		{
			out.append(L" (line ");
			append_int(out, static_cast<std::int64_t>(line));
			out.push_back(L')');
		}

		out.push_back(L'\n');
	}

	void capture_frames(StackTraceStorage& storage, CallStackFrame* startFrame, SymbolTable& table)
	{
		for (CallStackFrame* current = startFrame; current != nullptr; current = current->get_previous())
		{
			MethodSymbol* method = current->get_method();

			if (method == nullptr)
				continue;

			if (is_native_convention(method->get_calling_convention()))
				continue;

			const SyntaxNode* declaration = table.lookup_node(method);
			const TextLocation location = declaration != nullptr
				? declaration->get_location()
				: TextLocation{};

			if (!append_frame(storage, method, location))
				break;
		}
	}

	// ---- Constructors / Destructor -----------------------------------------

	void stack_trace_ctor_default(FuncCallState& state)
	{
		reset_storage(storage_of(state.self()));
	}

	void stack_trace_drop(FuncCallState& state)
	{
		release_storage(storage_of(state.self()));
	}

	// ---- Properties --------------------------------------------------------

	void stack_trace_get_count(FuncCallState& state)
	{
		const StackTraceStorage* storage = storage_of_const(state.self());
		state.set_return_integer(storage != nullptr ? storage->count : 0);
	}

	void stack_trace_get_is_empty(FuncCallState& state)
	{
		const StackTraceStorage* storage = storage_of_const(state.self());
		state.set_return_boolean(storage == nullptr || storage->count == 0);
	}

	void stack_trace_get_inline_capacity(FuncCallState& state)
	{
		state.set_return_integer(static_cast<std::int64_t>(STACK_TRACE_INLINE_CAPACITY));
	}

	// ---- Static methods ----------------------------------------------------

	void stack_trace_capture(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		StructSymbol* traceType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::StackTrace));

		ObjectInstance instance = state.allocate_instance(traceType);
		ScopedPin pin = state.pin(instance);

		StackTraceStorage* storage = storage_of(instance);

		if (storage != nullptr)
		{
			reset_storage(storage);
			capture_frames(*storage, state.get_frame(), table);
		}

		state.set_return(instance);
	}

	// ---- Instance methods --------------------------------------------------

	void stack_trace_get_frame_name(FuncCallState& state)
	{
		const StackTraceStorage* storage = storage_of_const(state.self());
		const std::int64_t index = state.get_integer_argument(1);

		if (storage == nullptr)
		{
			state.throw_index_out_of_range(L"StackTrace frame index out of range.");
			return;
		}

		const StackTraceFrame* frame = frame_at(*storage, index);

		if (frame == nullptr)
		{
			state.throw_index_out_of_range(L"StackTrace frame index out of range.");
			return;
		}

		if (frame->method == nullptr)
		{
			state.set_return_string(L"");
			return;
		}

		state.set_return_string(frame->method->get_full_name());
	}

	void stack_trace_get_frame_file(FuncCallState& state)
	{
		const StackTraceStorage* storage = storage_of_const(state.self());
		const std::int64_t index = state.get_integer_argument(1);

		if (storage == nullptr)
		{
			state.throw_index_out_of_range(L"StackTrace frame index out of range.");
			return;
		}

		const StackTraceFrame* frame = frame_at(*storage, index);

		if (frame == nullptr)
		{
			state.throw_index_out_of_range(L"StackTrace frame index out of range.");
			return;
		}

		state.set_return_string(frame->location.get_filename());
	}

	void stack_trace_get_frame_line(FuncCallState& state)
	{
		const StackTraceStorage* storage = storage_of_const(state.self());
		const std::int64_t index = state.get_integer_argument(1);

		if (storage == nullptr)
		{
			state.throw_index_out_of_range(L"StackTrace frame index out of range.");
			return;
		}

		const StackTraceFrame* frame = frame_at(*storage, index);

		if (frame == nullptr)
		{
			state.throw_index_out_of_range(L"StackTrace frame index out of range.");
			return;
		}

		state.set_return_integer(static_cast<std::int64_t>(frame->location.get_line()));
	}

	void stack_trace_to_string(FuncCallState& state)
	{
		const StackTraceStorage* storage = storage_of_const(state.self());

		if (storage == nullptr || storage->count == 0)
		{
			state.set_return_string(L"");
			return;
		}

		gmt::wstring out;
		out.reserve(static_cast<std::size_t>(storage->count) * 48);

		for (std::int64_t i = 0; i < storage->count; ++i)
		{
			const StackTraceFrame* frame = frame_at(*storage, i);

			if (frame != nullptr)
				format_frame(out, *frame);
		}

		state.set_return_string(out);
	}
}

namespace shard
{
	std::size_t get_stack_trace_storage_size()
	{
		return sizeof(StackTraceStorage);
	}
}

void SymbolTable::resolve_stack_trace()
{
	StructSymbol* printable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IPrintable));

	SymbolBuilder<StructSymbol> builder(*this, L"StackTrace", m_rootNamespace);
	StructSymbol* traceType = builder.get();
	traceType->set_accesibility(ACS_PUBLIC);
	traceType->set_linking(LINK_INSTANCE);

	builder.implements(printable);
	set_standard_type(StandardTypes::StackTrace, traceType);

	// Constructors / destructor
	builder.add_constructor(ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&stack_trace_ctor_default);

	builder.add_destructor(ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&stack_trace_drop);

	// Properties
	builder.add_property(L"count", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&stack_trace_get_count);

	builder.add_property(L"isEmpty", m_boolean, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&stack_trace_get_is_empty);

	builder.add_property(L"inlineCapacity", m_integer, LINK_STATIC, ACS_PUBLIC)
		.add_getter(ACS_PUBLIC)
		.promise_pure_function(true)
		.set_callback(&stack_trace_get_inline_capacity);

	// Static methods
	builder.add_method(L"capture", traceType, LINK_STATIC, ACS_PUBLIC)
		.set_callback(&stack_trace_capture);

	// Instance methods
	builder.add_method(L"get_frame_name", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"index", m_integer, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&stack_trace_get_frame_name);

	builder.add_method(L"get_frame_file", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"index", m_integer, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&stack_trace_get_frame_file);

	builder.add_method(L"get_frame_line", m_integer, LINK_INSTANCE, ACS_PUBLIC)
		.add_parameter(L"index", m_integer, ESC_BORROW)
		.set_instance_escape(ESC_BORROW)
		.set_callback(&stack_trace_get_frame_line);

	builder.add_method(L"to_string", m_string, LINK_INSTANCE, ACS_PUBLIC)
		.set_instance_escape(ESC_BORROW)
		.promise_pure_function(true)
		.set_callback(&stack_trace_to_string);
}
