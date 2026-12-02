// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// test/src/unit_tests/memory_table_test.cpp
// ────────────────────────────────────────────────────────
#include "fls/connection.hpp"
#include "fls/reader/table_reader.hpp"
#include "fls/table/memory_table.hpp"
#include "fls/table/rowgroup.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <gtest/gtest.h>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

TEST(MemoryTable, RejectsUnsafeUint64UnderDefaultCast) {
	const std::array<uint64_t, 2> values {
	    0,
	    static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) + 1U,
	};
	const std::array<fastlanes::MemoryColumn, 1> columns {
	    fastlanes::MemoryColumn {
	        "u64",
	        std::span<const uint64_t> {values},
	    },
	};

	fastlanes::Connection connection;

	EXPECT_THROW(connection.read_memory(columns), std::runtime_error);
}

TEST(MemoryTable, ForcedSchemaCannotBypassUnsignedRangeCheck) {
	fastlanes::Connection                        connection;
	std::array<uint64_t, 1>                      values {static_cast<uint64_t>(std::numeric_limits<int64_t>::max())};
	const std::array<fastlanes::MemoryColumn, 1> columns {{{"value", std::span<const uint64_t>(values)}}};
	connection.read_memory(columns);
	const auto* previous = &connection.get_table();
	++values.front();
	connection.force_schema({fastlanes::OperatorToken::EXP_UNCOMPRESSED_I64});
	EXPECT_THROW(connection.read_memory(columns), std::runtime_error);
	EXPECT_EQ(&connection.get_table(), previous);
}

void check_string_roundtrip(const std::vector<std::string>&                    values,
                            const std::vector<fastlanes::n_t>&                 groups,
                            const fastlanes::vector<fastlanes::OperatorToken>& schema) {
	const std::array<fastlanes::MemoryColumn, 1> columns {{{"text", std::span(values)}}};
	const auto                                   path =
	    std::filesystem::temp_directory_path() /
	    ("fls-string-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".fls");
	fastlanes::Connection writer;
	if (!schema.empty()) {
		writer.force_schema(schema);
	}
	writer.inline_footer().read_memory(columns, groups).to_fls(path);
	fastlanes::Connection reader;
	auto                  table = reader.read_fls(path)->materialize();
	size_t                row   = 0;
	for (const auto& group : table->m_rowgroups) {
		auto& column = *std::get<fastlanes::up<fastlanes::FLSStrColumn>>(group->internal_rowgroup.front());
		for (size_t i = 0; i < group->n_tup; ++i) {
			ASSERT_LT(row, values.size());
			EXPECT_EQ(std::string(reinterpret_cast<const char*>(column.str_p_arr[i]), column.length_arr[i]),
			          values[row++]);
			EXPECT_TRUE(column.null_map_arr.empty() || !column.null_map_arr[i]);
		}
	}
	EXPECT_EQ(row, values.size());
	std::filesystem::remove(path);
}

TEST(MemoryTable, EmptyStringsRoundTrip) {
	using Token = fastlanes::OperatorToken;
	const std::vector<std::vector<std::string>> inputs {
	    {{""}}, {"", "", ""}, {"one", "", "three", ""}, {"", "", "abc", ""}};
	for (const auto& values : inputs) {
		std::vector<fastlanes::n_t> groups {values.size()};
		if (values.size() > 1) {
			groups = {1, values.size() - 1};
		}
		check_string_roundtrip(values, groups, {});
		for (const auto token : {Token::EXP_UNCOMPRESSED_STR,
		                         Token::EXP_FSST,
		                         Token::EXP_FSST12,
		                         Token::EXP_FSST_DICT_STR_FFOR_U08,
		                         Token::EXP_FSST12_DICT_STR_FFOR_U08}) {
			SCOPED_TRACE(::testing::Message() << "rows=" << values.size() << " token=" << static_cast<int>(token));
			check_string_roundtrip(values, groups, {token});
		}
	}
}

TEST(MemoryTable, DictionaryBeyondInitialSegmentCapacityRoundTrips) {
	std::vector<std::string> values;
	for (unsigned i = 0; i < 96; ++i) {
		values.push_back(std::string(1024, static_cast<char>('a' + i % 26)) + std::to_string(i));
	}
	for (const auto token : {fastlanes::OperatorToken::EXP_FSST_DICT_STR_FFOR_U08,
	                         fastlanes::OperatorToken::EXP_FSST12_DICT_STR_FFOR_U08}) {
		check_string_roundtrip(values, {values.size()}, {token});
	}
}

TEST(MemoryTable, AcceptsUint16Columns) {
	const std::array<uint16_t, 3>                values {0, 1024, 65535};
	const std::array<fastlanes::MemoryColumn, 1> columns {
	    fastlanes::MemoryColumn {
	        "u16",
	        std::span<const uint16_t> {values},
	    },
	};

	fastlanes::Connection connection;

	EXPECT_NO_THROW(connection.read_memory(columns));
}

TEST(MemoryTable, UsesExplicitRowgroupTupleCounts) {
	const std::array<int32_t, 5>                 values {1, 2, 3, 4, 5};
	const std::array<fastlanes::MemoryColumn, 1> columns {
	    fastlanes::MemoryColumn {
	        "i32",
	        std::span<const int32_t> {values},
	    },
	};
	const std::array<fastlanes::n_t, 3> rowgroups {2, 1, 2};

	fastlanes::Connection connection;
	connection.read_memory(columns, rowgroups);

	const auto& table = connection.get_table();
	ASSERT_EQ(table.m_rowgroups.size(), rowgroups.size());
	for (size_t rowgroup_idx = 0; rowgroup_idx < rowgroups.size(); ++rowgroup_idx) {
		EXPECT_EQ(table.m_rowgroups[rowgroup_idx]->m_descriptor.m_n_tuples, rowgroups[rowgroup_idx]);
	}
}

TEST(MemoryTable, RejectsExplicitRowgroupTupleCountMismatch) {
	const std::array<int32_t, 3>                 values {1, 2, 3};
	const std::array<fastlanes::MemoryColumn, 1> columns {
	    fastlanes::MemoryColumn {
	        "i32",
	        std::span<const int32_t> {values},
	    },
	};
	const std::array<fastlanes::n_t, 2> rowgroups {1, 1};

	fastlanes::Connection connection;
	EXPECT_THROW(connection.read_memory(columns, rowgroups), std::runtime_error);
}

TEST(MemoryTable, InvalidSizesPreserveThePreviouslyLoadedTable) {
	const std::array<int32_t, 1>                 value {42};
	const std::array<fastlanes::MemoryColumn, 1> columns {{{"value", std::span<const int32_t>(value)}}};

	fastlanes::Connection connection;
	connection.read_memory(columns);
	const auto* original = &connection.get_table();

	connection.set_n_vectors_per_rowgroup(std::numeric_limits<fastlanes::n_t>::max());
	EXPECT_THROW(connection.read_memory(columns), std::overflow_error);
	connection.set_n_vectors_per_rowgroup(1);
	const std::array<fastlanes::n_t, 2> sizes {std::numeric_limits<fastlanes::n_t>::max(), 2};
	EXPECT_THROW(connection.read_memory(columns, sizes), std::runtime_error);
	EXPECT_EQ(&connection.get_table(), original);
}

TEST(MemoryTable, CopyFailurePreservesTableAndSchema) {
	const std::array<int32_t, 1>                      values {42};
	const std::array<fastlanes::MemoryColumn, 1>      original {{{"value", std::span(values)}}};
	const fastlanes::vector<fastlanes::OperatorToken> schema {fastlanes::OperatorToken::EXP_UNCOMPRESSED_I32};
	fastlanes::Connection                             connection;
	connection.force_schema(schema).read_memory(original);
	const auto*                                  previous = &connection.get_table();
	const std::array<std::string, 2>             strings {"valid",
                                              std::string(fastlanes::CFG::String::max_bytes_per_string + 1, 'x')};
	const std::array<fastlanes::MemoryColumn, 1> replacement {{{"s", std::span(strings)}}};
	const std::array<fastlanes::n_t, 2>          counts {1, 1};
	EXPECT_THROW(connection.read_memory(replacement, counts), std::runtime_error);
	EXPECT_EQ(&connection.get_table(), previous);
	EXPECT_EQ(connection.get_forced_schema(), schema);
	EXPECT_TRUE(connection.is_forced_schema());
}

TEST(MemoryTable, ReusesConnectionGroupingAndSchemaAcrossLoads) {
	const fastlanes::n_t                              rows = fastlanes::CFG::VEC_SZ + 1;
	const std::vector<int64_t>                        values(rows, 42);
	const std::array<fastlanes::MemoryColumn, 1>      columns {{{"value", std::span(values)}}};
	const fastlanes::vector<fastlanes::OperatorToken> schema {fastlanes::OperatorToken::EXP_UNCOMPRESSED_I64};
	fastlanes::Connection                             connection;
	connection.set_n_vectors_per_rowgroup(1).force_schema_pool(schema).read_memory(columns);
	ASSERT_EQ(connection.get_table().m_rowgroups.size(), 2U);
	ASSERT_TRUE(connection.is_forced_schema_pool());
	EXPECT_EQ(connection.get_forced_schema_pool(), schema);
	connection.force_schema(schema);
	const std::array<fastlanes::n_t, 1> layout {rows};
	connection.read_memory(columns, layout);
	ASSERT_EQ(connection.get_table().m_rowgroups.size(), 1U);
	EXPECT_EQ(connection.get_table().m_rowgroups.front()->n_tup, rows);
	connection.read_memory(columns);
	EXPECT_EQ(connection.get_table().m_rowgroups.size(), 2U);
	EXPECT_TRUE(connection.is_forced_schema());
	EXPECT_EQ(connection.get_forced_schema(), schema);
	EXPECT_TRUE(connection.is_forced_schema_pool());
	EXPECT_EQ(connection.get_forced_schema_pool(), schema);
}

TEST(MemoryTable, MissingNullMapRemainsValidBeyondLegacy64VectorBoundary) {
	constexpr size_t     row_count = 65U * fastlanes::CFG::VEC_SZ + 17U;
	std::vector<int16_t> values(row_count);
	for (size_t row = 0; row < values.size(); ++row) {
		values[row] = static_cast<int16_t>(static_cast<int>((row * 17U) % 257U) - 128);
	}
	const std::array<fastlanes::MemoryColumn, 1> columns {
	    fastlanes::MemoryColumn {
	        "i16",
	        std::span<const int16_t> {values},
	    },
	};
	const std::array<fastlanes::n_t, 1> rowgroups {row_count};
	fastlanes::Connection               writer;
	writer.set_n_vectors_per_rowgroup(66)
	    .force_schema({fastlanes::OperatorToken::EXP_FFOR_I16})
	    .read_memory(columns, rowgroups);
	ASSERT_EQ(writer.get_table().m_rowgroups.size(), 1U);
	const auto&            encoded_rowgroup = *writer.get_table().m_rowgroups.front();
	fastlanes::NullMapView null_map(encoded_rowgroup.internal_rowgroup.front());
	null_map.PointTo(0);
	const auto* first_zero_vector = null_map.NullMap();
	null_map.PointTo(64);
	const auto* boundary_zero_vector = null_map.NullMap();
	EXPECT_EQ(boundary_zero_vector, first_zero_vector);
	for (size_t row = 0; row < fastlanes::CFG::VEC_SZ; ++row) {
		ASSERT_EQ(boundary_zero_vector[row], 0U);
	}

	const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
	const auto path   = std::filesystem::temp_directory_path() /
	                  ("fastlanes_memory_table_large_rowgroup_" + std::to_string(suffix) + ".fls");
	writer.to_fls(path);

	fastlanes::Connection reader_connection;
	auto                  decoded = reader_connection.read_fls(path)->materialize();
	const auto&           decoded_column =
	    std::get<fastlanes::up<fastlanes::col_i16>>(decoded->GetRowgroup(0).internal_rowgroup.front());
	ASSERT_NE(decoded_column, nullptr);
	ASSERT_GE(decoded_column->data.size(), values.size());
	EXPECT_TRUE(std::equal(values.begin(), values.end(), decoded_column->data.begin()));

	std::filesystem::remove(path);
}

TEST(MemoryTable, DefaultWizardRoundTripsFastLensRowgroupBoundaries) {
	for (const fastlanes::n_t vectors : {64U, 128U, 256U}) {
		const fastlanes::n_t                large_group = vectors * fastlanes::CFG::VEC_SZ;
		const std::array<fastlanes::n_t, 2> groups {large_group, 3};
		std::vector<int16_t>                values(large_group + 3);
		for (size_t i = 0; i < values.size(); ++i)
			values[i] = static_cast<int16_t>(static_cast<int>(i % 29) + 1000);
		const std::array<fastlanes::MemoryColumn, 1> cols {{{"dct", std::span<const int16_t>(values)}}};
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		const auto file =
		    std::filesystem::temp_directory_path() / ("fls_default_large_" + std::to_string(stamp) + ".fls");
		fastlanes::Connection writer, reader;
		writer.set_n_vectors_per_rowgroup(vectors).read_memory(cols, groups).inline_footer().to_fls(file);
		auto table = reader.read_fls(file)->materialize();
		ASSERT_EQ(table->m_rowgroups.size(), 2U);
		size_t offset = 0;
		for (size_t i = 0; i < groups.size(); ++i) {
			const auto& group = *table->m_rowgroups[i];
			ASSERT_EQ(group.n_tup, groups[i]);
			const auto& actual = std::get<fastlanes::up<fastlanes::col_i16>>(group.internal_rowgroup.at(0))->data;
			ASSERT_GE(actual.size(), groups[i]);
			const auto expected = std::span(values).subspan(offset, groups[i]);
			EXPECT_TRUE(std::equal(expected.begin(), expected.end(), actual.begin()));
			offset += groups[i];
		}
		std::filesystem::remove(file);
	}
}

} // namespace
