cmake_minimum_required (VERSION 3.24)

set (CMAKE_EXPORT_COMPILE_COMMANDS ON)

project (casync
    LANGUAGES C
    VERSION 0.0.1)

################################################################################
# Options / Settings
################################################################################

if (CMAKE_SIZEOF_VOID_P EQUAL 8)
    set (CASYNC_ARCH "x86_64")
    if (WIN32)
        set (CASYNC_ABI "win64")
    else ()
        set (CASYNC_ABI "sysv64")
    endif ()
elseif (CMAKE_SIZEOF_VOID_P EQUAL 4)
    set (CASYNC_ARCH "i386")
    set (CASYNC_ABI "cdecl")
endif ()
if (WIN32)
    set (CASYNC_PLATFORM "win32")
else ()
    set (CASYNC_PLATFORM "posix")
endif ()
if (WIN32 AND NOT MINGW)
    set (CASYNC_ASSEMBLER "masm")
    set (CASYNC_ASM_EXT "asm")
else ()
    set (CASYNC_ASSEMBLER "gas")
    set (CASYNC_ASM_EXT "s")
endif ()

option (CASYNC_EXAMPLES "Build the example programs" ON)
option (CASYNC_TESTS "Build unit tests" ON)
set (CASYNC_ABI "${CASYNC_ABI}" CACHE STRING "Select the target ABI")
set (CASYNC_ARCH "${CASYNC_ARCH}" CACHE STRING "Select the target architecture")
set (CASYNC_ASSEMBLER "${CASYNC_ASSEMBLER}" CACHE STRING "Select the assembler")

set_property (CACHE CASYNC_ABI
    PROPERTY STRINGS "cdecl;sysv64;win64")
set_property (CACHE CASYNC_ARCH
    PROPERTY STRINGS "i386;x86_64")
set_property (CACHE CASYNC_ASSEMBLER
    PROPERTY STRINGS "gas;masm")

################################################################################
# casync library
################################################################################

set (CASYNC_STACK_IMPL "src/arch/stack_${CASYNC_ARCH}_${CASYNC_ABI}.c")
set (CASYNC_YIELD_IMPL "src/arch/yield_${CASYNC_ASSEMBLER}_${CASYNC_ARCH}_${CASYNC_ABI}.${CASYNC_ASM_EXT}")

message (STATUS "Using : ${CASYNC_STACK_IMPL}")
message (STATUS "Using : ${CASYNC_YIELD_IMPL}")
    
if (CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    enable_language (ASM_MASM)
else ()
    enable_language (ASM)
endif ()

add_library (casync-sources INTERFACE)
target_sources (casync-sources INTERFACE
    "src/casync.c"
    "src/sleep_${CASYNC_PLATFORM}.c"
    ${CASYNC_YIELD_IMPL}
    ${CASYNC_STACK_IMPL})
target_include_directories (casync-sources INTERFACE "include")
set_target_properties (casync-sources PROPERTIES C_STANDARD 90)

add_library (casync STATIC)
target_link_libraries (casync PUBLIC casync-sources)

if (CMAKE_C_COMPILER_ID STREQUAL "MSVC")
else ()
    target_compile_options (casync PUBLIC -W -Wall -Wextra -pedantic)
endif ()

################################################################################
# Tests
################################################################################

if (CASYNC_TESTS)
    enable_language (CXX)
    add_executable (tests
        "thirdparty/googletest/src/gtest-all.cc"
        "thirdparty/googletest/src/gmock-all.cc"
        "thirdparty/googletest/src/gmock_main.cc"
        "tests/helpers_${CASYNC_ASSEMBLER}_${CASYNC_ARCH}.${CASYNC_ASM_EXT}"
        "tests/test_gather.cpp"
        "tests/test_yield.cpp"
        "tests/test_result.cpp")
    target_include_directories (tests PRIVATE
        "thirdparty/googletest"
        "thirdparty/googletest/include"
        "thirdparty/jomock")
    target_link_libraries (tests PRIVATE casync-sources)
    if (CMAKE_C_COMPILER_ID STREQUAL "MSVC")
    else ()
        target_compile_options (tests PRIVATE
            # JoMock will overwrite 14 bytes on x86_64 platforms
            -fpatchable-function-entry=14)
    endif ()
endif ()

################################################################################
# Examples
################################################################################

if (CASYNC_EXAMPLES)
    add_executable (example1 "examples/example1.c")
    target_link_libraries (example1 PUBLIC casync)

    add_executable (example2 "examples/example2.c")
    target_link_libraries (example2 PUBLIC casync)

    add_executable (example3 "examples/example3.c")
    target_link_libraries (example3 PUBLIC casync)
    if (WIN32)
        target_link_libraries (example3 PUBLIC ws2_32)
    endif ()

    if (UNIX)  # Uses linux-specific stuff
        add_executable (example4 "examples/example4.c")
        target_link_libraries (example4 PUBLIC casync)
    endif ()

    if (UNIX)  # Uses libpulse and linux specific stuff
        add_executable (example5 "examples/example5.c")
        target_link_libraries (example5 PUBLIC casync z m pulse)
    endif ()
endif ()
