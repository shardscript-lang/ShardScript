#pragma once

#include <shard/Definitions.hpp>
#include <shard/CompilationContext.hpp>

namespace shard
{
	using ShardLibDependencyInfo = shard_lib_dependency_info_t;
	using ShardLibMetadata = shard_lib_metadata_t;
}

#define SHARDLIB_GETMETADATA(metadata) SHARDLIB_EXTERN_C SHARDLIB_EXPORT void SHARDLIB_GETMETADATA_FUNCNAME(shard::ShardLibMetadata& metadata)
#define SHARDLIB_ENTRYPOINT(context)   SHARDLIB_EXTERN_C SHARDLIB_EXPORT void SHARDLIB_ENTRYPOINT_FUNCNAME(shard::CompilationContext& context)
