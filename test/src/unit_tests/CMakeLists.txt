# ────────────────────────────────────────────────────────
# |                      FastLanes                       |
# ────────────────────────────────────────────────────────
# test/src/unit_tests/CMakeLists.txt
# ────────────────────────────────────────────────────────
add_executable(unit_test
        csv_parser_trailing_delimiter_test.cpp
        alp_scratch_test.cpp
        parallel_encoder_test.cpp
        csv_reader_test.cpp
        double_test.cpp
        json_test.cpp
        decimal_test.cpp
        parse_integer_test.cpp
        parse_timestamp_test.cpp
        parse_timestamp_12hour_test.cpp
        parse_timestamp_with_offset_test.cpp
        parse_timestamp_zulu_test.cpp
        sampling_layout_test.cpp
        validitymask.cpp
)

target_link_libraries(unit_test
        PRIVATE
        gtest_main     # GoogleTest’s main first
        FastLanes      # your library second
        fls_alp_primitive
        msvc_heap_guard
)
if (FLS_BUILD_SHARED_LIBS)
    # The ALP scratch test links the primitive directly and needs its private assertion helpers.
    target_sources(unit_test PRIVATE "${FastLanes_SOURCE_DIR}/src/common/assert.cpp")
endif ()
fls_msvc_test_setup(unit_test)

fls_enable_sanitizers(unit_test)

gtest_discover_tests(            # single call with extended timeout
        unit_test
        DISCOVERY_MODE PRE_TEST      # enumerate at ctest time, not as a post-link build step
        DISCOVERY_TIMEOUT 600        # seconds; sanitized Debug binaries start slowly on CI runners
        WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
)
