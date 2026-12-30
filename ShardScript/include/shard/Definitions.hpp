#pragma once
#include <cstddef>
#include <cstdint>

#if defined(SHARDSCRIPT_STATIC)
	#define SHARD_API
#else
	#if defined(_WIN32) || defined(_MSC_VER) || defined(__MINGW32__) || defined(__MINGW64__)
		#ifdef SHARD_API_EXPORT
			#define SHARD_API __declspec(dllexport)
		#else
			#define SHARD_API __declspec(dllimport)
		#endif
	#elif defined(__GNUC__) || defined(__clang__)
		#define SHARD_API __attribute__((visibility("default")))
	#else
		#define SHARD_API
		#pragma warning Unknown dynamic link import/export semantics.
	#endif
#endif

#if defined(_MSC_VER)
	#define SHARD_FORCE_INLINE __forceinline inline
	#define SHARD_NOINLINE __declspec(noinline)
#elif defined(__GNUC__) || defined(__clang__)
	#define SHARD_FORCE_INLINE __attribute__((always_inline)) inline
	#define SHARD_NOINLINE __attribute__((noinline))
#else
	#define SHARD_FORCE_INLINE inline
	#define SHARD_NOINLINE
#endif

#if defined(_MSC_VER)
	using LibraryHandle = void*;
#elif defined(__GNUC__)
	#include <cstdlib>
	using LibraryHandle = void*;
#else
	using LibraryHandle = void*;
#endif

// ---- version packing macros ------------------------------------------------

#define SHARD_VERSION_PACK(release, major, minor) \
	(static_cast<std::int64_t>( \
		(static_cast<std::uint64_t>(static_cast<std::uint16_t>(release)) << 32) \
		| (static_cast<std::uint64_t>(static_cast<std::uint16_t>(major)) << 16) \
		| static_cast<std::uint64_t>(static_cast<std::uint16_t>(minor))))

#define SHARD_VERSION_RELEASE(packed) \
	(static_cast<std::int16_t>((static_cast<std::uint64_t>(packed) >> 32) & 0xFFFFU))

#define SHARD_VERSION_MAJOR(packed) \
	(static_cast<std::int16_t>((static_cast<std::uint64_t>(packed) >> 16) & 0xFFFFU))

#define SHARD_VERSION_MINOR(packed) \
	(static_cast<std::int16_t>(static_cast<std::uint64_t>(packed) & 0xFFFFU))

// ---- version constants -----------------------------------------------------

inline constexpr std::int16_t SHARDSCRIPT_VERSION_RELEASE = 0;
inline constexpr std::int16_t SHARDSCRIPT_VERSION_MAJOR = 7;
inline constexpr std::int16_t SHARDSCRIPT_VERSION_MINOR = 0;

inline constexpr std::int64_t SHARDSCRIPT_VERSION_PACKED = SHARD_VERSION_PACK(
	SHARDSCRIPT_VERSION_RELEASE,
	SHARDSCRIPT_VERSION_MAJOR,
	SHARDSCRIPT_VERSION_MINOR);

inline constexpr const char* SHARDSCRIPT_VERSION = "0.7.0";
inline constexpr const wchar_t* SHARDSCRIPT_WVERSION = L"0.7.0";

// ---- primitive typedefs ----------------------------------------------------

using shard_void_t = void;
using shard_bool_t = bool;
using shard_byte_t = std::uint8_t;
using shard_int_t = std::int64_t;
using shard_nint_t = std::size_t;
using shard_float_t = double;
using shard_char_t = wchar_t;
using shard_string_t = const wchar_t*;

#define SHARD_STRINGIFY_IMPL(x) #x
#define SHARD_STRINGIFY(x) SHARD_STRINGIFY_IMPL(x)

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
