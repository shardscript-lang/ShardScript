#include <shard/runtime/VirtualMachine.hpp>

#include <shard/compilation/ByteCodeDecoder.hpp>
#include <shard/compilation/OperationCode.hpp>
#include <shard/compilation/VirtualProgramImage.hpp>

#include <shard/pragmatic/TypeShape.hpp>
#include <shard/semantic/symbols/DelegateTypeSymbol.hpp>
#include <shard/semantic/symbols/MethodSymbol.hpp>
#include <shard/semantic/symbols/StructSymbol.hpp>
#include <shard/semantic/symbols/TypeParameterSymbol.hpp>

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <type_traits>

using namespace shard;

#if defined(__clang__) && __has_attribute(preserve_none)

namespace
{
	enum class IntMathStatus : std::uint8_t
	{
		Ok,
		Overflow,
		DivideByZero
	};

	struct IntAdd
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			return __builtin_add_overflow(left, right, &out) ? IntMathStatus::Overflow : IntMathStatus::Ok;
		}
	};

	struct IntSub
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			return __builtin_sub_overflow(left, right, &out) ? IntMathStatus::Overflow : IntMathStatus::Ok;
		}
	};

	struct IntMul
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			return __builtin_mul_overflow(left, right, &out) ? IntMathStatus::Overflow : IntMathStatus::Ok;
		}
	};

	struct IntDiv
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			if (right == 0) [[unlikely]]
				return IntMathStatus::DivideByZero;

			if ((left == (std::numeric_limits<std::int64_t>::min)()) && (right == -1)) [[unlikely]]
				return IntMathStatus::Overflow;

			out = left / right;
			return IntMathStatus::Ok;
		}
	};

	struct IntMod
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			if (right == 0) [[unlikely]]
				return IntMathStatus::DivideByZero;

			if ((left == (std::numeric_limits<std::int64_t>::min)()) && (right == -1)) [[unlikely]]
				return IntMathStatus::Overflow;

			out = left % right;
			return IntMathStatus::Ok;
		}
	};

	struct IntShl
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			if (static_cast<std::uint64_t>(right) >= 64) [[unlikely]]
				return IntMathStatus::Overflow;

			const std::int64_t minimum = (std::numeric_limits<std::int64_t>::min)() >> right;
			const std::int64_t maximum = (std::numeric_limits<std::int64_t>::max)() >> right;
			if ((left < minimum) || (left > maximum)) [[unlikely]]
				return IntMathStatus::Overflow;

			out = std::bit_cast<std::int64_t>(static_cast<std::uint64_t>(left) << right);
			return IntMathStatus::Ok;
		}
	};

	struct IntShr
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			if (static_cast<std::uint64_t>(right) >= 64) [[unlikely]]
				return IntMathStatus::Overflow;

			out = left >> right;
			return IntMathStatus::Ok;
		}
	};

	struct IntOr
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			out = left | right;
			return IntMathStatus::Ok;
		}
	};

	struct IntAnd
	{
		static SHARD_FORCE_INLINE IntMathStatus apply(std::int64_t left, std::int64_t right, std::int64_t& out)
		{
			out = left & right;
			return IntMathStatus::Ok;
		}
	};
	struct FloatAdd
	{
		static constexpr bool supported = true;
		static SHARD_FORCE_INLINE double apply(double left, double right) { return left + right; }
	};

	struct FloatSub
	{
		static constexpr bool supported = true;
		static SHARD_FORCE_INLINE double apply(double left, double right) { return left - right; }
	};

	struct FloatMul
	{
		static constexpr bool supported = true;
		static SHARD_FORCE_INLINE double apply(double left, double right) { return left * right; }
	};

	struct FloatDiv
	{
		static constexpr bool supported = true;
		static SHARD_FORCE_INLINE double apply(double left, double right) { return left / right; }
	};

	struct NoFloatOp
	{
		static constexpr bool supported = false;
	};
}

struct VirtualMachine::Dispatch
{
	struct Context
	{
		const std::byte* codeData;
		std::size_t baseOffset;
		std::size_t codeSpan;
		const gmt::vector<std::byte>* textSection;
	};

	static constexpr std::size_t OpCodeCount = static_cast<std::size_t>(OpCode::JUMP_FALSE_LESS_OR_EQUAL) + 1;

	using OpHandler = void (__attribute__((preserve_none)) *)(
		VirtualMachine* vm,
		CallStackFrame* frame,
		const std::byte* ip,
		const std::byte* codeEnd,
		const TypeShape* intShape,
		const TypeShape* boolShape,
		std::size_t evalStride,
		const Context* ctx);

	static_assert(std::is_trivially_destructible_v<ByteCodeDecoder>);
	static_assert(std::is_trivially_destructible_v<ObjectInstance>);

	static const std::array<OpHandler, OpCodeCount> Table;

	static constexpr std::size_t idx(OpCode op) noexcept
	{
		return static_cast<std::size_t>(op);
	}

	template <typename T>
	static SHARD_FORCE_INLINE T read_operand(const std::byte*& ip, const std::byte* codeEnd)
	{
		if (static_cast<std::size_t>(codeEnd - ip) < sizeof(T)) [[unlikely]]
			ByteCodeDecoder::throw_read_out_of_bounds();

		T value{};
		std::memcpy(&value, ip, sizeof(T));
		ip += sizeof(T);
		return value;
	}

	static SHARD_FORCE_INLINE bool pop_inline_bool(CallStackFrame* frame, const TypeShape* boolShape, std::size_t evalStride)
	{
		std::byte* const top = frame->m_evalTop;
		if (top > frame->m_evalRegion) [[likely]]
		{
			std::byte* const topEntry = top - evalStride;
			const auto* const topHeader = reinterpret_cast<const ObjectHeader*>(topEntry);
			if ((topHeader->shape == boolShape) & (topHeader->control == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				bool condition;
				std::memcpy(&condition, topEntry + CallStackFrame::EntryHeaderSize, sizeof(bool));
				frame->m_evalTop = topEntry;
				return condition;
			}
		}

		return frame->pop_entry().as_boolean();
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_done(
		VirtualMachine*, CallStackFrame*, const std::byte*, const std::byte*,
		const TypeShape*, const TypeShape*, std::size_t, const Context*)
	{
	}

	static SHARD_FORCE_INLINE OpHandler fetch_next(VirtualMachine* vm, const std::byte*& ip, const std::byte* codeEnd)
	{
		if (static_cast<std::size_t>(codeEnd - ip) < sizeof(std::uint16_t)) [[unlikely]]
		{
			if (ip >= codeEnd)
				return &op_done;

			ByteCodeDecoder::throw_read_out_of_bounds();
		}

		std::uint16_t rawOp;
		std::memcpy(&rawOp, ip, sizeof(std::uint16_t));
		ip += sizeof(std::uint16_t);

		if (rawOp >= OpCodeCount) [[unlikely]]
			vm->handle_invalid_opcode(rawOp);

		return Table[rawOp];
	}

	[[clang::preserve_none, clang::no_stack_protector]] static SHARD_NOINLINE void handle_interruption(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		if (frame->get_interruption() == InterruptionReason::ExceptionRaised)
		{
			ByteCodeDecoder decoder(*ctx->textSection, ctx->baseOffset);
			decoder.m_ip = ip;
			if (vm->handle_exception_in_frame(frame, decoder))
			{
				ip = decoder.m_ip;
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}
	}

	static SHARD_FORCE_INLINE OpHandler fetch_after_check(VirtualMachine* vm, CallStackFrame* frame, const std::byte*& ip, const std::byte* codeEnd)
	{
		if (frame->get_interruption() != InterruptionReason::None) [[unlikely]]
			return &handle_interruption;

		return fetch_next(vm, ip, codeEnd);
	}

	// ---- basic & constants -------------------------------------------------

	[[clang::preserve_none, clang::no_stack_protector]] static void op_invalid(
		VirtualMachine* vm, CallStackFrame*, const std::byte*, const std::byte*,
		const TypeShape*, const TypeShape*, std::size_t, const Context*)
	{
		vm->handle_invalid_opcode(0);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_nop(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_halt(
		VirtualMachine*, CallStackFrame* frame, const std::byte*, const std::byte*,
		const TypeShape*, const TypeShape*, std::size_t, const Context*)
	{
		frame->set_interruption(InterruptionReason::ValueReturned);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_pop(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		frame->discard_entry();
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_dup(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		VirtualMachine::push_instance(frame, frame->peek_entry());
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_null(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* pointer = nullptr;
		frame->push_entry(nullptr, true, &pointer, sizeof(std::byte*));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_int8(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const shard_byte_t raw = read_operand<shard_byte_t>(ip, codeEnd);
		const shard_int_t value = static_cast<std::int8_t>(raw);
		frame->push_entry(intShape, false, &value, sizeof(shard_int_t));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <typename T, const TypeShape* PrimitiveShapes::* ShapeMember>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_const(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const T value = read_operand<T>(ip, codeEnd);
		frame->push_entry(vm->m_primitiveShapes.*ShapeMember, false, &value, sizeof(T));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_string(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint32_t literalIndex = read_operand<std::uint32_t>(ip, codeEnd);
		if ((literalIndex < vm->m_stringLiteralCache.size()) && (vm->m_stringLiteralCache[literalIndex].get_memory() != nullptr)) [[likely]]
		{
			std::byte* pointer = vm->m_stringLiteralCache[literalIndex].get_memory();
			frame->push_entry(vm->m_primitiveShapes.string, true, &pointer, sizeof(std::byte*));
			[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		vm->handle_load_string_slow(frame, literalIndex);
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- locals & arguments ------------------------------------------------

	template <bool IsArg>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_store_slot(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint16_t slot = read_operand<std::uint16_t>(ip, codeEnd);
		frame->pop_to_local(slot);
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <bool IsArg>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_slot(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint16_t slot = read_operand<std::uint16_t>(ip, codeEnd);
		frame->push_local(slot);
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_slot_addr(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint16_t slot = read_operand<std::uint16_t>(ip, codeEnd);
		VirtualMachine::push_instance(frame, frame->get_local_address(slot));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- control flow ------------------------------------------------------

	[[clang::preserve_none, clang::no_stack_protector]] static void op_jump(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t target = read_operand<std::size_t>(ip, codeEnd);
		if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
			ByteCodeDecoder::throw_seek_out_of_bounds();

		ip = ctx->codeData + target;
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <bool JumpOnTrue>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_jump_cond(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t target = read_operand<std::size_t>(ip, codeEnd);
		const bool condition = pop_inline_bool(frame, boolShape, evalStride);

		if (condition == JumpOnTrue)
		{
			if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
				ByteCodeDecoder::throw_seek_out_of_bounds();

			ip = ctx->codeData + target;
		}

		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_jump_null(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t target = read_operand<std::size_t>(ip, codeEnd);
		if (frame->pop_entry() == nullptr)
		{
			if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
				ByteCodeDecoder::throw_seek_out_of_bounds();

			ip = ctx->codeData + target;
		}

		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_jump_table(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint32_t count = read_operand<std::uint32_t>(ip, codeEnd);
		const std::byte* const tablePtr = ip;
		const std::size_t tableBytes = static_cast<std::size_t>(count) * sizeof(std::size_t);
		if (static_cast<std::size_t>(codeEnd - ip) < tableBytes) [[unlikely]]
			ByteCodeDecoder::throw_advance_out_of_bounds();

		ip += tableBytes;

		const std::int64_t index = frame->pop_entry().as_integer();
		if (static_cast<std::uint64_t>(index) < static_cast<std::uint64_t>(count))
		{
			std::size_t target;
			std::memcpy(&target, tablePtr + static_cast<std::size_t>(index) * sizeof(std::size_t), sizeof(std::size_t));
			if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
				ByteCodeDecoder::throw_seek_out_of_bounds();

			ip = ctx->codeData + target;
		}

		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <bool Placed>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_return(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		if ((frame->get_async_state() != nullptr) || frame->has_async_children()) [[unlikely]]
		{
			ByteCodeDecoder decoder(*ctx->textSection, ctx->baseOffset);
			decoder.m_ip = ip;
			if (!vm->handle_return_async_slow(frame, decoder, Placed))
			{
				[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}

		if constexpr (!Placed)
		{
			if (!frame->m_isVoid)
			{
				ObjectInstance value = frame->pop_entry();
				frame->complete_return(value);
			}
		}

		frame->set_interruption(InterruptionReason::ValueReturned);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_rethrow(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		frame->set_interruption(InterruptionReason::ExceptionRaised);
		[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- arithmetic, comparisons & logic -----------------------------------

	template <OpCode Op, typename ComputeFn, typename FloatFn = NoFloatOp>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_int_binary(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2) [[likely]]
		{
			std::byte* const rightEntry = top - evalStride;
			std::byte* const leftEntry = rightEntry - evalStride;
			const auto* const leftHeader = reinterpret_cast<const ObjectHeader*>(leftEntry);
			const auto* const rightHeader = reinterpret_cast<const ObjectHeader*>(rightEntry);

			if ((leftHeader->shape == intShape) & (rightHeader->shape == intShape)
				& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				std::int64_t leftVal;
				std::int64_t rightVal;
				std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));

				std::int64_t computed = 0;
				const IntMathStatus status = ComputeFn::apply(leftVal, rightVal, computed);
				if (status == IntMathStatus::Ok) [[likely]]
				{
					std::memcpy(leftEntry + CallStackFrame::EntryHeaderSize, &computed, sizeof(std::int64_t));
					frame->m_evalTop = rightEntry;
					[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				frame->m_evalTop = leftEntry;
				if (status == IntMathStatus::DivideByZero)
					vm->raise_exception(StandardTypes::DivideByZeroException, L"Attempted to divide by zero.");
				else
					vm->raise_exception(StandardTypes::OverflowException, L"Arithmetic operation resulted in an overflow.");
				[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}

			if constexpr (FloatFn::supported)
			{
				const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;
				if ((leftHeader->shape == floatShape) & (rightHeader->shape == floatShape)
					& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
				{
					double leftVal;
					double rightVal;
					std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
					std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(double));

					const double computed = FloatFn::apply(leftVal, rightVal);
					std::memcpy(leftEntry + CallStackFrame::EntryHeaderSize, &computed, sizeof(double));
					frame->m_evalTop = rightEntry;
					[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}
			}
		}

		vm->handle_binary_math_slow(frame, Op);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_math_power(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		vm->handle_binary_math_slow(frame, OpCode::MATH_POWER);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_math_negative(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (top > frame->m_evalRegion) [[likely]]
		{
			std::byte* const topEntry = top - evalStride;
			const auto* const topHeader = reinterpret_cast<const ObjectHeader*>(topEntry);
			if ((topHeader->shape == intShape) & (topHeader->control == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				std::int64_t val;
				std::memcpy(&val, topEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				if (val == (std::numeric_limits<std::int64_t>::min)()) [[unlikely]]
				{
					frame->m_evalTop = topEntry;
					vm->raise_exception(StandardTypes::OverflowException, L"Arithmetic operation resulted in an overflow.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				const std::int64_t computed = -val;
				std::memcpy(topEntry + CallStackFrame::EntryHeaderSize, &computed, sizeof(std::int64_t));
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}

			const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;
			if ((topHeader->shape == floatShape) & (topHeader->control == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				double val;
				std::memcpy(&val, topEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
				const double computed = -val;
				std::memcpy(topEntry + CallStackFrame::EntryHeaderSize, &computed, sizeof(double));
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}

		vm->handle_negate_slow(frame);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <OpCode Op, typename CompareFn>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_int_compare(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2) [[likely]]
		{
			std::byte* const rightEntry = top - evalStride;
			std::byte* const leftEntry = rightEntry - evalStride;
			auto* const leftHeader = reinterpret_cast<ObjectHeader*>(leftEntry);
			const auto* const rightHeader = reinterpret_cast<const ObjectHeader*>(rightEntry);

			if ((leftHeader->shape == intShape) & (rightHeader->shape == intShape)
				& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				std::int64_t leftVal;
				std::int64_t rightVal;
				std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));

				const bool outcome = CompareFn{}(leftVal, rightVal);
				leftHeader->shape = boolShape;
				leftHeader->payloadBytes = sizeof(bool);
				std::memcpy(leftEntry + CallStackFrame::EntryHeaderSize, &outcome, sizeof(bool));
				frame->m_evalTop = rightEntry;
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}

			const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;
			if ((leftHeader->shape == floatShape) & (rightHeader->shape == floatShape)
				& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				double leftVal;
				double rightVal;
				std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
				std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(double));

				const bool outcome = CompareFn{}(leftVal, rightVal);
				leftHeader->shape = boolShape;
				leftHeader->payloadBytes = sizeof(bool);
				std::memcpy(leftEntry + CallStackFrame::EntryHeaderSize, &outcome, sizeof(bool));
				frame->m_evalTop = rightEntry;
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}

		vm->handle_compare_slow(frame, Op);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_logical_not(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (top > frame->m_evalRegion) [[likely]]
		{
			std::byte* const topEntry = top - evalStride;
			const auto* const topHeader = reinterpret_cast<const ObjectHeader*>(topEntry);
			if ((topHeader->shape == boolShape) & (topHeader->control == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				bool value;
				std::memcpy(&value, topEntry + CallStackFrame::EntryHeaderSize, sizeof(bool));
				value = !value;
				std::memcpy(topEntry + CallStackFrame::EntryHeaderSize, &value, sizeof(bool));
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}

		const bool outcome = !frame->pop_entry().as_boolean();
		frame->push_entry(boolShape, false, &outcome, sizeof(bool));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <bool IsOr>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_logical_binary(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2) [[likely]]
		{
			std::byte* const rightEntry = top - evalStride;
			std::byte* const leftEntry = rightEntry - evalStride;
			const auto* const leftHeader = reinterpret_cast<const ObjectHeader*>(leftEntry);
			const auto* const rightHeader = reinterpret_cast<const ObjectHeader*>(rightEntry);

			if ((leftHeader->shape == boolShape) & (rightHeader->shape == boolShape)
				& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				bool leftVal;
				bool rightVal;
				std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(bool));
				std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(bool));
				const bool outcome = IsOr ? (leftVal || rightVal) : (leftVal && rightVal);
				std::memcpy(leftEntry + CallStackFrame::EntryHeaderSize, &outcome, sizeof(bool));
				frame->m_evalTop = rightEntry;
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}

		const bool right = frame->pop_entry().as_boolean();
		const bool left = frame->pop_entry().as_boolean();
		const bool outcome = IsOr ? (left || right) : (left && right);
		frame->push_entry(boolShape, false, &outcome, sizeof(bool));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- objects, fields & arrays ------------------------------------------

	[[clang::preserve_none, clang::no_stack_protector]] static void op_alloc_heap(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t rawType = read_operand<std::size_t>(ip, codeEnd);
		const TypeShape* shape = vm->resolve_shape(frame, reinterpret_cast<StructSymbol*>(rawType));
		VirtualMachine::push_instance(frame, vm->m_collector.allocate_instance(shape));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_is_not_null(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const bool hasValue = frame->pop_entry() != nullptr;
		frame->push_entry(boolShape, false, &hasValue, sizeof(bool));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_assert_nonnull(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const ObjectInstance value = frame->pop_entry();
		if (value == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::InvalidOperationException, L"nullable value is null");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		VirtualMachine::push_instance(frame, value);
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_field(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint32_t slot = read_operand<std::uint32_t>(ip, codeEnd);
		std::byte* const top = frame->m_evalTop;
		if (top > frame->m_evalRegion) [[likely]]
		{
			std::byte* const instanceEntry = top - evalStride;
			auto* const instanceHeader = reinterpret_cast<ObjectHeader*>(instanceEntry);
			if ((instanceHeader->control == (ObjectHeader::STACK_PINNED | ObjectHeader::ENTRY_TAG)) && (instanceHeader->shape != nullptr)) [[likely]]
			{
				std::byte* objPtr;
				std::memcpy(&objPtr, instanceEntry + CallStackFrame::EntryHeaderSize, sizeof(std::byte*));
				if (objPtr == nullptr) [[unlikely]]
				{
					frame->m_evalTop = instanceEntry;
					vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				const TypeShape* const shape = instanceHeader->shape;
				if (slot < shape->get_slot_count()) [[likely]]
				{
					const TypeShape::SlotInfo& info = shape->get_slot_unchecked(slot);
					const TypeShape* const fieldShape = info.fieldShape;
					if (info.isReference)
					{
						std::byte* fieldPtr;
						std::memcpy(&fieldPtr, objPtr + info.offset, sizeof(std::byte*));
						instanceHeader->shape = fieldShape;
						instanceHeader->payloadBytes = sizeof(std::byte*);
						std::memcpy(instanceEntry + CallStackFrame::EntryHeaderSize, &fieldPtr, sizeof(std::byte*));
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}

					const std::size_t fieldSize = fieldShape->get_size();
					if (fieldSize <= evalStride - CallStackFrame::EntryHeaderSize) [[likely]]
					{
						const std::byte* fieldData = nullptr;
						if (info.isInline) [[likely]]
						{
							fieldData = objPtr + info.offset;
						}
						else
						{
							std::memcpy(&fieldData, objPtr + info.offset, sizeof(std::byte*));
						}

						if (fieldData != nullptr) [[likely]]
						{
							instanceHeader->shape = fieldShape;
							instanceHeader->control = ObjectHeader::STACK_PINNED;
							instanceHeader->payloadBytes = static_cast<std::uint32_t>(fieldSize);
							if (fieldSize == 8)
							{
								std::uint64_t bits;
								std::memcpy(&bits, fieldData, sizeof(std::uint64_t));
								std::memcpy(instanceEntry + CallStackFrame::EntryHeaderSize, &bits, sizeof(std::uint64_t));
							}
							else if (fieldSize == 1)
							{
								std::uint8_t byte;
								std::memcpy(&byte, fieldData, sizeof(std::uint8_t));
								std::memcpy(instanceEntry + CallStackFrame::EntryHeaderSize, &byte, sizeof(std::uint8_t));
							}
							else
							{
								std::memcpy(instanceEntry + CallStackFrame::EntryHeaderSize, fieldData, fieldSize);
							}

							[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
						}
					}
				}
			}
		}

		const ObjectInstance instance = frame->pop_entry();
		if (instance == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		VirtualMachine::push_instance(frame, instance.get_field(slot));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <OpCode Op>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_store_field(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint32_t slot = read_operand<std::uint32_t>(ip, codeEnd);

		if constexpr ((Op == OpCode::SET_FIELD_SCALAR) || (Op == OpCode::STOREFIELD))
		{
			std::byte* const top = frame->m_evalTop;
			if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2) [[likely]]
			{
				std::byte* const valueEntry = top - evalStride;
				std::byte* const instanceEntry = valueEntry - evalStride;
				const auto* const valueHeader = reinterpret_cast<const ObjectHeader*>(valueEntry);
				const auto* const instanceHeader = reinterpret_cast<const ObjectHeader*>(instanceEntry);
				if ((instanceHeader->control == (ObjectHeader::STACK_PINNED | ObjectHeader::ENTRY_TAG))
					& (valueHeader->control == ObjectHeader::STACK_PINNED)
					& (instanceHeader->shape != nullptr)) [[likely]]
				{
					std::byte* objPtr;
					std::memcpy(&objPtr, instanceEntry + CallStackFrame::EntryHeaderSize, sizeof(std::byte*));
					if (objPtr == nullptr) [[unlikely]]
					{
						frame->m_evalTop = instanceEntry;
						vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
						[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}

					const TypeShape* const shape = instanceHeader->shape;
					if (slot < shape->get_slot_count()) [[likely]]
					{
						const TypeShape::SlotInfo& info = shape->get_slot_unchecked(slot);
						if (!info.isReference && (valueHeader->shape == info.fieldShape)) [[likely]]
						{
							std::byte* fieldData = nullptr;
							if (info.isInline) [[likely]]
							{
								fieldData = objPtr + info.offset;
							}
							else
							{
								std::memcpy(&fieldData, objPtr + info.offset, sizeof(std::byte*));
							}

							if (fieldData != nullptr) [[likely]]
							{
								const std::size_t fieldSize = info.fieldShape->get_size();
								if (fieldSize == 8)
								{
									std::uint64_t bits;
									std::memcpy(&bits, valueEntry + CallStackFrame::EntryHeaderSize, sizeof(std::uint64_t));
									std::memcpy(fieldData, &bits, sizeof(std::uint64_t));
								}
								else if (fieldSize == 1)
								{
									std::uint8_t byte;
									std::memcpy(&byte, valueEntry + CallStackFrame::EntryHeaderSize, sizeof(std::uint8_t));
									std::memcpy(fieldData, &byte, sizeof(std::uint8_t));
								}
								else
								{
									std::memcpy(fieldData, valueEntry + CallStackFrame::EntryHeaderSize, fieldSize);
								}

								frame->m_evalTop = instanceEntry;
								[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
							}
						}
					}
				}
			}
		}

		if constexpr (Op == OpCode::SET_FIELD_NULL)
		{
			frame->discard_entry();
			ObjectInstance instance = frame->pop_entry();
			if (instance == nullptr) [[unlikely]]
			{
				vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
				[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}

			instance.set_field(slot, ObjectInstance::null());
		}
		else
		{
			const ObjectInstance value = frame->pop_entry();
			ObjectInstance instance = frame->pop_entry();
			if (instance == nullptr) [[unlikely]]
			{
				vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
				[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}

			if constexpr (Op == OpCode::SET_FIELD_SCALAR)
				instance.set_scalar_field(slot, value);
			else if constexpr (Op == OpCode::INIT_FIELD_PTR)
				instance.init_reference_field(slot, value);
			else
				instance.set_field(slot, value);
		}

		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_array_element(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2) [[likely]]
		{
			std::byte* const indexEntry = top - evalStride;
			std::byte* const arrayEntry = indexEntry - evalStride;
			const auto* const indexHeader = reinterpret_cast<const ObjectHeader*>(indexEntry);
			auto* const arrayHeader = reinterpret_cast<ObjectHeader*>(arrayEntry);
			if ((indexHeader->shape == intShape)
				& (indexHeader->control == ObjectHeader::STACK_PINNED)
				& (arrayHeader->control == (ObjectHeader::STACK_PINNED | ObjectHeader::ENTRY_TAG))
				& (arrayHeader->shape != nullptr)) [[likely]]
			{
				std::byte* arrayPtr;
				std::memcpy(&arrayPtr, arrayEntry + CallStackFrame::EntryHeaderSize, sizeof(std::byte*));
				if (arrayPtr == nullptr) [[unlikely]]
				{
					frame->m_evalTop = arrayEntry;
					vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				std::int64_t index;
				std::int64_t length;
				std::memcpy(&index, indexEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				std::memcpy(&length, arrayPtr, sizeof(std::int64_t));
				if (static_cast<std::uint64_t>(index) >= static_cast<std::uint64_t>(length)) [[unlikely]]
				{
					frame->m_evalTop = arrayEntry;
					vm->raise_exception(StandardTypes::IndexOutOfRangeException, L"Index was outside the bounds of the array.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				const TypeShape* const arrayShape = arrayHeader->shape;
				const TypeShape* const elemShape = arrayShape->get_element_shape();
				if (arrayShape->is_packed_value_array() && (elemShape != nullptr)) [[likely]]
				{
					const std::size_t elemSize = elemShape->get_size();
					if (elemSize <= evalStride - CallStackFrame::EntryHeaderSize) [[likely]]
					{
						const std::byte* const elemAddr = arrayPtr + sizeof(std::int64_t) + static_cast<std::size_t>(index) * elemSize;
						arrayHeader->shape = elemShape;
						arrayHeader->control = ObjectHeader::STACK_PINNED;
						arrayHeader->payloadBytes = static_cast<std::uint32_t>(elemSize);
						if (elemSize == 8)
						{
							std::uint64_t bits;
							std::memcpy(&bits, elemAddr, sizeof(std::uint64_t));
							std::memcpy(arrayEntry + CallStackFrame::EntryHeaderSize, &bits, sizeof(std::uint64_t));
						}
						else if (elemSize == 1)
						{
							std::uint8_t byte;
							std::memcpy(&byte, elemAddr, sizeof(std::uint8_t));
							std::memcpy(arrayEntry + CallStackFrame::EntryHeaderSize, &byte, sizeof(std::uint8_t));
						}
						else
						{
							std::memcpy(arrayEntry + CallStackFrame::EntryHeaderSize, elemAddr, elemSize);
						}

						frame->m_evalTop = indexEntry;
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}
				}
			}
		}

		const std::int64_t index = frame->pop_entry().as_integer();
		const ObjectInstance instance = frame->pop_entry();
		if (instance == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		const std::int64_t length = instance.as_length();
		if (static_cast<std::uint64_t>(index) >= static_cast<std::uint64_t>(length)) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::IndexOutOfRangeException, L"Index was outside the bounds of the array.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		if (instance.get_shape()->get_element_shape() == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::InvalidOperationException, L"array value carries no element shape");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		VirtualMachine::push_instance(frame, instance.array_element(index));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_store_array_element(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		std::byte* const top = frame->m_evalTop;
		if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 3) [[likely]]
		{
			std::byte* const valueEntry = top - evalStride;
			std::byte* const indexEntry = valueEntry - evalStride;
			std::byte* const arrayEntry = indexEntry - evalStride;
			const auto* const valueHeader = reinterpret_cast<const ObjectHeader*>(valueEntry);
			const auto* const indexHeader = reinterpret_cast<const ObjectHeader*>(indexEntry);
			const auto* const arrayHeader = reinterpret_cast<const ObjectHeader*>(arrayEntry);
			if ((indexHeader->shape == intShape)
				& (indexHeader->control == ObjectHeader::STACK_PINNED)
				& (valueHeader->control == ObjectHeader::STACK_PINNED)
				& (arrayHeader->control == (ObjectHeader::STACK_PINNED | ObjectHeader::ENTRY_TAG))
				& (arrayHeader->shape != nullptr)) [[likely]]
			{
				std::byte* arrayPtr;
				std::memcpy(&arrayPtr, arrayEntry + CallStackFrame::EntryHeaderSize, sizeof(std::byte*));
				if (arrayPtr == nullptr) [[unlikely]]
				{
					frame->m_evalTop = arrayEntry;
					vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				std::int64_t index;
				std::int64_t length;
				std::memcpy(&index, indexEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				std::memcpy(&length, arrayPtr, sizeof(std::int64_t));
				if (static_cast<std::uint64_t>(index) >= static_cast<std::uint64_t>(length)) [[unlikely]]
				{
					frame->m_evalTop = arrayEntry;
					vm->raise_exception(StandardTypes::IndexOutOfRangeException, L"Index was outside the bounds of the array.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				const TypeShape* const arrayShape = arrayHeader->shape;
				const TypeShape* const elemShape = arrayShape->get_element_shape();
				if (arrayShape->is_packed_value_array() && (elemShape != nullptr) && (valueHeader->shape == elemShape)) [[likely]]
				{
					const std::size_t elemSize = elemShape->get_size();
					std::byte* const elemAddr = arrayPtr + sizeof(std::int64_t) + static_cast<std::size_t>(index) * elemSize;
					if (elemSize == 8)
					{
						std::uint64_t bits;
						std::memcpy(&bits, valueEntry + CallStackFrame::EntryHeaderSize, sizeof(std::uint64_t));
						std::memcpy(elemAddr, &bits, sizeof(std::uint64_t));
					}
					else if (elemSize == 1)
					{
						std::uint8_t byte;
						std::memcpy(&byte, valueEntry + CallStackFrame::EntryHeaderSize, sizeof(std::uint8_t));
						std::memcpy(elemAddr, &byte, sizeof(std::uint8_t));
					}
					else
					{
						std::memcpy(elemAddr, valueEntry + CallStackFrame::EntryHeaderSize, elemSize);
					}

					frame->m_evalTop = arrayEntry;
					[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}
			}
		}

		const ObjectInstance value = frame->pop_entry();
		const std::int64_t index = frame->pop_entry().as_integer();
		ObjectInstance instance = frame->pop_entry();
		if (instance == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		const std::int64_t length = instance.as_length();
		if (static_cast<std::uint64_t>(index) >= static_cast<std::uint64_t>(length)) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::IndexOutOfRangeException, L"Index was outside the bounds of the array.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		if (instance.get_shape()->get_element_shape() == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::InvalidOperationException, L"array value carries no element shape");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		instance.set_array_element(index, value);
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_array_length(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const ObjectInstance instance = frame->pop_entry();
		if (instance == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		const std::int64_t length = instance.as_length();
		frame->push_entry(intShape, false, &length, sizeof(std::int64_t));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- calls -------------------------------------------------------------

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_type_argument(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		static constexpr std::size_t OperandBytes = sizeof(std::uint16_t) + sizeof(std::size_t);
		if (static_cast<std::size_t>(codeEnd - ip) < OperandBytes) [[unlikely]]
			ByteCodeDecoder::throw_read_out_of_bounds();

		std::uint16_t index;
		std::size_t rawType;
		std::memcpy(&index, ip, sizeof(std::uint16_t));
		std::memcpy(&rawType, ip + sizeof(std::uint16_t), sizeof(std::size_t));
		ip += OperandBytes;

		StructSymbol* const type = reinterpret_cast<StructSymbol*>(rawType);
		RuntimeTypeArgument resolved;
		if ((type != nullptr) && (type->get_kind() == SyntaxKind::TypeParameter))
		{
			const std::uint16_t paramIndex = static_cast<TypeParameterSymbol*>(type)->get_type_argument_index();
			resolved = frame->get_type_argument(paramIndex);
		}
		else
		{
			resolved = vm->resolve_runtime_type(frame, type);
		}

		auto& pending = vm->m_pendingTypeArguments;
		if (index == pending.size()) [[likely]]
		{
			pending.push_back(resolved);
		}
		else
		{
			while (pending.size() <= index)
				pending.push_back(RuntimeTypeArgument());

			pending[index] = resolved;
		}

		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <bool IntoLocal>
	static SHARD_FORCE_INLINE bool try_call_native_direct(
		VirtualMachine* vm, CallStackFrame* frame, MethodSymbol* method, std::uint16_t slot,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride)
	{
		std::byte* const top = frame->m_evalTop;
		const std::size_t avail = static_cast<std::size_t>(top - frame->m_evalRegion);
		void* const fn = method->get_function_pointer();
		const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;

		auto finish = [&](std::size_t argCount, const TypeShape* resultShape, const void* payload, std::size_t bytes) -> bool
		{
			std::byte* const base = top - argCount * evalStride;
			if constexpr (IntoLocal)
			{
				frame->m_evalTop = base;
				frame->store_inline_local(slot, resultShape, payload, bytes);
			}
			else
			{
				auto* const header = reinterpret_cast<ObjectHeader*>(base);
				header->shape = resultShape;
				header->control = ObjectHeader::STACK_PINNED;
				header->payloadBytes = static_cast<std::uint32_t>(bytes);
				std::memcpy(base + CallStackFrame::EntryHeaderSize, payload, bytes);
				frame->m_evalTop = base + evalStride;
			}

			return true;
		};

		auto read_scalar = [&](std::size_t argIndex, const TypeShape* expected, auto& out) -> bool
		{
			const std::byte* const entry = top - (argIndex + 1) * evalStride;
			const auto* const header = reinterpret_cast<const ObjectHeader*>(entry);
			if ((header->shape != expected) | (header->control != ObjectHeader::STACK_PINNED)) [[unlikely]]
				return false;

			std::memcpy(&out, entry + CallStackFrame::EntryHeaderSize, sizeof(out));
			return true;
		};

		if constexpr (IntoLocal)
		{
			if (slot >= frame->m_localCount) [[unlikely]]
				return false;
		}

		switch (method->get_direct_signature())
		{
			case DirectCallSignature::FloatToFloat:
			{
				double a0;
				if ((avail < evalStride) || !read_scalar(0, floatShape, a0)) [[unlikely]]
					return false;

				const double result = reinterpret_cast<DirectFloat1Fn>(fn)(a0);
				return finish(1, floatShape, &result, sizeof(double));
			}
			case DirectCallSignature::FloatFloatToFloat:
			{
				double a0, a1;
				if ((avail < evalStride * 2) || !read_scalar(0, floatShape, a0) || !read_scalar(1, floatShape, a1)) [[unlikely]]
					return false;

				const double result = reinterpret_cast<DirectFloat2Fn>(fn)(a0, a1);
				return finish(2, floatShape, &result, sizeof(double));
			}
			case DirectCallSignature::FloatFloatFloatToFloat:
			{
				double a0, a1, a2;
				if ((avail < evalStride * 3) || !read_scalar(0, floatShape, a0) || !read_scalar(1, floatShape, a1) || !read_scalar(2, floatShape, a2)) [[unlikely]]
					return false;

				const double result = reinterpret_cast<DirectFloat3Fn>(fn)(a0, a1, a2);
				return finish(3, floatShape, &result, sizeof(double));
			}
			case DirectCallSignature::IntToInt:
			{
				std::int64_t a0;
				if ((avail < evalStride) || !read_scalar(0, intShape, a0)) [[unlikely]]
					return false;

				const std::int64_t result = reinterpret_cast<DirectInt1Fn>(fn)(a0);
				return finish(1, intShape, &result, sizeof(std::int64_t));
			}
			case DirectCallSignature::IntIntToInt:
			{
				std::int64_t a0, a1;
				if ((avail < evalStride * 2) || !read_scalar(0, intShape, a0) || !read_scalar(1, intShape, a1)) [[unlikely]]
					return false;

				const std::int64_t result = reinterpret_cast<DirectInt2Fn>(fn)(a0, a1);
				return finish(2, intShape, &result, sizeof(std::int64_t));
			}
			case DirectCallSignature::IntIntIntToInt:
			{
				std::int64_t a0, a1, a2;
				if ((avail < evalStride * 3) || !read_scalar(0, intShape, a0) || !read_scalar(1, intShape, a1) || !read_scalar(2, intShape, a2)) [[unlikely]]
					return false;

				const std::int64_t result = reinterpret_cast<DirectInt3Fn>(fn)(a0, a1, a2);
				return finish(3, intShape, &result, sizeof(std::int64_t));
			}
			case DirectCallSignature::FloatToInt:
			{
				double a0;
				if ((avail < evalStride) || !read_scalar(0, floatShape, a0)) [[unlikely]]
					return false;

				const std::int64_t result = reinterpret_cast<DirectFloatToIntFn>(fn)(a0);
				return finish(1, intShape, &result, sizeof(std::int64_t));
			}
			case DirectCallSignature::FloatToBool:
			{
				double a0;
				if ((avail < evalStride) || !read_scalar(0, floatShape, a0)) [[unlikely]]
					return false;

				const bool result = reinterpret_cast<DirectFloatToBoolFn>(fn)(a0);
				return finish(1, boolShape, &result, sizeof(bool));
			}
			case DirectCallSignature::FloatFloatToBool:
			{
				double a0, a1;
				if ((avail < evalStride * 2) || !read_scalar(0, floatShape, a0) || !read_scalar(1, floatShape, a1)) [[unlikely]]
					return false;

				const bool result = reinterpret_cast<DirectFloat2ToBoolFn>(fn)(a0, a1);
				return finish(2, boolShape, &result, sizeof(bool));
			}
			case DirectCallSignature::IntToBool:
			{
				std::int64_t a0;
				if ((avail < evalStride) || !read_scalar(0, intShape, a0)) [[unlikely]]
					return false;

				const bool result = reinterpret_cast<DirectIntToBoolFn>(fn)(a0);
				return finish(1, boolShape, &result, sizeof(bool));
			}
			default:
				return false;
		}
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_call_method(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		static constexpr std::size_t OperandBytes = sizeof(std::size_t) + sizeof(std::uint32_t) + sizeof(std::uint16_t);
		if (static_cast<std::size_t>(codeEnd - ip) < OperandBytes) [[unlikely]]
			ByteCodeDecoder::throw_read_out_of_bounds();

		std::size_t rawMethod;
		std::uint32_t interfaceSlot;
		std::uint16_t returnSlot;
		std::memcpy(&rawMethod, ip, sizeof(std::size_t));
		std::memcpy(&interfaceSlot, ip + sizeof(std::size_t), sizeof(std::uint32_t));
		std::memcpy(&returnSlot, ip + sizeof(std::size_t) + sizeof(std::uint32_t), sizeof(std::uint16_t));
		ip += OperandBytes;

		MethodSymbol* const method = reinterpret_cast<MethodSymbol*>(rawMethod);
		if ((interfaceSlot == DirectCallSlot) && (method->get_calling_convention() == CallingConvention::CDecl))
		{
			if (try_call_native_direct<false>(vm, frame, method, returnSlot, intShape, boolShape, evalStride)) [[likely]]
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		vm->handle_call_method(frame, method, interfaceSlot, returnSlot);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_call_method_into(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		static constexpr std::size_t OperandBytes = sizeof(std::size_t) + sizeof(std::uint16_t);
		if (static_cast<std::size_t>(codeEnd - ip) < OperandBytes) [[unlikely]]
			ByteCodeDecoder::throw_read_out_of_bounds();

		std::size_t rawMethod;
		std::uint16_t slot;
		std::memcpy(&rawMethod, ip, sizeof(std::size_t));
		std::memcpy(&slot, ip + sizeof(std::size_t), sizeof(std::uint16_t));
		ip += OperandBytes;

		MethodSymbol* const method = reinterpret_cast<MethodSymbol*>(rawMethod);
		if (method->get_calling_convention() == CallingConvention::CDecl)
		{
			if (try_call_native_direct<true>(vm, frame, method, slot, intShape, boolShape, evalStride)) [[likely]]
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		vm->handle_call_method_into(frame, method, slot);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_call_delegate(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t rawDelegateType = read_operand<std::size_t>(ip, codeEnd);
		DelegateTypeSymbol* const delegateType = reinterpret_cast<DelegateTypeSymbol*>(rawDelegateType);

		std::byte* const top = frame->m_evalTop;
		const std::size_t paramCount = delegateType->get_parameters().size();
		if ((paramCount <= 7) && (static_cast<std::size_t>(top - frame->m_evalRegion) >= (paramCount + 1) * evalStride)) [[likely]]
		{
			std::byte* const delegateEntry = top - evalStride;
			const auto* const delegateHeader = reinterpret_cast<const ObjectHeader*>(delegateEntry);
			if ((delegateHeader->control == (ObjectHeader::STACK_PINNED | ObjectHeader::ENTRY_TAG)) && (delegateHeader->shape != nullptr)) [[likely]]
			{
				std::byte* delegatePtr;
				std::memcpy(&delegatePtr, delegateEntry + CallStackFrame::EntryHeaderSize, sizeof(std::byte*));
				if (delegatePtr != nullptr) [[likely]]
				{
					const TypeShape* const boxShape = reinterpret_cast<const ObjectHeader*>(delegatePtr - OBJECT_HEADER_BYTES)->shape;
					StructSymbol* const boxType = boxShape != nullptr ? boxShape->get_base_type() : nullptr;
					if (boxType != nullptr) [[likely]]
					{
						MethodSymbol* target = nullptr;
						std::array<ObjectInstance, 8> args;
						std::size_t argCount = 0;

						if (boxType->get_kind() == SyntaxKind::DelegateType)
						{
							std::memcpy(&target, delegatePtr, sizeof(void*));
						}
						else if (!boxType->methods.empty())
						{
							target = boxType->methods.front();
							args[argCount++] = ObjectInstance(boxShape, delegatePtr, &vm->m_collector);
						}

						if ((target != nullptr) && (target->get_calling_convention() == CallingConvention::Managed)
							&& !target->get_is_async() && !target->get_is_virtual()) [[likely]]
						{
							for (std::size_t i = 0; i < paramCount; ++i)
							{
								std::byte* const argEntry = delegateEntry - (i + 1) * evalStride;
								const auto* const argHeader = reinterpret_cast<const ObjectHeader*>(argEntry);
								if ((argHeader->control & ObjectHeader::ENTRY_TAG) != 0)
								{
									std::byte* ptr;
									std::memcpy(&ptr, argEntry + CallStackFrame::EntryHeaderSize, sizeof(std::byte*));
									args[argCount++] = ObjectInstance(argHeader->shape, ptr, &vm->m_collector);
								}
								else
								{
									args[argCount++] = ObjectInstance(argHeader->shape, argEntry + CallStackFrame::EntryHeaderSize, &vm->m_collector);
								}
							}

							frame->m_evalTop = delegateEntry - paramCount * evalStride;
							FrameLayout* const layout = vm->m_pragmatic.find_frame_layout(target);

							struct alignas(16) InlineReturnCell
							{
								ObjectHeader header;
								std::byte payload[64];
							};

							InlineReturnCell inlineCell;
							std::byte* retDst = nullptr;
							std::size_t retBytes = 0;
							if ((layout != nullptr) && layout->has_return_shape())
							{
								const TypeShape* const retShape = layout->get_return_shape();
								if ((retShape != nullptr) && !retShape->is_reference() && (retShape->get_slot_count() == 0) && (retShape->get_drop_method() == nullptr))
								{
									const std::size_t size = retShape->get_size();
									if ((size > 0) && (size <= sizeof(inlineCell.payload)))
									{
										inlineCell.header.shape = retShape;
										inlineCell.header.control = ObjectHeader::STACK_PINNED;
										inlineCell.header.payloadBytes = static_cast<std::uint32_t>(size);
										retDst = inlineCell.payload;
										retBytes = size;
									}
								}
							}

							ObjectInstance result = vm->invoke_managed(target, std::span<const ObjectInstance>(args.data(), argCount), retDst, retBytes, layout);
							if (frame->get_interruption() != InterruptionReason::ExceptionRaised) [[likely]]
							{
								StructSymbol* const returnType = delegateType->get_return_type();
								if ((returnType != nullptr) && (returnType != vm->m_voidPrimitive))
									VirtualMachine::push_instance(frame, result);
							}

							[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
						}
					}
				}
			}
		}

		vm->handle_call_delegate(frame, delegateType);
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- hot primitive cast & generic fused superinstructions --------------

	[[clang::preserve_none, clang::no_stack_protector]] static void op_cast_primitive(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t rawType = read_operand<std::size_t>(ip, codeEnd);
		StructSymbol* const targetType = reinterpret_cast<StructSymbol*>(rawType);
		std::byte* const top = frame->m_evalTop;
		if ((targetType != nullptr) && (targetType->get_kind() != SyntaxKind::TypeParameter) && (top > frame->m_evalRegion)) [[likely]]
		{
			std::byte* const entry = top - evalStride;
			auto* const header = reinterpret_cast<ObjectHeader*>(entry);
			if (header->control == ObjectHeader::STACK_PINNED) [[likely]]
			{
				const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;
				if (targetType == floatShape->get_base_type())
				{
					if (header->shape == intShape)
					{
						std::int64_t val;
						std::memcpy(&val, entry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
						const double converted = static_cast<double>(val);
						header->shape = floatShape;
						header->payloadBytes = sizeof(double);
						std::memcpy(entry + CallStackFrame::EntryHeaderSize, &converted, sizeof(double));
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}
					if (header->shape == floatShape)
					{
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}
				}
				else if (targetType == intShape->get_base_type())
				{
					if (header->shape == floatShape)
					{
						double val;
						std::memcpy(&val, entry + CallStackFrame::EntryHeaderSize, sizeof(double));
						const std::int64_t converted = static_cast<std::int64_t>(val);
						header->shape = intShape;
						header->payloadBytes = sizeof(std::int64_t);
						std::memcpy(entry + CallStackFrame::EntryHeaderSize, &converted, sizeof(std::int64_t));
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}
					if (header->shape == intShape)
					{
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}
				}
			}
		}

		ip -= sizeof(std::size_t);
		ByteCodeDecoder decoder(*ctx->textSection, ctx->baseOffset);
		decoder.m_ip = ip;
		vm->process_code(frame, decoder, OpCode::CASTPRIMITIVE);
		ip = decoder.m_ip;
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_local_pair(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint16_t slotA = read_operand<std::uint16_t>(ip, codeEnd);
		const std::uint16_t slotB = read_operand<std::uint16_t>(ip, codeEnd);
		frame->push_local(slotA);
		frame->push_local(slotB);
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_load_local_field(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint16_t localSlot = read_operand<std::uint16_t>(ip, codeEnd);
		const std::uint32_t fieldSlot = read_operand<std::uint32_t>(ip, codeEnd);

		const CallStackFrame::LocalSlot& local = frame->m_localSlots[localSlot];
		std::byte* const objPtr = local.value;
		const TypeShape* const shape = local.shape;
		if ((objPtr != nullptr) && (shape != nullptr) && ((local.flags & CallStackFrame::LocalSlot::FlagInlineValue) == 0) && (fieldSlot < shape->get_slot_count())) [[likely]]
		{
			const TypeShape::SlotInfo& info = shape->get_slot_unchecked(fieldSlot);
			const TypeShape* const fieldShape = info.fieldShape;
			std::byte* const outEntry = frame->m_evalTop;
			if (outEntry < frame->m_evalEnd) [[likely]]
			{
				auto* const outHeader = reinterpret_cast<ObjectHeader*>(outEntry);
				if (info.isReference)
				{
					std::byte* fieldPtr;
					std::memcpy(&fieldPtr, objPtr + info.offset, sizeof(std::byte*));
					outHeader->shape = fieldShape;
					outHeader->control = ObjectHeader::STACK_PINNED | ObjectHeader::ENTRY_TAG;
					outHeader->payloadBytes = sizeof(std::byte*);
					std::memcpy(outEntry + CallStackFrame::EntryHeaderSize, &fieldPtr, sizeof(std::byte*));
					frame->m_evalTop = outEntry + evalStride;
					[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				const std::size_t fieldSize = fieldShape->get_size();
				if (info.isInline && (fieldSize <= evalStride - CallStackFrame::EntryHeaderSize)) [[likely]]
				{
					const std::byte* const fieldData = objPtr + info.offset;
					outHeader->shape = fieldShape;
					outHeader->control = ObjectHeader::STACK_PINNED;
					outHeader->payloadBytes = static_cast<std::uint32_t>(fieldSize);
					if (fieldSize == 8)
					{
						std::uint64_t bits;
						std::memcpy(&bits, fieldData, sizeof(std::uint64_t));
						std::memcpy(outEntry + CallStackFrame::EntryHeaderSize, &bits, sizeof(std::uint64_t));
					}
					else if (fieldSize == 1)
					{
						std::uint8_t byte;
						std::memcpy(&byte, fieldData, sizeof(std::uint8_t));
						std::memcpy(outEntry + CallStackFrame::EntryHeaderSize, &byte, sizeof(std::uint8_t));
					}
					else
					{
						std::memcpy(outEntry + CallStackFrame::EntryHeaderSize, fieldData, fieldSize);
					}

					frame->m_evalTop = outEntry + evalStride;
					[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}
			}
		}

		frame->push_local(localSlot);
		const ObjectInstance instance = frame->pop_entry();
		if (instance == nullptr) [[unlikely]]
		{
			vm->raise_exception(StandardTypes::NullReferenceException, L"Object reference not set to an instance of an object.");
			[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
		}

		VirtualMachine::push_instance(frame, instance.get_field(fieldSlot));
		[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	[[clang::preserve_none, clang::no_stack_protector]] static void op_add_store_local(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::uint16_t slot = read_operand<std::uint16_t>(ip, codeEnd);
		std::byte* const top = frame->m_evalTop;
		if ((slot < frame->m_localCount) && (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2)) [[likely]]
		{
			std::byte* const rightEntry = top - evalStride;
			std::byte* const leftEntry = rightEntry - evalStride;
			const auto* const leftHeader = reinterpret_cast<const ObjectHeader*>(leftEntry);
			const auto* const rightHeader = reinterpret_cast<const ObjectHeader*>(rightEntry);
			CallStackFrame::LocalSlot& local = frame->m_localSlots[slot];
			const bool inlineNonOpen = (local.flags & (CallStackFrame::LocalSlot::FlagInlineValue | CallStackFrame::LocalSlot::FlagOpen)) == CallStackFrame::LocalSlot::FlagInlineValue;
			if (inlineNonOpen && (local.dataAddress != nullptr)) [[likely]]
			{
				if ((leftHeader->shape == intShape) & (rightHeader->shape == intShape)
					& (local.shape == intShape)
					& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
				{
					std::int64_t leftVal, rightVal, computed;
					std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
					std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
					if (!__builtin_add_overflow(leftVal, rightVal, &computed)) [[likely]]
					{
						frame->m_evalTop = leftEntry;
						local.value = local.dataAddress;
						std::memcpy(local.dataAddress, &computed, sizeof(std::int64_t));
						[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
					}
					frame->m_evalTop = leftEntry;
					vm->raise_exception(StandardTypes::OverflowException, L"Arithmetic operation resulted in an overflow.");
					[[clang::musttail]] return handle_interruption(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}

				const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;
				if ((leftHeader->shape == floatShape) & (rightHeader->shape == floatShape)
					& (local.shape == floatShape)
					& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
				{
					double leftVal, rightVal;
					std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
					std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
					const double computed = leftVal + rightVal;
					frame->m_evalTop = leftEntry;
					local.value = local.dataAddress;
					std::memcpy(local.dataAddress, &computed, sizeof(double));
					[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
				}
			}
		}

		vm->handle_binary_math_slow(frame, OpCode::MATH_ADDITION);
		if (frame->get_interruption() != InterruptionReason::ExceptionRaised)
			frame->pop_to_local(slot);

		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	template <OpCode CompareOp, typename CompareFn>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_jump_false_compare(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		const std::size_t target = read_operand<std::size_t>(ip, codeEnd);
		std::byte* const top = frame->m_evalTop;
		if (static_cast<std::size_t>(top - frame->m_evalRegion) >= evalStride * 2) [[likely]]
		{
			std::byte* const rightEntry = top - evalStride;
			std::byte* const leftEntry = rightEntry - evalStride;
			const auto* const leftHeader = reinterpret_cast<const ObjectHeader*>(leftEntry);
			const auto* const rightHeader = reinterpret_cast<const ObjectHeader*>(rightEntry);
			if ((leftHeader->shape == intShape) & (rightHeader->shape == intShape)
				& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				std::int64_t leftVal, rightVal;
				std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(std::int64_t));
				frame->m_evalTop = leftEntry;
				if (!CompareFn{}(leftVal, rightVal))
				{
					if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
						ByteCodeDecoder::throw_seek_out_of_bounds();

					ip = ctx->codeData + target;
				}
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}

			const TypeShape* const floatShape = vm->m_primitiveShapes.floatReal;
			if ((leftHeader->shape == floatShape) & (rightHeader->shape == floatShape)
				& ((leftHeader->control | rightHeader->control) == ObjectHeader::STACK_PINNED)) [[likely]]
			{
				double leftVal, rightVal;
				std::memcpy(&leftVal, leftEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
				std::memcpy(&rightVal, rightEntry + CallStackFrame::EntryHeaderSize, sizeof(double));
				frame->m_evalTop = leftEntry;
				if (!CompareFn{}(leftVal, rightVal))
				{
					if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
						ByteCodeDecoder::throw_seek_out_of_bounds();

					ip = ctx->codeData + target;
				}
				[[clang::musttail]] return fetch_next(vm, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
			}
		}

		vm->handle_compare_slow(frame, CompareOp);
		if ((frame->get_interruption() != InterruptionReason::ExceptionRaised) && !frame->pop_entry().as_boolean())
		{
			if (target - ctx->baseOffset > ctx->codeSpan) [[unlikely]]
				ByteCodeDecoder::throw_seek_out_of_bounds();

			ip = ctx->codeData + target;
		}

		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- cold opcodes delegated to process_code ----------------------------

	template <OpCode Op>
	[[clang::preserve_none, clang::no_stack_protector]] static void op_cold(
		VirtualMachine* vm, CallStackFrame* frame, const std::byte* ip, const std::byte* codeEnd,
		const TypeShape* intShape, const TypeShape* boolShape, std::size_t evalStride, const Context* ctx)
	{
		ByteCodeDecoder decoder(*ctx->textSection, ctx->baseOffset);
		decoder.m_ip = ip;
		vm->process_code(frame, decoder, Op);
		ip = decoder.m_ip;
		[[clang::musttail]] return fetch_after_check(vm, frame, ip, codeEnd)(vm, frame, ip, codeEnd, intShape, boolShape, evalStride, ctx);
	}

	// ---- dispatch table ----------------------------------------------------

	static consteval std::array<OpHandler, OpCodeCount> make_table() noexcept
	{
		std::array<OpHandler, OpCodeCount> table{};
		table.fill(&op_invalid);

		table[idx(OpCode::NOP)] = &op_nop;
		table[idx(OpCode::HALT)] = &op_halt;
		table[idx(OpCode::POP)] = &op_pop;
		table[idx(OpCode::DUP)] = &op_dup;

		table[idx(OpCode::LOADCONST_NULL)] = &op_load_null;
		table[idx(OpCode::LOADCONST_BOOLEAN)] = &op_load_const<shard_bool_t, &PrimitiveShapes::boolean>;
		table[idx(OpCode::LOADCONST_INTEGER8)] = &op_load_int8;
		table[idx(OpCode::LOADCONST_INTEGER64)] = &op_load_const<shard_int_t, &PrimitiveShapes::integer>;
		table[idx(OpCode::LOADCONST_NATIVE_INTEGER)] = &op_load_const<shard_nint_t, &PrimitiveShapes::nint>;
		table[idx(OpCode::LOADCONST_RATIONAL64)] = &op_load_const<shard_float_t, &PrimitiveShapes::floatReal>;
		table[idx(OpCode::LOADCONST_CHAR)] = &op_load_const<shard_char_t, &PrimitiveShapes::character>;
		table[idx(OpCode::LOADCONST_STRING)] = &op_load_string;

		table[idx(OpCode::STORE_LOCAL)] = &op_store_slot<false>;
		table[idx(OpCode::STORE_ARG)] = &op_store_slot<true>;
		table[idx(OpCode::LOAD_LOCAL)] = &op_load_slot<false>;
		table[idx(OpCode::LOAD_ARG)] = &op_load_slot<true>;
		table[idx(OpCode::LOAD_SLOT_ADDR)] = &op_load_slot_addr;

		table[idx(OpCode::JUMP)] = &op_jump;
		table[idx(OpCode::JUMP_TRUE)] = &op_jump_cond<true>;
		table[idx(OpCode::JUMP_FALSE)] = &op_jump_cond<false>;
		table[idx(OpCode::JUMP_NULL)] = &op_jump_null;
		table[idx(OpCode::JUMP_TABLE)] = &op_jump_table;

		table[idx(OpCode::RETURN)] = &op_return<false>;
		table[idx(OpCode::RETURN_PLACED)] = &op_return<true>;
		table[idx(OpCode::RETHROW)] = &op_rethrow;

		table[idx(OpCode::MATH_ADDITION)] = &op_int_binary<OpCode::MATH_ADDITION, IntAdd, FloatAdd>;
		table[idx(OpCode::MATH_SUBTRACT)] = &op_int_binary<OpCode::MATH_SUBTRACT, IntSub, FloatSub>;
		table[idx(OpCode::MATH_MULTIPLY)] = &op_int_binary<OpCode::MATH_MULTIPLY, IntMul, FloatMul>;
		table[idx(OpCode::MATH_DIVISION)] = &op_int_binary<OpCode::MATH_DIVISION, IntDiv, FloatDiv>;
		table[idx(OpCode::MATH_MODULO)] = &op_int_binary<OpCode::MATH_MODULO, IntMod>;
		table[idx(OpCode::MATH_POWER)] = &op_math_power;
		table[idx(OpCode::MATH_NEGATIVE)] = &op_math_negative;
		table[idx(OpCode::MATH_SHL)] = &op_int_binary<OpCode::MATH_SHL, IntShl>;
		table[idx(OpCode::MATH_SHR)] = &op_int_binary<OpCode::MATH_SHR, IntShr>;
		table[idx(OpCode::MATH_OR)] = &op_int_binary<OpCode::MATH_OR, IntOr>;
		table[idx(OpCode::MATH_AND)] = &op_int_binary<OpCode::MATH_AND, IntAnd>;

		table[idx(OpCode::COMPARE_EQUAL)] = &op_int_compare<OpCode::COMPARE_EQUAL, std::equal_to<>>;
		table[idx(OpCode::COMPARE_NOTEQUAL)] = &op_int_compare<OpCode::COMPARE_NOTEQUAL, std::not_equal_to<>>;
		table[idx(OpCode::COMPARE_GREATER)] = &op_int_compare<OpCode::COMPARE_GREATER, std::greater<>>;
		table[idx(OpCode::COMPARE_GREATER_OR_EQUAL)] = &op_int_compare<OpCode::COMPARE_GREATER_OR_EQUAL, std::greater_equal<>>;
		table[idx(OpCode::COMPARE_LESS)] = &op_int_compare<OpCode::COMPARE_LESS, std::less<>>;
		table[idx(OpCode::COMPARE_LESS_OR_EQUAL)] = &op_int_compare<OpCode::COMPARE_LESS_OR_EQUAL, std::less_equal<>>;

		table[idx(OpCode::LOGICAL_NOT)] = &op_logical_not;
		table[idx(OpCode::LOGICAL_OR)] = &op_logical_binary<true>;
		table[idx(OpCode::LOGICAL_AND)] = &op_logical_binary<false>;

		table[idx(OpCode::ALLOC_HEAP)] = &op_alloc_heap;
		table[idx(OpCode::IS_NOT_NULL)] = &op_is_not_null;
		table[idx(OpCode::ASSERT_NONNULL)] = &op_assert_nonnull;
		table[idx(OpCode::LOADFIELD)] = &op_load_field;
		table[idx(OpCode::STOREFIELD)] = &op_store_field<OpCode::STOREFIELD>;
		table[idx(OpCode::SET_FIELD_SCALAR)] = &op_store_field<OpCode::SET_FIELD_SCALAR>;
		table[idx(OpCode::INIT_FIELD_PTR)] = &op_store_field<OpCode::INIT_FIELD_PTR>;
		table[idx(OpCode::SET_FIELD_NULL)] = &op_store_field<OpCode::SET_FIELD_NULL>;
		table[idx(OpCode::SET_FIELD_PTR)] = &op_store_field<OpCode::SET_FIELD_PTR>;

		table[idx(OpCode::LOADARRAYELEMENT)] = &op_load_array_element;
		table[idx(OpCode::STOREARRAYELEMENT)] = &op_store_array_element;
		table[idx(OpCode::ARRAYLENGTH)] = &op_array_length;

		table[idx(OpCode::LOAD_TYPEARGUMENT)] = &op_load_type_argument;
		table[idx(OpCode::CALLMETHODSYMBOL)] = &op_call_method;
		table[idx(OpCode::CALL_METHOD_INTO)] = &op_call_method_into;
		table[idx(OpCode::CALLDELEGATE)] = &op_call_delegate;

		table[idx(OpCode::THROW)] = &op_cold<OpCode::THROW>;
		table[idx(OpCode::NEWDELEGATE)] = &op_cold<OpCode::NEWDELEGATE>;
		table[idx(OpCode::NEWARRAY)] = &op_cold<OpCode::NEWARRAY>;
		table[idx(OpCode::NEWARRAY_DYNAMIC)] = &op_cold<OpCode::NEWARRAY_DYNAMIC>;
		table[idx(OpCode::LOADSTATICFIELD)] = &op_cold<OpCode::LOADSTATICFIELD>;
		table[idx(OpCode::LOADENUMFIELD)] = &op_cold<OpCode::LOADENUMFIELD>;
		table[idx(OpCode::STORESTATICFIELD)] = &op_cold<OpCode::STORESTATICFIELD>;
		table[idx(OpCode::ISINSTANCE)] = &op_cold<OpCode::ISINSTANCE>;
		table[idx(OpCode::CAST_AS)] = &op_cold<OpCode::CAST_AS>;
		table[idx(OpCode::CAST)] = &op_cold<OpCode::CAST>;
		table[idx(OpCode::CASTPRIMITIVE)] = &op_cast_primitive;
		table[idx(OpCode::ENTER_TRY)] = &op_cold<OpCode::ENTER_TRY>;
		table[idx(OpCode::LEAVE_TRY)] = &op_cold<OpCode::LEAVE_TRY>;
		table[idx(OpCode::END_CATCH)] = &op_cold<OpCode::END_CATCH>;
		table[idx(OpCode::LOAD_CURRENT_EXCEPTION)] = &op_cold<OpCode::LOAD_CURRENT_EXCEPTION>;
		table[idx(OpCode::STORE_CURRENT_EXCEPTION)] = &op_cold<OpCode::STORE_CURRENT_EXCEPTION>;
		table[idx(OpCode::DEFER)] = &op_cold<OpCode::DEFER>;
		table[idx(OpCode::DEFER_BREAK)] = &op_cold<OpCode::DEFER_BREAK>;
		table[idx(OpCode::DEFER_DRAIN)] = &op_cold<OpCode::DEFER_DRAIN>;
		table[idx(OpCode::CREATERANGE)] = &op_cold<OpCode::CREATERANGE>;
		table[idx(OpCode::AWAIT)] = &op_cold<OpCode::AWAIT>;
		table[idx(OpCode::FINALIZE)] = &op_cold<OpCode::FINALIZE>;
		table[idx(OpCode::LOAD_DEFAULT)] = &op_cold<OpCode::LOAD_DEFAULT>;

		table[idx(OpCode::LOAD_LOCAL_PAIR)] = &op_load_local_pair;
		table[idx(OpCode::LOAD_LOCAL_FIELD)] = &op_load_local_field;
		table[idx(OpCode::ADD_STORE_LOCAL)] = &op_add_store_local;
		table[idx(OpCode::JUMP_FALSE_EQUAL)] = &op_jump_false_compare<OpCode::COMPARE_EQUAL, std::equal_to<>>;
		table[idx(OpCode::JUMP_FALSE_NOTEQUAL)] = &op_jump_false_compare<OpCode::COMPARE_NOTEQUAL, std::not_equal_to<>>;
		table[idx(OpCode::JUMP_FALSE_GREATER)] = &op_jump_false_compare<OpCode::COMPARE_GREATER, std::greater<>>;
		table[idx(OpCode::JUMP_FALSE_GREATER_OR_EQUAL)] = &op_jump_false_compare<OpCode::COMPARE_GREATER_OR_EQUAL, std::greater_equal<>>;
		table[idx(OpCode::JUMP_FALSE_LESS)] = &op_jump_false_compare<OpCode::COMPARE_LESS, std::less<>>;
		table[idx(OpCode::JUMP_FALSE_LESS_OR_EQUAL)] = &op_jump_false_compare<OpCode::COMPARE_LESS_OR_EQUAL, std::less_equal<>>;

		return table;
	}
};

alignas(64) constinit const std::array<VirtualMachine::Dispatch::OpHandler, VirtualMachine::Dispatch::OpCodeCount> VirtualMachine::Dispatch::Table = VirtualMachine::Dispatch::make_table();

#endif

void VirtualMachine::execute_frame(CallStackFrame* frame)
{
	MethodSymbol* method = frame->get_method();
	const std::size_t entry = reinterpret_cast<std::size_t>(method->get_function_pointer());
	const std::size_t resume = frame->get_instruction_pointer();

	if (frame->get_interruption() == InterruptionReason::Awaiting) [[unlikely]]
		frame->set_interruption(InterruptionReason::None);

	const gmt::vector<std::byte>& textSection = m_program.get_text_section();
	ByteCodeDecoder decoder(textSection, entry);
	if (resume != 0) [[unlikely]]
		decoder.set_cursor(resume);

#if defined(__clang__) && __has_attribute(preserve_none)
	const Dispatch::Context ctx
	{
		decoder.m_data,
		static_cast<std::size_t>(decoder.m_base - decoder.m_data),
		static_cast<std::size_t>(decoder.m_end - decoder.m_base),
		&textSection
	};

	const std::byte* ip = decoder.m_ip;
	const std::byte* const codeEnd = decoder.m_end;
	const TypeShape* const intShape = m_primitiveShapes.integer;
	const TypeShape* const boolShape = m_primitiveShapes.boolean;
	const std::size_t evalStride = frame->m_evalStride;

	if (frame->get_interruption() != InterruptionReason::None) [[unlikely]]
	{
		Dispatch::handle_interruption(this, frame, ip, codeEnd, intShape, boolShape, evalStride, &ctx);
		return;
	}

	Dispatch::fetch_next(this, ip, codeEnd)(this, frame, ip, codeEnd, intShape, boolShape, evalStride, &ctx);
#else
	while (true)
	{
		const InterruptionReason interruption = frame->get_interruption();
		if (interruption != InterruptionReason::None) [[unlikely]]
		{
			if (interruption == InterruptionReason::ExceptionRaised)
			{
				if (handle_exception_in_frame(frame, decoder))
					continue;
			}

			return;
		}

		if (decoder.is_eof()) [[unlikely]]
			return;

		OpCode opcode = decoder.absorb_opcode();
		process_code(frame, decoder, opcode);
	}
#endif
}
