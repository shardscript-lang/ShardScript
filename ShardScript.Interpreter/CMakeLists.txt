# cppdap backs the deferred Debug Adapter Protocol server (see VirtualMachine.hpp)
include("cmake/cppdap.cmake")

set(INTERPRETER_SOURCES
    ShardScript.Interpreter.cpp
    StandardLibrary.cpp
    cli/CliParser.cpp
    interactive/CompletionContext.cpp
    interactive/CompletionEngine.cpp
    interactive/InputCompleteness.cpp
    interactive/InteractiveConsole.cpp
    project/GlobMatcher.cpp
    project/ProjectManifest.cpp
    utilities/impls/console.cpp
    utilities/impls/flag.cpp
    utilities/impls/glob.cpp
    utilities/impls/whereami.cpp
)

set(INTERPRETER_HEADERS
    StandardLibrary.hpp
    cli/CliOptions.hpp
    interactive/CompletionContext.hpp
    interactive/CompletionEngine.hpp
    interactive/InputCompleteness.hpp
    interactive/InteractiveConsole.hpp
    project/GlobMatcher.hpp
    project/ProjectManifest.hpp
    utilities/console.hpp
    utilities/flag.h
    utilities/glob.h
    utilities/whereami.h
)

set(INTERPRETER_RESOURCES)
if(WIN32 AND NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(INTERPRETER_RESOURCES "${CMAKE_CURRENT_SOURCE_DIR}/res/resources.rc")
endif()

add_executable(ShardScript.Interpreter
    ${INTERPRETER_SOURCES}
    ${INTERPRETER_HEADERS}
    ${INTERPRETER_RESOURCES}
    ${CPPDAP_SOURCES}
)

shard_configure_executable(ShardScript.Interpreter)
set_target_properties(ShardScript.Interpreter PROPERTIES
    OUTPUT_NAME "shard"
)

target_include_directories(ShardScript.Interpreter PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/res"
)
target_include_directories(ShardScript.Interpreter SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third-party/cpp-linenoise"
    "${CMAKE_CURRENT_SOURCE_DIR}/third-party/tomlplusplus"
    ${CPPDAP_INCLUDE_DIRS}
)
target_compile_definitions(ShardScript.Interpreter PRIVATE
    ${CPPDAP_DEFINES}
)

target_link_libraries(ShardScript.Interpreter PRIVATE
    ShardScript
    ${CPPDAP_LIBRARIES}
)
