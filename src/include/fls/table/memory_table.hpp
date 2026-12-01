// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/include/fls/table/memory_table.hpp
// ────────────────────────────────────────────────────────
#ifndef FLS_TABLE_MEMORY_TABLE_HPP
#define FLS_TABLE_MEMORY_TABLE_HPP

#include "fls/std/string.hpp"
#include <cstdint>
#include <span>
#include <variant>

namespace fastlanes {

using MemoryColumnData = std::variant<std::span<const int8_t>,
                                      std::span<const int16_t>,
                                      std::span<const int32_t>,
                                      std::span<const int64_t>,
                                      std::span<const uint8_t>,
                                      std::span<const uint16_t>,
                                      std::span<const uint32_t>,
                                      std::span<const uint64_t>,
                                      std::span<const float>,
                                      std::span<const double>,
                                      std::span<const string>>;

struct MemoryColumn {
	string           name;
	MemoryColumnData data;
};

} // namespace fastlanes

#endif // FLS_TABLE_MEMORY_TABLE_HPP
