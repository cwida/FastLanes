# ────────────────────────────────────────────────────────
# |                      FastLanes                       |
# ────────────────────────────────────────────────────────
# src/io/CMakeLists.txt
# ────────────────────────────────────────────────────────
add_library(fls_io
        OBJECT
        #[[]]
        external_memory.cpp
        file.cpp
        io.cpp
        read_source.cpp
        mmap.cpp
        s3.cpp
        socket.cpp
)

# Use the target toolchain to link the probe. macOS deployment targets use the
# exact positional fallback, including SDKs that only weak-link preadv.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(CheckCXXSymbolExists)
    check_cxx_symbol_exists(preadv "sys/uio.h" FLS_HAVE_PREADV)
    if (FLS_HAVE_PREADV)
        target_compile_definitions(fls_io PRIVATE FLS_HAVE_PREADV=1)
    endif ()
endif ()

set(FASTLANES_OBJECT_FILES
        ${FASTLANES_OBJECT_FILES} $<TARGET_OBJECTS:fls_io>
        PARENT_SCOPE)

if (FLS_ENABLE_IWYU)
    set_property(TARGET fls_io PROPERTY CXX_INCLUDE_WHAT_YOU_USE ${iwyu_path})
endif ()

target_link_libraries(fls_io
        PUBLIC
        FastLanes::headers
)
