#include <gmt/Allocator.hpp>
#include <string_allocator.h>

#ifndef __EMSCRIPTEN__
	#include <uv.h>
#endif

#include <cstdint>
#include <cstdlib>

#if defined(__EMSCRIPTEN__) && !defined(SHARD_NO_MIMALLOC)
	#define SHARD_NO_MIMALLOC
#endif

#ifndef SHARD_NO_MIMALLOC
	#include <mimalloc.h>
#endif

static std::int32_t shard_ensure_allocators_replaced() noexcept
{
	static bool replaced = false;
	if (replaced)
		return 0;

#if !defined(SHARD_NO_MIMALLOC) && !defined(__EMSCRIPTEN__)
	uv_replace_allocator(mi_malloc, mi_realloc, mi_calloc, mi_free);
	rs::stringintern::replace_allocator(mi_malloc, mi_realloc, mi_calloc, mi_free);
#endif

	replaced = true;
	return 0;
}

static std::int32_t shard_replace_allocators_dummy = shard_ensure_allocators_replaced();

void* gmt::mem_alloc(std::size_t bytes)
{
#ifdef SHARD_NO_MIMALLOC
	return std::malloc(bytes);
#else
	return mi_malloc(bytes);
#endif
}

void* gmt::mem_alloc_aligned(std::size_t bytes, std::size_t alignment)
{
#ifdef SHARD_NO_MIMALLOC
	const std::size_t rounded = (bytes + alignment - 1) / alignment * alignment;
	return std::aligned_alloc(alignment, rounded);
#else
	return mi_malloc_aligned(bytes, alignment);
#endif
}

void* gmt::mem_calloc(std::size_t count, std::size_t bytes)
{
#ifdef SHARD_NO_MIMALLOC
	return std::calloc(count, bytes);
#else
	return mi_calloc(count, bytes);
#endif
}

void* gmt::mem_realloc(void* block, std::size_t bytes)
{
#ifdef SHARD_NO_MIMALLOC
	return std::realloc(block, bytes);
#else
	return mi_realloc(block, bytes);
#endif
}

void gmt::mem_free(void* ptr)
{
#ifdef SHARD_NO_MIMALLOC
	std::free(ptr);
#else
	mi_free(ptr);
#endif
}
