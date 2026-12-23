#pragma once

#include <cstdint>

namespace shard
{
	class FuncCallState;
	class AsyncFuncCallState;

	using FuncHandler = void (*)(FuncCallState& state);
	using AsyncFuncHandler = void (*)(AsyncFuncCallState& state);

	using DirectFloat1Fn = double (*)(double);
	using DirectFloat2Fn = double (*)(double, double);
	using DirectFloat3Fn = double (*)(double, double, double);
	using DirectInt1Fn = std::int64_t (*)(std::int64_t);
	using DirectInt2Fn = std::int64_t (*)(std::int64_t, std::int64_t);
	using DirectInt3Fn = std::int64_t (*)(std::int64_t, std::int64_t, std::int64_t);
	using DirectFloatToIntFn = std::int64_t (*)(double);
	using DirectFloatToBoolFn = bool (*)(double);
	using DirectFloat2ToBoolFn = bool (*)(double, double);
	using DirectIntToBoolFn = bool (*)(std::int64_t);
}
