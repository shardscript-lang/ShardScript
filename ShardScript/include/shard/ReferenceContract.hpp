#pragma once
#include <shard/Definitions.hpp>

namespace shard
{
	// How far a value handed to a native callee travels: BORROWED_REFERENCE read/mutate
	// only, INSTANCE_BOUNDED stored in the receiver, GLOBAL stored anywhere,
	// RETURNED_ALIAS not stored by the callee, but may be returned as an alias in the
	// call result so its escape follows the call result's escape. Managed code declares
	// nothing; the sink analysis infers these from the body.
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