// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// test/installed_consumer/main.cpp
// ────────────────────────────────────────────────────────
#include "fls/connection.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <span>

int main() {
	const std::array<int16_t, 3>                 values {400, -200, 700};
	const std::array<fastlanes::MemoryColumn, 1> columns {{{"value", std::span<const int16_t>(values)}}};
	fastlanes::Connection                        writer;
	writer.read_memory(columns).inline_footer().to_fls("consumer.fls");
	fastlanes::Connection reader;
	auto                  table  = reader.read_fls("consumer.fls")->materialize();
	auto&                 group  = *table->m_rowgroups.at(0);
	const auto&           column = *std::get<fastlanes::up<fastlanes::col_i16>>(group.internal_rowgroup.at(0));
	if (group.n_tup != values.size() || !std::equal(values.begin(), values.end(), column.data.begin())) {
		return 1;
	}
	std::filesystem::remove("consumer.fls");
}
