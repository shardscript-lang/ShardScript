#pragma once
#include <shard/Definitions.hpp>

namespace shard
{
	/// <summary>
	/// Describes how far a value passed to a native callee may escape: read/mutate only,
	/// retained inside the receiver, stored globally, or returned as an alias in the call result.
	/// </summary>
	enum class EscapeContract
	{
		BORROWED_REFERENCE,
		INSTANCE_BOUNDED,
		GLOBAL,
		RETURNED_ALIAS,
	};

	inline constexpr EscapeContract ESC_BORROW = EscapeContract::BORROWED_REFERENCE;
	inline constexpr EscapeContract ESC_BOUNDED = EscapeContract::INSTANCE_BOUNDED;
	inline constexpr EscapeContract ESC_GLOBAL = EscapeContract::GLOBAL;
	inline constexpr EscapeContract ESC_RETURN_ALIAS = EscapeContract::RETURNED_ALIAS;
}
