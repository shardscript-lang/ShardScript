# libffi v3.8.3 build integration (x86-64 and aarch64) for direct compilation into ShardScript core.
# Public ffi_* symbols and ffi_type_* globals are exported from libShardScript.

include(CheckIncludeFile)
include(CheckSymbolExists)
include(CheckTypeSize)

set(LIBFFI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third-party/libffi")
set(LIBFFI_VERSION "3.8.3")

set(LIBFFI_GEN_PRIVATE_DIR "${CMAKE_CURRENT_BINARY_DIR}/libffi/private")
file(MAKE_DIRECTORY "${LIBFFI_GEN_PRIVATE_DIR}")

# --- Target architecture detection ------------------------------------------
string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _libffi_arch)
if(_libffi_arch MATCHES "^(x86_64|amd64|x64)$" OR CMAKE_VS_PLATFORM_NAME STREQUAL "x64")
    set(_libffi_is_x64 TRUE)
elseif(_libffi_arch MATCHES "^(aarch64|arm64)$" OR CMAKE_VS_PLATFORM_NAME STREQUAL "ARM64")
    set(_libffi_is_arm64 TRUE)
else()
    message(FATAL_ERROR "libffi: unsupported architecture '${CMAKE_SYSTEM_PROCESSOR}' (only x86-64 and aarch64 are bundled)")
endif()

set(LIBFFI_IS_MSVC_CL FALSE)
if(MSVC AND NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
    set(LIBFFI_IS_MSVC_CL TRUE)
endif()

set(LIBFFI_ASM_SOURCES)
set(LIBFFI_ARCH_C_SOURCES)
unset(FFI_EXEC_TRAMPOLINE_TABLE)

if(WIN32)
    if(_libffi_is_x64)
        set(LIBFFI_TARGETDIR "x86")
        set(LIBFFI_ARCH_C_SOURCES "${LIBFFI_ROOT}/src/x86/ffiw64.c")
        if(LIBFFI_IS_MSVC_CL)
            set(LIBFFI_ASM_SOURCES "${LIBFFI_ROOT}/src/x86/win64_intel.S")
        else()
            set(LIBFFI_ASM_SOURCES "${LIBFFI_ROOT}/src/x86/win64.S")
            set(_libffi_clang_target "x86_64-pc-windows-msvc")
        endif()
    elseif(_libffi_is_arm64)
        set(LIBFFI_TARGETDIR "aarch64")
        set(LIBFFI_ARCH_C_SOURCES "${LIBFFI_ROOT}/src/aarch64/ffi.c")
        if(LIBFFI_IS_MSVC_CL)
            set(LIBFFI_ASM_SOURCES "${LIBFFI_ROOT}/src/aarch64/win64_armasm.S")
        else()
            set(LIBFFI_ASM_SOURCES "${LIBFFI_ROOT}/src/aarch64/sysv.S")
            set(_libffi_clang_target "aarch64-pc-windows-msvc")
        endif()
    endif()
else()
    if(_libffi_is_x64)
        set(LIBFFI_TARGETDIR "x86")
        set(LIBFFI_ARCH_C_SOURCES
            "${LIBFFI_ROOT}/src/x86/ffi64.c"
            "${LIBFFI_ROOT}/src/x86/ffiw64.c"
        )
        set(LIBFFI_ASM_SOURCES
            "${LIBFFI_ROOT}/src/x86/unix64.S"
            "${LIBFFI_ROOT}/src/x86/win64.S"
        )
    elseif(_libffi_is_arm64)
        set(LIBFFI_TARGETDIR "aarch64")
        set(LIBFFI_ARCH_C_SOURCES "${LIBFFI_ROOT}/src/aarch64/ffi.c")
        set(LIBFFI_ASM_SOURCES "${LIBFFI_ROOT}/src/aarch64/sysv.S")
        if(APPLE)
            set(FFI_EXEC_TRAMPOLINE_TABLE 1)
        endif()
    endif()
endif()

# --- Probe host types & headers for fficonfig.h -----------------------------
check_type_size("double" LIBFFI_SIZEOF_DOUBLE)
check_type_size("long double" LIBFFI_SIZEOF_LONG_DOUBLE)
set(LIBFFI_SIZEOF_SIZE_T "${CMAKE_SIZEOF_VOID_P}")

if(LIBFFI_SIZEOF_LONG_DOUBLE GREATER LIBFFI_SIZEOF_DOUBLE)
    set(HAVE_LONG_DOUBLE 1)
else()
    unset(HAVE_LONG_DOUBLE)
endif()

check_type_size("__int128_t" LIBFFI_SIZEOF_INT128)
if(LIBFFI_SIZEOF_INT128)
    set(HAVE_INT128 1)
else()
    unset(HAVE_INT128)
endif()

if(CMAKE_C_BYTE_ORDER STREQUAL "BIG_ENDIAN")
    set(WORDS_BIGENDIAN 1)
else()
    unset(WORDS_BIGENDIAN)
endif()

if(WIN32)
    unset(HAVE_ALLOCA_H)
    unset(HAVE_SYS_MEMFD_H)
    unset(HAVE_MEMFD_CREATE)
    unset(HAVE_MKOSTEMP)
    unset(HAVE_AS_CFI_PSEUDO_OP)
    unset(HAVE_AS_X86_PCREL)
    unset(HAVE_AS_X86_64_UNWIND_SECTION_TYPE)
    unset(HAVE_RO_EH_FRAME)
    unset(EH_FRAME_FLAGS)
    unset(HAVE_HIDDEN_VISIBILITY_ATTRIBUTE)
    unset(SYMBOL_UNDERSCORE)
    unset(FFI_MMAP_EXEC_WRIT)
    unset(FFI_EXEC_STATIC_TRAMP)
else()
    check_include_file("alloca.h" HAVE_ALLOCA_H)
    check_include_file("sys/memfd.h" HAVE_SYS_MEMFD_H)
    check_symbol_exists("memfd_create" "sys/mman.h" HAVE_MEMFD_CREATE)
    check_symbol_exists("mkostemp" "stdlib.h" HAVE_MKOSTEMP)

    set(HAVE_AS_CFI_PSEUDO_OP 1)
    set(HAVE_RO_EH_FRAME 1)
    set(EH_FRAME_FLAGS "a")
    set(HAVE_HIDDEN_VISIBILITY_ATTRIBUTE 1)

    if(_libffi_is_x64)
        set(HAVE_AS_X86_PCREL 1)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        if(_libffi_is_x64)
            set(HAVE_AS_X86_64_UNWIND_SECTION_TYPE 1)
        endif()
        set(FFI_EXEC_STATIC_TRAMP 1)
    elseif(APPLE)
        set(SYMBOL_UNDERSCORE 1)
        if(NOT FFI_EXEC_TRAMPOLINE_TABLE)
            set(FFI_MMAP_EXEC_WRIT 1)
        endif()
    elseif(CMAKE_SYSTEM_NAME MATCHES "FreeBSD|OpenBSD|DragonFly|Android")
        set(FFI_MMAP_EXEC_WRIT 1)
    endif()
endif()

# --- Generate fficonfig.h ---------------------------------------------------
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/fficonfig.h.in"
    "${LIBFFI_GEN_PRIVATE_DIR}/fficonfig.h"
    @ONLY
)

# --- Assemble target .S files cleanly without C/C++ LTO/warning flags -------
set(LIBFFI_ASM_OBJECTS)
set(_libffi_asm_dir "${CMAKE_CURRENT_BINARY_DIR}/libffi/asm")
file(MAKE_DIRECTORY "${_libffi_asm_dir}")

if(WIN32 AND MSVC)
    if(LIBFFI_IS_MSVC_CL)
        if(_libffi_is_x64)
            find_program(LIBFFI_MASM NAMES ml64 ml64.exe REQUIRED)
        else()
            find_program(LIBFFI_MASM NAMES armasm64 armasm64.exe REQUIRED)
        endif()
    else()
        # clang-cl: use the sibling clang driver to assemble GAS .S directly to COFF .obj.
        get_filename_component(_libffi_cc_dir "${CMAKE_C_COMPILER}" DIRECTORY)
        find_program(LIBFFI_CLANG_ASSEMBLER
            NAMES clang clang.exe
            HINTS "${_libffi_cc_dir}"
            NO_DEFAULT_PATH
        )
        if(NOT LIBFFI_CLANG_ASSEMBLER)
            find_program(LIBFFI_CLANG_ASSEMBLER NAMES clang clang.exe REQUIRED)
        endif()
    endif()
endif()

foreach(_asm_src IN LISTS LIBFFI_ASM_SOURCES)
    get_filename_component(_asm_name "${_asm_src}" NAME_WE)
    set(_asm_deps
        "${_asm_src}"
        "${LIBFFI_GEN_PRIVATE_DIR}/fficonfig.h"
        "${LIBFFI_ROOT}/include/ffi.h"
        "${LIBFFI_ROOT}/src/${LIBFFI_TARGETDIR}/ffitarget.h"
    )
    if(WIN32 AND MSVC)
        set(_asm_obj "${_libffi_asm_dir}/${_asm_name}.obj")
        if(LIBFFI_IS_MSVC_CL)
            set(_asm_preproc "${_libffi_asm_dir}/${_asm_name}.asm")
            if(_libffi_is_x64)
                add_custom_command(
                    OUTPUT "${_asm_obj}"
                    COMMAND "${CMAKE_C_COMPILER}"
                        /nologo /P /EP
                        "/Fi${_asm_preproc}"
                        "/I${LIBFFI_GEN_PRIVATE_DIR}"
                        "/I${LIBFFI_ROOT}/include"
                        "/I${LIBFFI_ROOT}/src/${LIBFFI_TARGETDIR}"
                        "${_asm_src}"
                    COMMAND "${LIBFFI_MASM}"
                        /nologo /c
                        "/Fo${_asm_obj}"
                        "${_asm_preproc}"
                    DEPENDS ${_asm_deps}
                    COMMENT "Assembling libffi ${_asm_name}.S (MASM)"
                    VERBATIM
                )
            else()
                add_custom_command(
                    OUTPUT "${_asm_obj}"
                    COMMAND "${CMAKE_C_COMPILER}"
                        /nologo /P /EP
                        "/Fi${_asm_preproc}"
                        "/I${LIBFFI_GEN_PRIVATE_DIR}"
                        "/I${LIBFFI_ROOT}/include"
                        "/I${LIBFFI_ROOT}/src/${LIBFFI_TARGETDIR}"
                        "${_asm_src}"
                    COMMAND "${LIBFFI_MASM}"
                        -nologo
                        -o "${_asm_obj}"
                        "${_asm_preproc}"
                    DEPENDS ${_asm_deps}
                    COMMENT "Assembling libffi ${_asm_name}.S (ARMASM64)"
                    VERBATIM
                )
            endif()
        else()
            add_custom_command(
                OUTPUT "${_asm_obj}"
                COMMAND "${LIBFFI_CLANG_ASSEMBLER}"
                    -target "${_libffi_clang_target}"
                    -c
                    -x assembler-with-cpp
                    "-I${LIBFFI_GEN_PRIVATE_DIR}"
                    "-I${LIBFFI_ROOT}/include"
                    "-I${LIBFFI_ROOT}/src/${LIBFFI_TARGETDIR}"
                    -o "${_asm_obj}"
                    "${_asm_src}"
                DEPENDS ${_asm_deps}
                COMMENT "Assembling libffi ${_asm_name}.S (clang)"
                VERBATIM
            )
        endif()
    else()
        set(_asm_obj "${_libffi_asm_dir}/${_asm_name}.o")
        set(_asm_extra_flags)
        if(NOT WIN32)
            list(APPEND _asm_extra_flags -fPIC)
        endif()
        add_custom_command(
            OUTPUT "${_asm_obj}"
            COMMAND "${CMAKE_C_COMPILER}"
                ${_asm_extra_flags}
                -c
                -x assembler-with-cpp
                "-I${LIBFFI_GEN_PRIVATE_DIR}"
                "-I${LIBFFI_ROOT}/include"
                "-I${LIBFFI_ROOT}/src/${LIBFFI_TARGETDIR}"
                -o "${_asm_obj}"
                "${_asm_src}"
            DEPENDS ${_asm_deps}
            COMMENT "Assembling libffi ${_asm_name}.S"
            VERBATIM
        )
    endif()

    set_source_files_properties("${_asm_obj}" PROPERTIES
        EXTERNAL_OBJECT TRUE
        GENERATED TRUE
    )
    list(APPEND LIBFFI_ASM_OBJECTS "${_asm_obj}")
endforeach()

# --- Exported CMake variables consumed by ShardScript/CMakeLists.txt --------
set(LIBFFI_C_SOURCES
    "${LIBFFI_ROOT}/src/prep_cif.c"
    "${LIBFFI_ROOT}/src/types.c"
    "${LIBFFI_ROOT}/src/raw_api.c"
    "${LIBFFI_ROOT}/src/java_raw_api.c"
    "${LIBFFI_ROOT}/src/closures.c"
    "${LIBFFI_ROOT}/src/tramp.c"
    ${LIBFFI_ARCH_C_SOURCES}
)

set(LIBFFI_SOURCES
    ${LIBFFI_C_SOURCES}
    ${LIBFFI_ASM_OBJECTS}
)

set(LIBFFI_DEFINES
    FFI_BUILDING_DLL
)

set(LIBFFI_PUBLIC_INCLUDE_DIRS
    "${LIBFFI_ROOT}/include"
)

set(LIBFFI_PRIVATE_INCLUDE_DIRS
    "${LIBFFI_GEN_PRIVATE_DIR}"
    "${LIBFFI_ROOT}/src/${LIBFFI_TARGETDIR}"
)
