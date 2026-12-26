#pragma once
#include <shard/Definitions.hpp>

namespace shard
{
	// Roslyn-style well-known symbol registry: standard library types and their
	// members are resolved by enum identity instead of v0.6's process-wide
	// statics, which cannot point into an arena-owned SymbolTable
	enum class StandardTypes
	{
		Task,
		Task_T,
		Task_StateField,
		TaskT_StateField,
		Task_Delay,
		Task_ContinueWith,
		TaskT_ContinueWith,

		TaskState,
		TaskState_T,
		TaskState_StatusField,
		TaskState_ExceptionField,
		TaskState_ResultField,

		TaskCompletionSource_T,
		TaskCompletionSource_StateField,
		TaskCompletionSource_Constructor,
		TaskCompletionSource_SetResult,
		TaskCompletionSource_SetException,
		TaskCompletionSource_Task_get,

		AsyncAction,

		IThrowable,
		IThrowable_getMessage,
		IThrowable_getStackTrace,
		IThrowable_setStackTrace,

		IDisposable,
		IDisposable_Dispose,

		IPrintable,
		IPrintable_ToString,

		IEnumerable,
		IEnumerable_GetEnumerator,

		IEnumerator,
		IEnumerator_MoveNext,
		IEnumerator_Current_get,

		IIndexable,

		IHashable,
		IHashable_GetHashCode,

		IComparable,
		IComparable_CompareTo,

		RangeEnumerable,
		RangeEnumerable_FromField,
		RangeEnumerable_ToField,
		RangeEnumerable_CurrentField,
		RangeEnumerable_MoveNext,
		RangeEnumerable_Current_get,

		RuntimeException,
		RuntimeException_MessageField,
		RuntimeException_StackTraceField,

		UndefinedBehaviour,
		UndefinedBehaviour_MessageField,
		UndefinedBehaviour_StackTraceField,

		NullReferenceException,
		IndexOutOfRangeException,
		DivideByZeroException,
		OverflowException,
		InvalidCastException,
		InvalidOperationException,
		ArgumentException,
		ArgumentNullException,
		ArgumentOutOfRangeException,
		NotSupportedException,
		ObjectDisposedException,
		FormatException,

		Count
	};
}
