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

		Version,
		Version_MajorField,
		Version_MinorField,
		Version_PatchField,
		Version_PrereleaseField,
		Version_BuildMetadataField,

		Action_1,
		Action_2,
		Action_3,
		Action_4,
		Action_5,
		Action_6,
		Action_7,
		Action_8,
		Action_9,
		Action_10,
		Action_11,
		Action_12,

		Func_0,
		Func_1,
		Func_2,
		Func_3,
		Func_4,
		Func_5,
		Func_6,
		Func_7,
		Func_8,
		Func_9,
		Func_10,
		Func_11,
		Func_12,

		Predicate_1,
		Predicate_2,
		Predicate_3,
		Predicate_4,
		Predicate_5,
		Predicate_6,
		Predicate_7,
		Predicate_8,
		Predicate_9,
		Predicate_10,
		Predicate_11,
		Predicate_12,

		IProgress,
		IProgress_Report,

		Progress,
		Progress_HandlerField,
		Progress_ValueField,
		Progress_T,
		ProgressT_HandlerField,

		StackTrace,
		StackFrame,

		Count
	};
}
