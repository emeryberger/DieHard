cmake_minimum_required(VERSION 3.15)
project(DieHard LANGUAGES CXX)

#
# ─── OPTIONS ──────────────────────────────────────────────────────────
#

# Note: arm64e requires special entitlements and can cause issues on CI
set(CMAKE_OSX_ARCHITECTURES arm64 x86_64)

# By default, build both diehard (traditional) and dieharder
option(BUILD_DIEHARDER     "Enable building the DieHarder library"       FALSE)
option(BUILD_REPLICATED    "Enable building replicated variant of DieHarder" FALSE)
option(BUILD_SCALABLE      "Enable scalable multi-threaded design with per-thread heaps" TRUE)

# Use C++23 when available for std::unreachable(), [[assume]], etc.
# Fall back to C++20 for bit operations, [[likely]], etc.
option(USE_CXX23 "Use C++23 standard if available" ON)
if(USE_CXX23)
  # Check if compiler supports C++23
  include(CheckCXXCompilerFlag)
  check_cxx_compiler_flag("-std=c++23" COMPILER_SUPPORTS_CXX23)
  if(COMPILER_SUPPORTS_CXX23)
    set(CMAKE_CXX_STANDARD 23)
  else()
    set(CMAKE_CXX_STANDARD 20)
  endif()
else()
  set(CMAKE_CXX_STANDARD 20)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Enable Link Time Optimization for better cross-unit inlining
include(CheckIPOSupported)
check_ipo_supported(RESULT ipo_supported OUTPUT ipo_error)
if(ipo_supported)
  set(CMAKE_INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()

# Ensure that the compiler doesn't replace anything with malloc/free
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fvisibility=hidden -fno-builtin-malloc -fno-builtin-calloc -fno-builtin-realloc -fno-builtin-free")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fvisibility=hidden -fno-builtin-malloc -fno-builtin-calloc -fno-builtin-realloc -fno-builtin-free")

# Generate position-independent code; required for shared libraries on many platforms
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

#
# ─── INCLUDE DIRECTORIES ──────────────────────────────────────────────
#

include_directories(
  ${PROJECT_SOURCE_DIR}/src
  ${PROJECT_SOURCE_DIR}/src/include
  ${PROJECT_SOURCE_DIR}/src/include/layers
  ${PROJECT_SOURCE_DIR}/src/include/util
  ${PROJECT_SOURCE_DIR}/src/include/math
  ${PROJECT_SOURCE_DIR}/src/include/static
  ${PROJECT_SOURCE_DIR}/src/include/rng
  ${PROJECT_SOURCE_DIR}/src/include/hoard
  ${PROJECT_SOURCE_DIR}/src/include/superblocks
)

include(FetchContent)
FetchContent_Declare(
  Heap-Layers
  GIT_REPOSITORY https://github.com/emeryberger/Heap-Layers.git
  GIT_TAG        master
)
FetchContent_MakeAvailable(Heap-Layers)
include_directories(${heap-layers_SOURCE_DIR})


include(FetchContent)
FetchContent_Declare(
  printf
  GIT_REPOSITORY https://github.com/emeryberger/printf.git
  GIT_TAG        master
)
FetchContent_MakeAvailable(printf)
include_directories(${printf_SOURCE_DIR})

# alloc8 replaces the system allocator with DieHard, on every platform. It
# also provides the Linux version script, so new allocation functions are
# exported at the versions that programs ask for.
FetchContent_Declare(
  alloc8
  GIT_REPOSITORY https://github.com/emeryberger/alloc8.git
  GIT_TAG        main
)
FetchContent_MakeAvailable(alloc8)

# DieHard does not use alloc8's caller-return-address hint, which costs a
# thread-local store on every malloc and free.
add_definitions(-DALLOC8_NO_CALLER_RA)

# On macOS, tell alloc8 how to recognize DieHard's objects, so that it does not
# have to record each one.
add_definitions(-DALLOC8_XXOWNS_INLINE_HEADER=\"diehardownsinline.h\")

set(DIEHARD_SOURCES
  src/source/libdieharder.cpp
  ${printf_SOURCE_DIR}/printf.cpp
  ${ALLOC8_INTERPOSE_SOURCES}
)

set(CMAKE_BUILD_TYPE RelWithDebInfo)


#
# ─── DIEHARD LIBRARY (DIEHARD_DIEHARDER=0) ────────────────────────────
#

add_library(diehard SHARED ${DIEHARD_SOURCES})
add_library(diehard_static STATIC ${DIEHARD_SOURCES})
target_compile_definitions(diehard
  PRIVATE
    DIEHARD_DIEHARDER=0        # Original Makefile used 0 for DieHard
    DIEHARD_MULTITHREADED=1
    _REENTRANT=1
    $<$<BOOL:${BUILD_SCALABLE}>:DIEHARD_SCALABLE=1>
)
target_compile_definitions(diehard_static
  PRIVATE
    DIEHARD_DIEHARDER=0
    DIEHARD_MULTITHREADED=1
    _REENTRANT=1
    $<$<BOOL:${BUILD_SCALABLE}>:DIEHARD_SCALABLE=1>
)
# Link with pthread/dl on Unix-like systems; on Windows, CMake will adjust automatically
target_link_libraries(diehard PRIVATE alloc8::interpose pthread dl)
target_link_libraries(diehard_static PRIVATE alloc8::headers)
# Output the final library name as libdiehard.so/.dylib on most platforms
set_target_properties(diehard PROPERTIES
  OUTPUT_NAME "diehard"
)

#
# ─── DIEHARDER LIBRARY (DIEHARD_DIEHARDER=1) ─────────────────────────
#

if(BUILD_DIEHARDER)
  add_library(dieharder SHARED ${DIEHARD_SOURCES})
  add_library(dieharder_static STATIC ${DIEHARD_SOURCES})
  target_compile_definitions(dieharder
    PRIVATE
      DIEHARD_DIEHARDER=1
      DIEHARD_MULTITHREADED=1
      _REENTRANT=1
      $<$<BOOL:${BUILD_SCALABLE}>:DIEHARD_SCALABLE=1>
  )
  target_compile_definitions(dieharder_static
    PRIVATE
      DIEHARD_DIEHARDER=1
      DIEHARD_MULTITHREADED=1
      _REENTRANT=1
      $<$<BOOL:${BUILD_SCALABLE}>:DIEHARD_SCALABLE=1>
  )
  target_link_libraries(dieharder PRIVATE alloc8::interpose pthread dl)
  target_link_libraries(dieharder_static PRIVATE alloc8::headers)
  set_target_properties(dieharder PROPERTIES
    OUTPUT_NAME "dieharder"
  )
endif()

#
# ─── REPLICATED DIEHARDER (libdieharder_r) ───────────────────────────
#
# This is only built if requested and if BUILD_DIEHARDER is on.
#

if(BUILD_REPLICATED AND BUILD_DIEHARDER)
  set(REPLICATED_SRC replicated/replicated.cpp)
  add_library(dieharder_r SHARED ${DIEHARD_SOURCES} ${REPLICATED_SRC})
  target_compile_definitions(dieharder_r
    PRIVATE
      DIEHARD_DIEHARDER=1
      DIEHARD_MULTITHREADED=1
      DIEHARD_REPLICATED=1
      _REENTRANT=1
      $<$<BOOL:${BUILD_SCALABLE}>:DIEHARD_SCALABLE=1>
  )
  target_link_libraries(dieharder_r PRIVATE alloc8::interpose pthread dl)
  set_target_properties(dieharder_r PROPERTIES
    OUTPUT_NAME "dieharder_r"
  )
endif()

if (BUILD_DIEHARDER)
install(TARGETS diehard diehard_static dieharder dieharder_static
        LIBRARY DESTINATION lib
        ARCHIVE DESTINATION lib)
else()
install(TARGETS diehard diehard_static
        LIBRARY DESTINATION lib
        ARCHIVE DESTINATION lib)
endif()

# ─── TESTS ─────────────────────────────────────────────────────────────
#
option(BUILD_TESTS "Build tests" ON)
if(BUILD_TESTS)
  add_subdirectory(tests)
endif()

# ─── USAGE ────────────────────────────────────────────────────────────
#
# Typical usage:
#   mkdir build && cd build
#   cmake -DCMAKE_BUILD_TYPE=Release ..
#   cmake --build .
#
# If you wish to enable replicated mode:
#   cmake -DBUILD_REPLICATED=ON ..
#
# Scalable multi-threaded mode (per-thread heaps) is enabled by default.
# To disable it:
#   cmake -DBUILD_SCALABLE=OFF ..
#
# The scalable mode uses:
#   - Atomic bitmaps for lock-free allocation
#   - Per-thread heap instances (via ThreadSpecificHeap)
#   - Cross-thread free pool for objects freed by non-owner threads
#   - Object ownership tracking for efficient cross-thread free routing
#
# You now have libdiehard, optionally libdieharder, and optionally
# libdieharder_r, as shared libraries.
#
# For Debug builds:
#   cmake -DCMAKE_BUILD_TYPE=Debug ..
#
# Adjust flags, definitions, or compiler features above as needed.
#
# ──────────────────────────────────────────────────────────────────────
