#pragma once
#include <shard/Definitions.hpp>

#include <shard/libframework/FieldView.hpp>
#include <shard/libframework/NativeHandlers.hpp>
#include <shard/libframework/ScopedPin.hpp>
#include <shard/runtime/ObjectInstance.hpp>
#include <shard/semantic/StandardTypes.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace shard
{
	class VirtualMachine;
	class CallStackFrame;
	class FieldSymbol;
	class GarbageCollector;
	class MethodSymbol;
	class StructSymbol;
	class SymbolTable;
	class TypeShape;

	class SHARD_API AsyncToken
	{
		VirtualMachine* m_vm = nullptr;
		ObjectInstance m_taskState;

		void reset();

	public:
		AsyncToken() = default;
		AsyncToken(VirtualMachine& vm, ObjectInstance taskState);
		~AsyncToken();

		AsyncToken(const AsyncToken&) = delete;
		AsyncToken& operator=(const AsyncToken&) = delete;
		AsyncToken(AsyncToken&& other) noexcept;
		AsyncToken& operator=(AsyncToken&& other) noexcept;

		bool is_valid() const;
		ObjectInstance get_task_state() const;

		void complete();
		void complete(std::int64_t value);
		void complete(bool value);
		void complete(std::wstring_view value);
		void complete(ObjectInstance value);
		void fail(std::wstring_view errorMessage);
		void fail(ObjectInstance exception);
		void fail(StructSymbol* exceptionType, std::wstring_view errorMessage = L"");
		void fail(StandardTypes exceptionType, std::wstring_view errorMessage = L"");
	};

	class SHARD_API AsyncFuncCallState
	{
		VirtualMachine& m_vm;
		CallStackFrame* m_frame;
		MethodSymbol* m_method;
		ObjectInstance m_taskState;
		bool m_finished = false;

	public:
		AsyncFuncCallState(VirtualMachine& vm, CallStackFrame* frame, MethodSymbol* method, ObjectInstance taskState);

		VirtualMachine& get_vm() const;
		CallStackFrame* get_frame() const;
		GarbageCollector& get_collector() const;
		SymbolTable& get_symbol_table() const;
		const TypeShape* get_type_shape(StructSymbol* type, std::span<StructSymbol* const> genericArgs = {}) const;
		MethodSymbol* get_method() const;
		ObjectInstance get_task_state() const;
		bool is_finished() const;

		[[nodiscard]] ScopedPin pin(ObjectInstance value) const
		{
			return ScopedPin(get_collector(), value);
		}

		std::size_t get_argument_count() const;
		bool has_argument(std::size_t index) const;
		ObjectInstance self() const;
		FieldView field(std::uint32_t slot) const;
		FieldView field(FieldSymbol* field) const;
		ObjectInstance get_argument(std::size_t index) const;
		ObjectInstance as_concrete(ObjectInstance value) const;
		bool get_boolean_argument(std::size_t index) const;
		bool get_boolean_argument_or(std::size_t index, bool defaultValue) const;
		std::uint8_t get_byte_argument(std::size_t index) const;
		std::int64_t get_integer_argument(std::size_t index) const;
		std::int64_t get_integer_argument_or(std::size_t index, std::int64_t defaultValue) const;
		double get_float_argument(std::size_t index) const;
		std::uintptr_t get_nint_argument(std::size_t index) const;
		wchar_t get_char_argument(std::size_t index) const;
		std::wstring_view get_string_argument(std::size_t index) const;

		ObjectInstance allocate_instance(StructSymbol* type, std::span<StructSymbol* const> genericArgs = {});
		ObjectInstance allocate_array(StructSymbol* elementType, std::int64_t length);
		ObjectInstance allocate_byte_array(std::int64_t length);
		ObjectInstance create_string(std::wstring_view value);

		void complete();
		void complete(std::int64_t value);
		void complete(bool value);
		void complete(std::wstring_view value);
		void complete(ObjectInstance value);
		void complete_sync(FuncHandler handler);
		void fail(std::wstring_view errorMessage);
		void fail(ObjectInstance exception);
		void fail(StructSymbol* exceptionType, std::wstring_view errorMessage = L"");
		void fail(StandardTypes exceptionType, std::wstring_view errorMessage = L"");

		[[nodiscard]] AsyncToken defer();
	};
}
