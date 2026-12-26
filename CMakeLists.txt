cmake_minimum_required(VERSION 3.25)

project(ShardScript VERSION 0.7.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include("${CMAKE_CURRENT_SOURCE_DIR}/CMake/ShardScript.cmake")

# --- Build options ----------------------------------------------------------
option(ENABLE_ASAN "Enable AddressSanitizer" OFF)
option(SHARD_ENABLE_AVX2 "Compile x86-64 Release builds for AVX2" ON)
option(SHARD_ENABLE_LTO "Use link-time optimization in Release builds" ON)
option(SHARD_EXPORT_DEBUG_SYMBOLS "Extract debug symbols into separate .debug files on ELF platforms" OFF)
option(SHARD_PGO_GENERATE "Instrument Release builds to generate PGO profile data" OFF)
option(SHARD_BUILD_WASM "Build the WebAssembly playground bridge target" ${EMSCRIPTEN})
set(SHARD_PGO_DIR "${CMAKE_SOURCE_DIR}/out/perf/pgo-raw" CACHE PATH "Directory for PGO profile data (.profraw for Clang, .gcda for GCC)")
set(SHARD_PGO_PROFILE "" CACHE PATH "Profile data (.profdata for Clang, .gcda directory for GCC) used to optimize Release builds")

# --- Sanitizers -------------------------------------------------------------
# Applied globally so every module is instrumented: the collector lives in the core
# library and the native libraries are where most allocations happen, so instrumenting
# only the interpreter would miss exactly the bugs the sanitizer is here for.
if(ENABLE_ASAN)
    if(MSVC)
        add_compile_options(/fsanitize=address)

        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            # CMake drives lld-link directly, so the compiler driver cannot add the sanitizer
            # runtime: name it here and put its directory on the link search path.
            execute_process(
                COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
                OUTPUT_VARIABLE SHARD_ASAN_RESOURCE_DIR
                OUTPUT_STRIP_TRAILING_WHITESPACE)
            link_directories("${SHARD_ASAN_RESOURCE_DIR}/lib/windows")
            add_link_options(
                clang_rt.asan_dynamic_runtime_thunk-x86_64.lib
                clang_rt.asan_dynamic-x86_64.lib)
        endif()
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
endif()

# --- Diagnostics & baseline flags -------------------------------------------
if(MSVC)
    add_compile_options(/EHsc /W4)
    set(CMAKE_CXX_FLAGS_DEBUG "/Zi /Od")
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# --- Release tuning (AVX2, LTO, PGO) ----------------------------------------
if(SHARD_PGO_GENERATE AND SHARD_PGO_PROFILE)
    message(FATAL_ERROR "SHARD_PGO_GENERATE and SHARD_PGO_PROFILE cannot both be set")
endif()

if(SHARD_PGO_PROFILE)
    if(NOT IS_ABSOLUTE "${SHARD_PGO_PROFILE}")
        set(SHARD_PGO_PROFILE "${CMAKE_SOURCE_DIR}/${SHARD_PGO_PROFILE}")
    endif()
    if(NOT EXISTS "${SHARD_PGO_PROFILE}")
        message(FATAL_ERROR "SHARD_PGO_PROFILE does not exist: ${SHARD_PGO_PROFILE}")
    endif()
endif()

if(SHARD_ENABLE_AVX2 AND NOT EMSCRIPTEN AND (CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|x64)$" OR CMAKE_VS_PLATFORM_NAME STREQUAL "x64"))
    if(MSVC)
        add_compile_options(
            "$<$<CONFIG:Release>:/arch:AVX2>"
            "$<$<CONFIG:RelWithDebInfo>:/arch:AVX2>")
    else()
        add_compile_options(
            "$<$<CONFIG:Release>:-mavx2>"
            "$<$<CONFIG:RelWithDebInfo>:-mavx2>")
    endif()
endif()

if(SHARD_ENABLE_LTO AND NOT EMSCRIPTEN)
    if(MSVC)
        if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
            # clang-cl: link.exe cannot consume LLVM bitcode, so ThinLTO needs lld.
            add_compile_options(
                "$<$<CONFIG:Release>:-flto=thin>"
                "$<$<CONFIG:RelWithDebInfo>:-flto=thin>")
            add_link_options(
                "$<$<CONFIG:Release>:-fuse-ld=lld>"
                "$<$<CONFIG:RelWithDebInfo>:-fuse-ld=lld>")
        else()
            add_compile_options(
                "$<$<CONFIG:Release>:/GL>"
                "$<$<CONFIG:RelWithDebInfo>:/GL>")
            add_link_options(
                "$<$<CONFIG:Release>:/LTCG>"
                "$<$<CONFIG:RelWithDebInfo>:/LTCG>")
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(
            "$<$<CONFIG:Release>:-flto=thin>"
            "$<$<CONFIG:RelWithDebInfo>:-flto=thin>")
        add_link_options(
            "$<$<CONFIG:Release>:-flto=thin>"
            "$<$<CONFIG:RelWithDebInfo>:-flto=thin>"
            "$<$<CONFIG:Release>:-fuse-ld=lld>"
            "$<$<CONFIG:RelWithDebInfo>:-fuse-ld=lld>")
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(
            "$<$<CONFIG:Release>:-flto=auto>"
            "$<$<CONFIG:RelWithDebInfo>:-flto=auto>")
        add_link_options(
            "$<$<CONFIG:Release>:-flto=auto>"
            "$<$<CONFIG:RelWithDebInfo>:-flto=auto>")
    endif()
endif()

if(SHARD_PGO_GENERATE)
    if(NOT IS_ABSOLUTE "${SHARD_PGO_DIR}")
        set(SHARD_PGO_DIR "${CMAKE_SOURCE_DIR}/${SHARD_PGO_DIR}")
    endif()
    file(MAKE_DIRECTORY "${SHARD_PGO_DIR}")

    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(
            "$<$<CONFIG:Release>:-fprofile-generate=${SHARD_PGO_DIR}>"
            "$<$<CONFIG:Release>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:Release>:-fprofile-update=atomic>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-generate=${SHARD_PGO_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-update=atomic>")
        add_link_options(
            "$<$<CONFIG:Release>:-fprofile-generate=${SHARD_PGO_DIR}>"
            "$<$<CONFIG:Release>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-generate=${SHARD_PGO_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(
            "$<$<CONFIG:Release>:-fprofile-generate=${SHARD_PGO_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-generate=${SHARD_PGO_DIR}>")
        if(MSVC)
            # CMake drives lld-link directly, so add the LLVM profile runtime explicitly.
            execute_process(
                COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir
                OUTPUT_VARIABLE SHARD_PGO_RESOURCE_DIR
                OUTPUT_STRIP_TRAILING_WHITESPACE)
            link_directories("${SHARD_PGO_RESOURCE_DIR}/lib/windows")
            add_link_options(
                "$<$<CONFIG:Release>:clang_rt.profile-x86_64.lib>"
                "$<$<CONFIG:RelWithDebInfo>:clang_rt.profile-x86_64.lib>")
        else()
            add_link_options(
                "$<$<CONFIG:Release>:-fprofile-generate=${SHARD_PGO_DIR}>"
                "$<$<CONFIG:RelWithDebInfo>:-fprofile-generate=${SHARD_PGO_DIR}>")
        endif()
    endif()
endif()

if(SHARD_PGO_PROFILE)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options(
            "$<$<CONFIG:Release>:-fprofile-use=${SHARD_PGO_PROFILE}>"
            "$<$<CONFIG:Release>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:Release>:-fprofile-correction>"
            "$<$<CONFIG:Release>:-Wno-missing-profile>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-use=${SHARD_PGO_PROFILE}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-correction>"
            "$<$<CONFIG:RelWithDebInfo>:-Wno-missing-profile>")
        add_link_options(
            "$<$<CONFIG:Release>:-fprofile-use=${SHARD_PGO_PROFILE}>"
            "$<$<CONFIG:Release>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:Release>:-fprofile-correction>"
            "$<$<CONFIG:Release>:-Wno-missing-profile>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-use=${SHARD_PGO_PROFILE}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-prefix-path=${CMAKE_BINARY_DIR}>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-correction>"
            "$<$<CONFIG:RelWithDebInfo>:-Wno-missing-profile>")
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options(
            "$<$<CONFIG:Release>:-fprofile-use=${SHARD_PGO_PROFILE}>"
            "$<$<CONFIG:Release>:-Wno-profile-instr-unprofiled>"
            "$<$<CONFIG:Release>:-Wno-profile-instr-out-of-date>"
            "$<$<CONFIG:RelWithDebInfo>:-fprofile-use=${SHARD_PGO_PROFILE}>"
            "$<$<CONFIG:RelWithDebInfo>:-Wno-profile-instr-unprofiled>"
            "$<$<CONFIG:RelWithDebInfo>:-Wno-profile-instr-out-of-date>")
    endif()
endif()

# --- Targets ----------------------------------------------------------------
add_subdirectory(ShardScript)
if(EMSCRIPTEN OR SHARD_BUILD_WASM)
    add_subdirectory(wasm)
else()
    add_subdirectory(ShardScript.Framework)
    add_subdirectory(ShardScript.Interpreter)
endif()
