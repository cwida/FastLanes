# ────────────────────────────────────────────────────────
# |                      FastLanes                       |
# ────────────────────────────────────────────────────────
# test/installed_consumer/CMakeLists.txt
# ────────────────────────────────────────────────────────
cmake_minimum_required(VERSION 3.20)
project(fastlanes_installed_consumer LANGUAGES CXX)
include("${FLS_TARGETS_FILE}")
add_executable(installed_consumer main.cpp)
target_link_libraries(installed_consumer PRIVATE FLS::FastLanes)
