option(SHARD_BUILD_FRAMEWORK "Build all Framework libraries" OFF)

option(SHARD_BUILD_MATHLIB "Build Mathlib framework library" OFF)
option(SHARD_BUILD_COLLECTIONS "Build Collections framework library" OFF)
option(SHARD_BUILD_LINQ "Build Linq framework library" OFF)
option(SHARD_BUILD_STREAMS "Build Streams framework library" OFF)
option(SHARD_BUILD_FILESYSTEM "Build FileSystem framework library" OFF)
option(SHARD_BUILD_SOCKETS "Build Sockets framework library" OFF)
option(SHARD_BUILD_HTTP "Build Http framework library" OFF)
option(SHARD_BUILD_REFLECTION "Build Reflection framework library" OFF)
option(SHARD_BUILD_STRINGS "Build Strings framework library" OFF)
option(SHARD_BUILD_ENVIRONMENT "Build Environment framework library" OFF)

if(DEFINED ENV{SHARD_BUILD_FRAMEWORK})
    set(SHARD_BUILD_FRAMEWORK ON)
endif()

if(SHARD_BUILD_FRAMEWORK)
    set(SHARD_BUILD_MATHLIB ON)
    set(SHARD_BUILD_COLLECTIONS ON)
    set(SHARD_BUILD_LINQ ON)
    set(SHARD_BUILD_STREAMS ON)
    set(SHARD_BUILD_FILESYSTEM ON)
    set(SHARD_BUILD_SOCKETS ON)
    set(SHARD_BUILD_HTTP ON)
    set(SHARD_BUILD_REFLECTION ON)
    set(SHARD_BUILD_STRINGS ON)
    set(SHARD_BUILD_ENVIRONMENT ON)
endif()

if(SHARD_BUILD_HTTP)
    set(SHARD_BUILD_STREAMS ON)
endif()

if(SHARD_BUILD_MATHLIB)
    add_subdirectory(Mathlib)
endif()

if(SHARD_BUILD_COLLECTIONS)
    add_subdirectory(Collections)
endif()

if(SHARD_BUILD_LINQ)
    add_subdirectory(Linq)
endif()

if(SHARD_BUILD_STREAMS)
    add_subdirectory(Streams)
endif()

if(SHARD_BUILD_FILESYSTEM)
    add_subdirectory(FileSystem)
endif()

if(SHARD_BUILD_SOCKETS)
    add_subdirectory(Sockets)
endif()

if(SHARD_BUILD_HTTP)
    add_subdirectory(Http)
endif()

if(SHARD_BUILD_REFLECTION)
    add_subdirectory(Reflection)
endif()

if(SHARD_BUILD_STRINGS)
    add_subdirectory(Strings)
endif()

if(SHARD_BUILD_ENVIRONMENT)
    add_subdirectory(Environment)
endif()
