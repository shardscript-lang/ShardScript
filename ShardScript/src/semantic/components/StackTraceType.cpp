#include <shard/semantic/SymbolTable.hpp>
#include <shard/semantic/SymbolBuilder.hpp>

#include <shard/semantic/symbols/AccessorSymbol.hpp>
#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/DestructorSymbol.hpp>
#include <shard/semantic/symbols/FieldSymbol.hpp>
#include <shard/semantic/symbols/GenericTypeSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/NullableTypeSymbol.hpp>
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

	struct StackFrameSymbols
	{
		StructSymbol* frameType = nullptr;
		FieldSymbol* nameField = nullptr;
		FieldSymbol* fileField = nullptr;
		FieldSymbol* lineField = nullptr;
		FieldSymbol* offsetField = nullptr;
		FieldSymbol* lengthField = nullptr;
	};

	struct StackTraceEnumSymbols
	{
		StructSymbol* enumType = nullptr;
		FieldSymbol* traceField = nullptr;
		FieldSymbol* indexField = nullptr;
		FieldSymbol* currentField = nullptr;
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

	FieldSymbol* find_field(StructSymbol* owner, std::wstring_view name)
	{
		if (owner == nullptr)
			return nullptr;

		for (FieldSymbol* field : owner->fields)
		{
			if (field != nullptr && field->get_name() == name)
				return field;
		}

		return nullptr;
	}

	StackFrameSymbols resolve_frame_symbols(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();

		StackFrameSymbols sym;
		sym.frameType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::StackFrame));
		sym.nameField = find_field(sym.frameType, L"_name");
		sym.fileField = find_field(sym.frameType, L"_file");
		sym.lineField = find_field(sym.frameType, L"_line");
		sym.offsetField = find_field(sym.frameType, L"_offset");
		sym.lengthField = find_field(sym.frameType, L"_length");
		return sym;
	}

	StackTraceEnumSymbols resolve_enum_symbols(FuncCallState& state)
	{
		SymbolTable& table = state.get_vm().get_model().get_table();
		NamespaceSymbol* root = table.get_root_namespace();
		StructSymbol* enumType = nullptr;

		for (SyntaxSymbol* member : root->members)
		{
			if (member != nullptr && member->get_name() == L"StackTraceEnumerator")
			{
				enumType = static_cast<StructSymbol*>(member);
				break;
			}
		}

		StackTraceEnumSymbols sym;
		sym.enumType = enumType;
		sym.traceField = find_field(enumType, L"_trace");
		sym.indexField = find_field(enumType, L"_index");
		sym.currentField = find_field(enumType, L"_current");
		return sym;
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

	void format_frame_parts(gmt::wstring& out, std::wstring_view name, std::wstring_view fileName, std::int32_t line)
	{
		out.append(L"at ");

		if (!name.empty())
			out.append(name);
		else
			out.append(L"<unknown>");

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
	}

	void format_frame(gmt::wstring& out, const StackTraceFrame& frame)
	{
		out.append(L"    ");
		const gmt::wstring fullName = frame.method != nullptr ? frame.method->get_full_name() : gmt::wstring();
		format_frame_parts(out, fullName, frame.location.get_filename(), frame.location.get_line());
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

	ObjectInstance create_stack_frame(FuncCallState& state, const StackTraceFrame& frame)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		ObjectInstance instance = state.allocate_instance(sym.frameType);
		ScopedPin pin = state.pin(instance);

		const gmt::wstring fullName = frame.method != nullptr ? frame.method->get_full_name() : gmt::wstring();
		ObjectInstance nameStr = state.create_string(fullName);
		instance.set_field(sym.nameField, nameStr);

		ObjectInstance fileStr = state.create_string(frame.location.get_filename());
		instance.set_field(sym.fileField, fileStr);

		instance.get_field(sym.lineField).write_integer(static_cast<std::int64_t>(frame.location.get_line()));
		instance.get_field(sym.offsetField).write_integer(static_cast<std::int64_t>(frame.location.get_offset()));
		instance.get_field(sym.lengthField).write_integer(static_cast<std::int64_t>(frame.location.get_length()));

		return instance;
	}

	std::wstring_view read_string_field(ObjectInstance instance, FieldSymbol* field)
	{
		if (instance.is_null() || field == nullptr)
			return {};

		ObjectInstance strObj = FieldView(instance, field).read();

		if (strObj.is_null())
			return {};

		return strObj.as_string();
	}

	// ---- StackFrame callbacks ----------------------------------------------

	void stack_frame_ctor_default(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		ObjectInstance self = state.self();
		ScopedPin pin = state.pin(self);

		ObjectInstance emptyName = state.create_string(L"");
		self.set_field(sym.nameField, emptyName);

		ObjectInstance emptyFile = state.create_string(L"");
		self.set_field(sym.fileField, emptyFile);

		self.get_field(sym.lineField).write_integer(0);
		self.get_field(sym.offsetField).write_integer(0);
		self.get_field(sym.lengthField).write_integer(0);
	}

	void stack_frame_ctor_full(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		ObjectInstance self = state.self();
		ScopedPin pin = state.pin(self);

		ObjectInstance nameArg = state.get_argument(1);
		ObjectInstance nameStr = nameArg.is_null() ? state.create_string(L"") : nameArg;
		self.set_field(sym.nameField, nameStr);

		ObjectInstance fileArg = state.get_argument(2);
		ObjectInstance fileStr = fileArg.is_null() ? state.create_string(L"") : fileArg;
		self.set_field(sym.fileField, fileStr);

		self.get_field(sym.lineField).write_integer(state.get_integer_argument(3));
		self.get_field(sym.offsetField).write_integer(state.get_integer_argument(4));
		self.get_field(sym.lengthField).write_integer(state.get_integer_argument(5));
	}

	void stack_frame_get_name(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		ObjectInstance strObj = FieldView(state.self(), sym.nameField).read();
		state.set_return(strObj.is_null() ? state.create_string(L"") : strObj);
	}

	void stack_frame_get_file(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		ObjectInstance strObj = FieldView(state.self(), sym.fileField).read();
		state.set_return(strObj.is_null() ? state.create_string(L"") : strObj);
	}

	void stack_frame_get_line(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		state.set_return_integer(state.self().get_field(sym.lineField).as_integer());
	}

	void stack_frame_get_offset(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		state.set_return_integer(state.self().get_field(sym.offsetField).as_integer());
	}

	void stack_frame_get_length(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		state.set_return_integer(state.self().get_field(sym.lengthField).as_integer());
	}

	void stack_frame_to_string(FuncCallState& state)
	{
		const StackFrameSymbols sym = resolve_frame_symbols(state);
		ObjectInstance self = state.self();
		const std::wstring_view name = read_string_field(self, sym.nameField);
		const std::wstring_view file = read_string_field(self, sym.fileField);
		const std::int32_t line = static_cast<std::int32_t>(self.get_field(sym.lineField).as_integer());

		gmt::wstring out;
		format_frame_parts(out, name, file, line);
		state.set_return_string(out);
	}

	// ---- StackTraceEnumerator callbacks ------------------------------------

	void stack_trace_enum_move_next(FuncCallState& state)
	{
		const StackTraceEnumSymbols sym = resolve_enum_symbols(state);
		ObjectInstance self = state.self();
		ScopedPin selfPin = state.pin(self);

		ObjectInstance traceObj = FieldView(self, sym.traceField).read();
		const StackTraceStorage* storage = storage_of_const(traceObj);

		if (storage == nullptr)
		{
			self.set_field(sym.currentField, ObjectInstance::null());
			state.set_return_boolean(false);
			return;
		}

		const std::int64_t nextIndex = self.get_field(sym.indexField).as_integer() + 1;
		self.get_field(sym.indexField).write_integer(nextIndex);

		const StackTraceFrame* frame = frame_at(*storage, nextIndex);

		if (frame == nullptr)
		{
			self.set_field(sym.currentField, ObjectInstance::null());
			state.set_return_boolean(false);
			return;
		}

		ObjectInstance frameObj = create_stack_frame(state, *frame);
		self.set_field(sym.currentField, frameObj);
		state.set_return_boolean(true);
	}

	void stack_trace_enum_get_current(FuncCallState& state)
	{
		const StackTraceEnumSymbols sym = resolve_enum_symbols(state);
		ObjectInstance current = FieldView(state.self(), sym.currentField).read();

		if (current.is_null())
		{
			state.throw_invalid_operation(L"StackTraceEnumerator has no current frame.");
			return;
		}

		state.set_return(current);
	}

	// ---- StackTrace constructors / destructor ------------------------------

	void stack_trace_ctor_default(FuncCallState& state)
	{
		reset_storage(storage_of(state.self()));
	}

	void stack_trace_drop(FuncCallState& state)
	{
		release_storage(storage_of(state.self()));
	}

	// ---- StackTrace properties ---------------------------------------------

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

	// ---- StackTrace static methods -----------------------------------------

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

	// ---- StackTrace instance methods ---------------------------------------

	void stack_trace_get_enumerator(FuncCallState& state)
	{
		const StackTraceEnumSymbols sym = resolve_enum_symbols(state);
		ObjectInstance self = state.self();
		ScopedPin selfPin = state.pin(self);

		ObjectInstance enumerator = state.allocate_instance(sym.enumType);
		ScopedPin enumPin = state.pin(enumerator);

		enumerator.set_field(sym.traceField, self);
		enumerator.get_field(sym.indexField).write_integer(-1);
		enumerator.set_field(sym.currentField, ObjectInstance::null());

		state.set_return(enumerator);
	}

	void stack_trace_get_frame(FuncCallState& state)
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

		state.set_return(create_stack_frame(state, *frame));
	}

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

	ObjectInstance capture_stack_trace(VirtualMachine& vm, CallStackFrame* startFrame)
	{
		SemanticModel& model = vm.get_model();
		SymbolTable& table = model.get_table();
		StructSymbol* traceType = static_cast<StructSymbol*>(table.get_standard_type(StandardTypes::StackTrace));
		const TypeShape* shape = vm.get_pragmatic().find_or_create_type_shape(model, traceType);

		ObjectInstance instance = vm.get_collector().allocate_instance(shape);
		StackTraceStorage* storage = storage_of(instance);

		if (storage != nullptr)
		{
			reset_storage(storage);
			capture_frames(*storage, startFrame, table);
		}

		return instance;
	}
}

void SymbolTable::resolve_stack_trace()
{
	StructSymbol* printable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IPrintable));
	StructSymbol* enumerable = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IEnumerable));
	StructSymbol* enumerator = static_cast<StructSymbol*>(get_standard_type(StandardTypes::IEnumerator));

	// ---- StackFrame : IPrintable -------------------------------------------
	StructSymbol* frameType = nullptr;
	{
		SymbolBuilder<StructSymbol> builder(*this, L"StackFrame", m_rootNamespace);
		frameType = builder.get();
		frameType->set_accesibility(ACS_PUBLIC);
		frameType->set_linking(LINK_INSTANCE);

		builder.implements(printable);
		set_standard_type(StandardTypes::StackFrame, frameType);

		builder.add_field(L"_name", m_string, LINK_INSTANCE, ACS_PRIVATE);
		builder.add_field(L"_file", m_string, LINK_INSTANCE, ACS_PRIVATE);
		builder.add_field(L"_line", m_integer, LINK_INSTANCE, ACS_PRIVATE);
		builder.add_field(L"_offset", m_integer, LINK_INSTANCE, ACS_PRIVATE);
		builder.add_field(L"_length", m_integer, LINK_INSTANCE, ACS_PRIVATE);

		builder.add_constructor(ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&stack_frame_ctor_default);

		builder.add_constructor(ACS_PUBLIC)
			.add_parameter(L"name", m_string, ESC_BOUNDED)
			.add_parameter(L"file", m_string, ESC_BOUNDED)
			.add_parameter(L"line", m_integer, ESC_BORROW)
			.add_parameter(L"offset", m_integer, ESC_BORROW)
			.add_parameter(L"length", m_integer, ESC_BORROW)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&stack_frame_ctor_full);

		builder.add_property(L"name", m_string, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.promise_pure_function(true)
			.set_callback(&stack_frame_get_name);

		builder.add_property(L"file", m_string, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.promise_pure_function(true)
			.set_callback(&stack_frame_get_file);

		builder.add_property(L"line", m_integer, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.promise_pure_function(true)
			.set_callback(&stack_frame_get_line);

		builder.add_property(L"offset", m_integer, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.promise_pure_function(true)
			.set_callback(&stack_frame_get_offset);

		builder.add_property(L"length", m_integer, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.promise_pure_function(true)
			.set_callback(&stack_frame_get_length);

		builder.add_method(L"to_string", m_string, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.promise_pure_function(true)
			.set_callback(&stack_frame_to_string);
	}

	std::array<StructSymbol*, 1> frameArgs = { frameType };
	GenericTypeSymbol* iEnumerableFrame = find_or_create_generic_type(enumerable, frameArgs);
	GenericTypeSymbol* iEnumeratorFrame = find_or_create_generic_type(enumerator, frameArgs);
	NullableTypeSymbol* nullableFrame = find_or_create_nullable_type(frameType);

	// ---- StackTrace : IPrintable, IEnumerable<StackFrame> ------------------
	StructSymbol* traceType = static_cast<StructSymbol*>(get_standard_type(StandardTypes::StackTrace));
	{
		SymbolBuilder<StructSymbol> builder(*this, traceType);

		builder.implements(printable);
		builder.implements(iEnumerableFrame);

		builder.add_constructor(ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&stack_trace_ctor_default);

		builder.add_destructor(ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&stack_trace_drop);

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

		builder.add_method(L"capture", traceType, LINK_STATIC, ACS_PUBLIC)
			.set_callback(&stack_trace_capture);

		builder.add_method(L"get_enumerator", iEnumeratorFrame, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_GLOBAL)
			.set_callback(&stack_trace_get_enumerator);

		builder.add_method(L"get_frame", frameType, LINK_INSTANCE, ACS_PUBLIC)
			.add_parameter(L"index", m_integer, ESC_BORROW)
			.set_instance_escape(ESC_BORROW)
			.set_callback(&stack_trace_get_frame);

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

	// ---- StackTraceEnumerator : IEnumerator<StackFrame> --------------------
	{
		NullableTypeSymbol* nullableTrace = find_or_create_nullable_type(traceType);

		SymbolBuilder<StructSymbol> builder(*this, L"StackTraceEnumerator", m_rootNamespace);
		StructSymbol* enumType = builder.get();
		enumType->set_accesibility(ACS_PUBLIC);
		enumType->set_linking(LINK_INSTANCE);

		builder.implements(iEnumeratorFrame);

		builder.add_field(L"_trace", nullableTrace, LINK_INSTANCE, ACS_PRIVATE);
		builder.add_field(L"_index", m_integer, LINK_INSTANCE, ACS_PRIVATE);
		builder.add_field(L"_current", nullableFrame, LINK_INSTANCE, ACS_PRIVATE);

		builder.add_method(L"move_next", m_boolean, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.set_mutates_instance(true)
			.set_callback(&stack_trace_enum_move_next);

		builder.add_property(L"current", frameType, LINK_INSTANCE, ACS_PUBLIC)
			.set_instance_escape(ESC_BORROW)
			.add_getter(ACS_PUBLIC)
			.set_callback(&stack_trace_enum_get_current);
	}
}
