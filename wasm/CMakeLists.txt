add_executable(shardscript_wasm
    shard_wasm.cpp
)

target_link_libraries(shardscript_wasm PRIVATE
    ShardScript::ShardScript
)

set_target_properties(shardscript_wasm PROPERTIES
    OUTPUT_NAME "shardscript"
    SUFFIX ".mjs"
    RUNTIME_OUTPUT_DIRECTORY "${SHARD_OUTPUT_DIR}"
)

target_compile_options(shardscript_wasm PRIVATE
    -fwasm-exceptions
    $<$<CONFIG:Release>:-O2>
)

target_link_options(shardscript_wasm PRIVATE
    -fwasm-exceptions
    -sMODULARIZE=1
    -sEXPORT_ES6=1
    -sEXPORT_NAME=createShardScript
    -sENVIRONMENT=web,node
    -sALLOW_MEMORY_GROWTH=1
    -sINITIAL_MEMORY=33554432
    -sSTACK_SIZE=2097152
    -sNO_EXIT_RUNTIME=1
    -sFILESYSTEM=0
    "-sEXPORTED_RUNTIME_METHODS=[\"UTF8ToString\",\"stringToNewUTF8\",\"lengthBytesUTF8\"]"
    "-sEXPORTED_FUNCTIONS=[\"_malloc\",\"_free\",\"_shard_wasm_version\",\"_shard_wasm_reset_native_registry\",\"_shard_wasm_create_context\",\"_shard_wasm_destroy_context\",\"_shard_wasm_register_method\",\"_shard_wasm_parse_source\",\"_shard_wasm_analyze\",\"_shard_wasm_emit\",\"_shard_wasm_compile\",\"_shard_wasm_destroy_domain\",\"_shard_wasm_run\",\"_shard_wasm_get_diagnostics_json\",\"_shard_wasm_get_last_error\",\"_shard_wasm_get_domain_error\",\"_shard_wasm_get_stats_json\"]"
    $<$<CONFIG:Release>:-O2>
)
