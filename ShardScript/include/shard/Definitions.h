#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>

// ---- export / visibility macros --------------------------------------------

#if defined(SHARDSCRIPT_STATIC)
	#define SHARD_API
#elif defined(_WIN32) || defined(_MSC_VER) || defined(__MINGW32__) || defined(__MINGW64__) || defined(__CYGWIN__)
	#ifdef SHARD_API_EXPORT
		#define SHARD_API __declspec(dllexport)
	#else
		#define SHARD_API __declspec(dllimport)
	#endif
#elif defined(__GNUC__) || defined(__clang__)
	#define SHARD_API __attribute__((visibility("default")))
#else
	#define SHARD_API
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

// ---- stringification macros ------------------------------------------------

#define SHARD_STRINGIFY_IMPL(x) #x
#define SHARD_STRINGIFY(x) SHARD_STRINGIFY_IMPL(x)

// ---- version packing macros ------------------------------------------------

#define SHARD_VERSION_PACK(release, major, minor) \
	((int64_t)(                                   \
	    (((uint64_t)((uint16_t)(release))) << 32) \
	    | (((uint64_t)((uint16_t)(major))) << 16) \
	    | ((uint64_t)((uint16_t)(minor))))        \
	)

#define SHARD_VERSION_RELEASE(packed) \
	((int16_t)((((uint64_t)(packed)) >> 32) & 0xFFFFU))

#define SHARD_VERSION_MAJOR(packed) \
	((int16_t)((((uint64_t)(packed)) >> 16) & 0xFFFFU))

#define SHARD_VERSION_MINOR(packed) \
	((int16_t)(((uint64_t)(packed)) & 0xFFFFU))

// ---- version constants -----------------------------------------------------

#define SHARDSCRIPT_VERSION_RELEASE 0
#define SHARDSCRIPT_VERSION_MAJOR   7
#define SHARDSCRIPT_VERSION_MINOR   0

#define SHARDSCRIPT_VERSION_PACKED \
	SHARD_VERSION_PACK(SHARDSCRIPT_VERSION_RELEASE, SHARDSCRIPT_VERSION_MAJOR, SHARDSCRIPT_VERSION_MINOR)

#define SHARDSCRIPT_VERSION  "0.7.0"
#define SHARDSCRIPT_WVERSION L"0.7.0"

// ---- primitive typedefs ----------------------------------------------------

typedef void           shard_void_t;
typedef bool           shard_bool_t;
typedef uint8_t        shard_byte_t;
typedef int64_t        shard_int_t;
typedef size_t         shard_nint_t;
typedef double         shard_float_t;
typedef wchar_t        shard_char_t;
typedef const wchar_t* shard_string_t;

// ---- library metadata & entry point definitions ----------------------------

#define SHARDLIB_GETMETADATA_FUNCNAME ShardLib_GetMetadata
#define SHARDLIB_ENTRYPOINT_FUNCNAME  ShardLib_EntryPoint

#define SHARDLIB_GETMETADATA_FUNCNAME_STR SHARD_STRINGIFY(SHARDLIB_GETMETADATA_FUNCNAME)
#define SHARDLIB_ENTRYPOINT_FUNCNAME_STR  SHARD_STRINGIFY(SHARDLIB_ENTRYPOINT_FUNCNAME)

#ifdef __cplusplus
	#define SHARDLIB_EXTERN_C extern "C"
#else
	#define SHARDLIB_EXTERN_C
#endif

#if defined(_WIN32) || defined(__MINGW32__) || defined(__MINGW64__) || defined(__CYGWIN__)
	#define SHARDLIB_EXPORT __declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
	#define SHARDLIB_EXPORT __attribute__((visibility("default")))
#else
	#define SHARDLIB_EXPORT
#endif

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct shard_lib_dependency_info
{
	shard_string_t Name;
	shard_string_t VersionExpression;
} shard_lib_dependency_info_t;

typedef struct shard_lib_metadata
{
	shard_string_t Name;
	shard_string_t Description;
	shard_string_t Version;
	shard_string_t CoreVersion;
	const shard_lib_dependency_info_t* Dependencies;
	size_t DependenciesLength;
} shard_lib_metadata_t;

#ifdef __cplusplus
}
#endif
