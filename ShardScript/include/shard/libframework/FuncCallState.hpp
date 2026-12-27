#pragma once
#include <shard/Definitions.hpp>

#include <shard/runtime/CallStackFrame.hpp>
#include <shard/runtime/ObjectHeader.hpp>
#include <shard/runtime/ObjectInstance.hpp>
#include <shard/runtime/VirtualMachine.hpp>

#include <shard/libframework/ArrayView.hpp>
#include <shard/libframework/FieldView.hpp>
#include <shard/libframework/NativeHandlers.hpp>
#include <shard/libframework/ScopedPin.hpp>
#include <shard/libframework/Sink.hpp>

#include <shard/semantic/symbols/ConstructorSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/PropertySymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>

#include <initializer_list>
#include <optional>
#include <string_view>
#include <cstddef>
#include <cstdint>
#include <span>
#include <tuple>

namespace shard
{
	/// <summary>
	/// What a capture-style invocation from native code produced: either a value or the exception
	/// the callee raised, never both.
	/// </summary>
	class SHARD_API InvokeResult
	{
		ObjectInstance m_value;
		ObjectInstance m_exception;

	public:
		// ---- ctors -------------------------------------------------------------

		InvokeResult(ObjectInstance value, ObjectInstance exception);

		// ---- operators ---------------------------------------------------------

		explicit operator bool() const { return (m_exception == nullptr); }

		// ---- methods -----------------------------------------------------------

		bool is_ok() const { return (m_exception == nullptr); }

		ObjectInstance get_value() const;
		ObjectInstance get_exception() const;

		/// <summary>
		/// Takes the produced value as one that outlives the call. The value carries the collector
		/// that counts it, so the claim needs nothing else; a failed result gives an empty holder.
		/// </summary>
		Heaped<ObjectInstance> take_owned() const;
	};

	/// <summary>
	/// Engine-owned storage for one in-place invoke result: a real stack-pinned object header
	/// followed by a small payload. Leaf results only, since the collector never scans this
	/// storage and a shape that carries slots must not be written here.
	/// </summary>
	class SHARD_API InvokeScratch
	{
		alignas(16) mutable std::byte m_storage[OBJECT_HEADER_BYTES + 16] = {};

	public:
		// ---- fields ------------------------------------------------------------

		static constexpr std::size_t PayloadBytes = 16;

		// ---- ctors -------------------------------------------------------------

		InvokeScratch();

		InvokeScratch(const InvokeScratch&) = delete;
		InvokeScratch& operator=(const InvokeScratch&) = delete;

		// ---- methods -----------------------------------------------------------

		/// <summary>
		/// The payload cell. Mutable by design, so a const delegate can still write its result.
		/// </summary>
		std::byte* payload() const
		{
			return m_storage + OBJECT_HEADER_BYTES;
		}
	};

	/// <summary>
	/// Callable RAII wrapper that keeps a delegate's capture box alive for as long as the ref.
	/// </summary>
	class SHARD_API DelegateRef
	{
		VirtualMachine* m_vm = nullptr;
		ObjectInstance m_delegate;
		InvokeScratch m_scratch;

		template<typename T>
		std::optional<T> call_scalar(std::span<const ObjectInstance> args, StructSymbol* expected) const;

	public:
		// ---- ctors -------------------------------------------------------------

		DelegateRef() = default;
		DelegateRef(VirtualMachine& vm, ObjectInstance delegate);
		~DelegateRef();

		DelegateRef(const DelegateRef&) = delete;
		DelegateRef& operator=(const DelegateRef&) = delete;

		DelegateRef(DelegateRef&& other) noexcept;
		DelegateRef& operator=(DelegateRef&& other) noexcept;

		// ---- operators ---------------------------------------------------------

		ObjectInstance operator()(std::span<const ObjectInstance> args) const;
		ObjectInstance operator()(std::initializer_list<ObjectInstance> args = {}) const;

		/// <summary>
		/// Runs the delegate with its result written into caller storage instead of a fresh cell.
		/// Only runtime-owned storage is accepted, and a reference result declines.
		/// </summary>
		ObjectInstance operator()(ObjectInstance destination, std::span<const ObjectInstance> args) const;
		ObjectInstance operator()(ObjectInstance destination, std::initializer_list<ObjectInstance> args = {}) const;

		// ---- methods -----------------------------------------------------------

		bool is_valid() const;
		ObjectInstance get_instance() const;

		/// <summary>
		/// The scalar shortcut for driving a delegate in a loop: the value comes back by value out
		/// of engine scratch, so nothing is allocated and nothing escapes. Nullopt means the body
		/// raised, or the delegate returned another kind.
		/// </summary>
		std::optional<std::int64_t> call_integer(std::span<const ObjectInstance> args) const;
		std::optional<std::int64_t> call_integer(std::initializer_list<ObjectInstance> args = {}) const;
		std::optional<bool> call_boolean(std::span<const ObjectInstance> args) const;
		std::optional<bool> call_boolean(std::initializer_list<ObjectInstance> args = {}) const;
	};

	class SHARD_API FuncCallState
	{
		VirtualMachine& m_vm;
		CallStackFrame* m_frame;
		MethodSymbol* m_method;

		/// <summary>
		/// Engine-owned storage for invocations whose result is a leaf value. Reused between
		/// calls, never handed out as an object, never counted.
		/// </summary>
		InvokeScratch m_invokeScratch;

		std::byte* invoke_scratch_payload() { return m_invokeScratch.payload(); }

		template<typename T>
		std::optional<T> invoke_scalar(MethodSymbol* method, std::span<const ObjectInstance> args, StructSymbol* expected, ObjectInstance& outException);

	public:
		// ---- ctors -------------------------------------------------------------

		FuncCallState(VirtualMachine& vm, CallStackFrame* frame, MethodSymbol* method = nullptr);

		// ---- methods -----------------------------------------------------------

		// ---- frame -------------------------------------------------------------

		VirtualMachine& get_vm() const;
		CallStackFrame* get_frame() const;
		GarbageCollector& get_collector() const;
		SymbolTable& get_symbol_table() const;
		const TypeShape* get_type_shape(StructSymbol* type, std::span<StructSymbol* const> genericArgs = {}) const;
		bool has_exception() const;

		/// <summary>
		/// Pins a native local on the collector for the enclosing C++ scope so a subsequent
		/// allocation cannot reclaim it before it is stored or returned.
		/// </summary>
		[[nodiscard]] ScopedPin pin(ObjectInstance value) const;

		// ---- type arguments ----------------------------------------------------

		std::span<const RuntimeTypeArgument> get_type_arguments() const;
		RuntimeTypeArgument get_type_argument(std::size_t index) const;
		const TypeShape* get_type_argument_shape(std::size_t index) const;

		// ---- arguments ---------------------------------------------------------

		std::size_t get_argument_count() const;
		bool has_argument(std::size_t index) const;
		ObjectInstance self() const;
		ObjectInstance get_argument(std::size_t index) const;
		ObjectInstance as_concrete(ObjectInstance value) const;

		/// <summary>
		/// An argument with the claim its storage actually supports: valid for this call and no
		/// longer, which is what makes it unusable where a longer-lived value is required.
		/// </summary>
		Borrowed<ObjectInstance> borrow_argument(std::size_t index) const;

		/// <summary>
		/// Promotes a value to one that outlives the call, copying it onto the heap when its
		/// storage is the frame. The holder keeps it alive and releases it at scope exit.
		/// </summary>
		Heaped<ObjectInstance> heaped(ObjectInstance value) const;

		/// <summary>
		/// Stores a reference into a slot of the receiver, which is what makes it outlive the
		/// call: the receiver's field is the reference that keeps it. The stored value comes back
		/// as the claim the store just established.
		/// </summary>
		Bounded<ObjectInstance> store_field(std::uint32_t slot, ObjectInstance value) const;
		Bounded<ObjectInstance> store_field(FieldSymbol* field, ObjectInstance value) const;

		/// <summary>
		/// One field of the receiver, for reading and for scalar writes that never needed a
		/// claim: the same instance store_field writes a reference into.
		/// </summary>
		FieldView field(std::uint32_t slot) const;
		FieldView field(FieldSymbol* field) const;

		/// <summary>
		/// An array seen as its length and its elements: a field's array, an argument, or one the
		/// engine just allocated.
		/// </summary>
		ArrayView array(ObjectInstance value) const;

		bool get_boolean_argument(std::size_t index) const;
		bool get_boolean_argument_or(std::size_t index, bool defaultValue) const;
		std::uint8_t get_byte_argument(std::size_t index) const;
		std::int64_t get_integer_argument(std::size_t index) const;
		std::int64_t get_integer_argument_or(std::size_t index, std::int64_t defaultValue) const;
		double get_float_argument(std::size_t index) const;
		std::uintptr_t get_nint_argument(std::size_t index) const;
		wchar_t get_char_argument(std::size_t index) const;
		std::wstring_view get_string_argument(std::size_t index) const;

		/// <summary>
		/// Validates that array is non-null and [offset, offset + count) fits within its length,
		/// raising NullReferenceException or IndexOutOfRangeException on failure.
		/// </summary>
		bool check_slice(ObjectInstance array, std::int64_t offset, std::int64_t count);

		/// <summary>
		/// A nullable argument is either null or a pointer straight at the underlying value.
		/// </summary>
		bool is_nullable_argument(std::size_t index) const;
		bool get_nullable_has_value(std::size_t index) const;
		ObjectInstance get_nullable_argument(std::size_t index) const;

		template<typename... TArgs>
		std::tuple<TArgs...> get_arguments() const;

		// ---- returns -----------------------------------------------------------

		void set_return(ObjectInstance value);
		void set_return_boolean(bool value);
		void set_return_integer(std::int64_t value);
		void set_return_nint(std::uintptr_t value);
		void set_return_float(double value);
		void set_return_char(wchar_t value);
		void set_return_byte(std::uint8_t value);
		void set_return_string(std::wstring_view value);

		/// <summary>
		/// Nullable returns use null or a pointer to the underlying value.
		/// </summary>
		void set_return_empty_nullable();
		void set_return_nullable_boolean(bool hasValue, bool value);
		void set_return_nullable_integer(bool hasValue, std::int64_t value);
		void set_return_nullable_nint(bool hasValue, std::uintptr_t value);
		void set_return_nullable_float(bool hasValue, double value);
		void set_return_nullable_char(bool hasValue, wchar_t value);
		void set_return_nullable_byte(bool hasValue, std::uint8_t value);
		void set_return_nullable_string(bool hasValue, std::wstring_view value);
		void set_return_nullable_reference(bool hasValue, ObjectInstance value);

		ObjectInstance get_return_value() const;

		/// <summary>
		/// The caller-provided slot for this call, or null for an ordinary call.
		/// </summary>
		ObjectInstance get_return_destination() const;

		// ---- faults ------------------------------------------------------------

		/// <summary>
		/// Re-raises the exception on the callback's frame, so unwinding continues in script code
		/// once the native returns.
		/// </summary>
		void propagate(ObjectInstance exception);

		/// <summary>
		/// Propagates the exception from a failed InvokeResult and returns true; returns false
		/// when the invocation succeeded.
		/// </summary>
		bool try_propagate(const InvokeResult& result);

		/// <summary>
		/// Raises an instance of any IThrowable exception struct (standard or library-defined),
		/// initializing its message and stack trace before propagating it on the active frame.
		/// </summary>
		void throw_exception(StructSymbol* exceptionType, std::wstring_view message = L"");
		void throw_exception(StandardTypes exceptionType, std::wstring_view message = L"");

		/// <summary>
		/// Raises a RuntimeException with the given message. The engine builds the instance, roots
		/// it before allocating the message string, and hands it to the same propagate path, so a
		/// callback only has to say what went wrong.
		/// </summary>
		void throw_runtime(std::wstring_view message);

		/// <summary>
		/// Convenience helpers for throwing core standard exception types directly.
		/// </summary>
		void throw_null_reference(std::wstring_view message = L"");
		void throw_index_out_of_range(std::wstring_view message = L"");
		void throw_divide_by_zero(std::wstring_view message = L"");
		void throw_overflow(std::wstring_view message = L"");
		void throw_invalid_cast(std::wstring_view message = L"");
		void throw_invalid_operation(std::wstring_view message = L"");
		void throw_argument(std::wstring_view message = L"");
		void throw_argument_null(std::wstring_view message = L"");
		void throw_argument_out_of_range(std::wstring_view message = L"");
		void throw_not_supported(std::wstring_view message = L"");
		void throw_object_disposed(std::wstring_view message = L"");
		void throw_format(std::wstring_view message = L"");

		// ---- allocation --------------------------------------------------------

		/// <summary>
		/// Allocates straight off the collector: the array type and both shapes resolve here.
		/// </summary>
		ObjectInstance allocate_instance(StructSymbol* type, std::span<StructSymbol* const> genericArgs = {});
		ObjectInstance allocate_array(StructSymbol* elementType, std::int64_t length);
		ObjectInstance allocate_byte_array(std::int64_t length);
		ObjectInstance create_string(std::wstring_view value);

		ObjectInstance box_boolean(bool value);
		ObjectInstance box_byte(std::uint8_t value);
		ObjectInstance box_integer(std::int64_t value);
		ObjectInstance box_float(double value);

		// ---- invocation --------------------------------------------------------

		InvokeResult try_invoke_method(MethodSymbol* method, std::span<const ObjectInstance> args);
		InvokeResult try_invoke_method(MethodSymbol* method, std::span<const ObjectInstance> args, std::span<const RuntimeTypeArgument> typeArgs);
		InvokeResult try_invoke_method(MethodSymbol* method, std::initializer_list<ObjectInstance> args);
		InvokeResult try_invoke_method(MethodSymbol* method, std::initializer_list<ObjectInstance> args, std::initializer_list<RuntimeTypeArgument> typeArgs);

		/// <summary>
		/// Calls another native handler with a synthesized argument list. The handler reads those
		/// arguments as its own frame's slots, and a raise lands on this frame's interruption, so
		/// the caller checks it the way it checks a nested managed call.
		/// </summary>
		ObjectInstance invoke_native(FuncHandler handler, std::span<const ObjectInstance> args);
		ObjectInstance invoke_native(FuncHandler handler, std::initializer_list<ObjectInstance> args);

		/// <summary>
		/// Writes the result into runtime-owned storage instead of a fresh heap cell; the caller
		/// must not keep the value when that storage belongs to someone else.
		/// </summary>
		InvokeResult try_invoke_into(MethodSymbol* method, std::span<const ObjectInstance> args, ObjectInstance destination);

		/// <summary>
		/// The scalar shortcut for driving a managed value-returning method in a loop: the value is
		/// read out of engine-owned scratch and returned by value, so nothing is allocated and
		/// nothing addressable escapes. Nullopt means the call raised (outException is set) or the
		/// method did not return that kind of scalar.
		/// </summary>
		std::optional<std::int64_t> try_invoke_integer(MethodSymbol* method, std::span<const ObjectInstance> args, ObjectInstance& outException);
		std::optional<std::int64_t> try_invoke_integer(MethodSymbol* method, std::initializer_list<ObjectInstance> args, ObjectInstance& outException);
		std::optional<bool> try_invoke_boolean(MethodSymbol* method, std::span<const ObjectInstance> args, ObjectInstance& outException);
		std::optional<bool> try_invoke_boolean(MethodSymbol* method, std::initializer_list<ObjectInstance> args, ObjectInstance& outException);

		InvokeResult new_object(StructSymbol* type);
		InvokeResult new_object(StructSymbol* type, ConstructorSymbol* ctor, std::span<const ObjectInstance> args);
		InvokeResult new_object(StructSymbol* type, ConstructorSymbol* ctor, std::initializer_list<ObjectInstance> args);

		/// <summary>
		/// Builds an object in storage the caller owns instead of on the heap: the call's return
		/// slot, an alloca, or a buffer of its own. The destination must have room for the type
		/// and be aligned for it, which a frame slot and an alloca are and a plain byte array is
		/// not.
		///
		/// The object is pinned for the construction, so a constructor that allocates cannot
		/// collect what it has already built. Only the return slot is scanned as a root, so a
		/// destination that is anything else may not hold references: nothing would keep them
		/// reachable once this call returns.
		///
		/// A null value means the constructor raised, and the raise is on the frame already.
		/// </summary>
		Borrowed<ObjectInstance> new_object_into(std::byte* destination, std::size_t bytes, StructSymbol* type, ConstructorSymbol* ctor, std::span<const ObjectInstance> args);
		Borrowed<ObjectInstance> new_object_into(std::byte* destination, std::size_t bytes, StructSymbol* type, ConstructorSymbol* ctor, std::initializer_list<ObjectInstance> args);

		InvokeResult get_property(ObjectInstance obj, PropertySymbol* property);
		InvokeResult set_property(ObjectInstance obj, PropertySymbol* property, ObjectInstance value);

		DelegateRef wrap_delegate(ObjectInstance delegate);

		// ---- async -------------------------------------------------------------

		/// <summary>
		/// The async surface native libraries drive work through: launch managed async work, poll
		/// it, block on it, or settle an externally created Task.
		/// </summary>
		ObjectInstance launch_async(MethodSymbol* method, std::span<const ObjectInstance> args);
		ObjectInstance launch_async(MethodSymbol* method, std::span<const ObjectInstance> args, std::span<const RuntimeTypeArgument> typeArgs);
		ObjectInstance launch_async(MethodSymbol* method, std::initializer_list<ObjectInstance> args);
		ObjectInstance launch_async(MethodSymbol* method, std::initializer_list<ObjectInstance> args, std::initializer_list<RuntimeTypeArgument> typeArgs);
		ObjectInstance await(ObjectInstance task);
		bool is_task_completed(ObjectInstance task);
		void complete(ObjectInstance task, ObjectInstance result);
		void complete(ObjectInstance task);
		void fail(ObjectInstance task, ObjectInstance exception);
	};
}

#include <shard/libframework/FuncCallState.impl.hpp>
