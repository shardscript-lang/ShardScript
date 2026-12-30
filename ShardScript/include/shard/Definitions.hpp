#pragma once
#include <shard/Definitions.hpp>

#include <cstddef>
#include <cstdint>

#if defined(_MSC_VER)
	using LibraryHandle = void*;

#elif defined(__GNUC__)
	#include <cstdlib>
	using LibraryHandle = void*;

#else
	using LibraryHandle = void*;

#endif

namespace shard
{
	/// <summary>
	/// Returns the running ShardScript corelib version packed into an int64
	/// (release in bits 32..47, major in bits 16..31, minor in bits 0..15).
	/// Unpack with SHARD_VERSION_RELEASE, SHARD_VERSION_MAJOR, and SHARD_VERSION_MINOR.
	/// </summary>
	SHARD_API std::int64_t get_corelib_version();

	/// <summary>
	/// Returns the running ShardScript corelib version as a wide string (e.g. L"0.7.0").
	/// </summary>
	SHARD_API shard_string_t get_corelib_version_string();
}
