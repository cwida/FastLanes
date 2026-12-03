// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// test/src/unit_tests/parallel_encoder_test.cpp
// ────────────────────────────────────────────────────────
#include "fls/connection.hpp"
#include "fls/cor/lyt/buf.hpp"
#include "fls/encoder/encoder.hpp"
#include "fls/table/rowgroup.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

class TemporaryDirectory {
public:
	explicit TemporaryDirectory(const std::string& label) {
		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		path = std::filesystem::temp_directory_path() / ("fastlanes_" + label + "_" + std::to_string(stamp));
		std::filesystem::create_directories(path);
	}

	~TemporaryDirectory() {
		std::error_code ec;
		std::filesystem::remove_all(path, ec);
	}

	TemporaryDirectory(const TemporaryDirectory&)            = delete;
	TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;

	std::filesystem::path path;
};

std::vector<uint8_t> read_bytes(const std::filesystem::path& path) {
	std::ifstream input(path, std::ios::binary);
	if (!input) {
		throw std::runtime_error("failed to open test artifact: " + path.string());
	}
	return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

// Read the same CSV through the public serial and parallel entry points.
// A one-vector group keeps worker reuse and ordering observable with small files.
class CsvInput {
public:
	CsvInput(const std::filesystem::path& root, size_t rows, bool mixed = false)
	    : directory(root / "input")
	    , row_count(rows) {
		std::filesystem::create_directories(directory);
		std::ofstream schema(directory / "schema.json");
		schema << R"({"columns":[{"name":"value","type":"FLS_I32"})";
		if (mixed) {
			schema << R"(,{"name":"floating","type":"FLS_DBL"},{"name":"text","type":"FLS_STR"})";
		}
		schema << "]}";
		std::ofstream csv(directory / "data.csv");
		for (size_t i = 0; i < rows; ++i) {
			csv << value(i);
			if (mixed) {
				csv << '|' << static_cast<double>(i % 701U) * 0.125 << "|text_" << i % 97U;
			}
			csv << '\n';
		}
	}

	static int32_t value(size_t row) {
		return static_cast<int32_t>(100000U + (row * 71U) % 112103U);
	}
	std::filesystem::path directory;
	size_t                row_count;
};

fastlanes::Config csv_config(bool inlined) {
	fastlanes::Config config;
	config.n_vector_per_rowgroup = 1;
	config.inline_footer         = inlined ? fastlanes::FLS_TRUE : fastlanes::FLS_FALSE;
	return config;
}

using Tokens = fastlanes::vector<fastlanes::OperatorToken>;

void write_csv(const CsvInput&               input,
               const std::filesystem::path&  output,
               std::optional<fastlanes::n_t> workers,
               bool                          inlined,
               const Tokens&                 schema = {}) {
	std::filesystem::create_directories(output.parent_path());
	fastlanes::Connection writer(csv_config(inlined));
	writer.read_csv(input.directory);
	if (!schema.empty()) {
		writer.force_schema(schema);
	}
	if (workers) {
		writer.to_fls(output, *workers);
	} else {
		writer.to_fls(output);
	}

	fastlanes::Connection reader;
	auto                  decoded    = reader.read_fls(output)->materialize();
	const auto            comparison = writer.get_table() == *decoded;
	EXPECT_TRUE(comparison.is_equal) << comparison.description;
	ASSERT_EQ(decoded->m_rowgroups.size(), input.row_count / fastlanes::CFG::VEC_SZ);
	size_t offset = 0;
	for (const auto& group : decoded->m_rowgroups) {
		EXPECT_EQ(group->n_tup, fastlanes::CFG::VEC_SZ);
		const auto& values = std::get<fastlanes::up<fastlanes::col_i32>>(group->internal_rowgroup.at(0))->data;
		for (size_t i = 0; i < group->n_tup; ++i) {
			EXPECT_EQ(values.at(i), CsvInput::value(offset + i));
		}
		offset += group->n_tup;
	}
	EXPECT_EQ(offset, input.row_count);
}

TEST(ParallelEncoder, DefaultWizardPreservesOrderAndSerialFileBytes) {
	TemporaryDirectory temp("parallel_csv_wizard");
	CsvInput           input(temp.path, 5 * fastlanes::CFG::VEC_SZ);
	for (bool inlined : {false, true}) {
		const auto root   = temp.path / (inlined ? "inline" : "external");
		const auto serial = root / "serial" / "data.fls";
		write_csv(input, serial, std::nullopt, inlined);
		for (fastlanes::n_t workers : {1U, 2U, 3U, 9U}) {
			const auto output = root / std::to_string(workers) / "data.fls";
			write_csv(input, output, workers, inlined);
			EXPECT_EQ(read_bytes(output), read_bytes(serial));
			if (!inlined) {
				EXPECT_EQ(read_bytes(output.parent_path() / "table_descriptor.fbb"),
				          read_bytes(serial.parent_path() / "table_descriptor.fbb"));
			}
		}
	}
}

TEST(ParallelEncoder, MixedColumnsAndConcurrentAlpMatchSerialAcrossRuns) {
	TemporaryDirectory temp("parallel_csv_alp");
	CsvInput           input(temp.path, 5 * fastlanes::CFG::VEC_SZ, true);
	using fastlanes::OperatorToken;
	const Tokens tokens {OperatorToken::EXP_FFOR_I32, OperatorToken::EXP_ALP_DBL, OperatorToken::EXP_UNCOMPRESSED_STR};
	const auto   serial = temp.path / "serial" / "data.fls";
	write_csv(input, serial, 1, true, tokens);
	for (size_t run = 0; run < 3; ++run) {
		const auto out = temp.path / std::to_string(run) / "data.fls";
		write_csv(input, out, 3, true, tokens);
		EXPECT_EQ(read_bytes(out), read_bytes(serial));
	}
}

TEST(ParallelEncoder, EmptyAndSingleGroupMatchSerialWithExcessWorkers) {
	for (size_t groups : {0U, 1U}) {
		TemporaryDirectory temp("parallel_csv_small");
		CsvInput           input(temp.path, groups * fastlanes::CFG::VEC_SZ);
		const auto         serial   = temp.path / "serial" / "data.fls";
		const auto         parallel = temp.path / "parallel" / "data.fls";
		write_csv(input, serial, 1, true);
		write_csv(input, parallel, 8, true);
		EXPECT_EQ(read_bytes(parallel), read_bytes(serial));
	}
}

TEST(ParallelEncoder, FullBorrowedPayloadBufferRejectsAppendWithoutChangingContents) {
	std::array<uint8_t, 1> storage {};
	fastlanes::Buf         payload(storage.size());
	const uint8_t          first = 17, next = 29;
	payload.Swap(storage.data());
	payload.Append(&first, sizeof(first));
	EXPECT_THROW(payload.Append(&next, sizeof(next)), std::exception);
	EXPECT_EQ(payload.data(), storage.data());
	ASSERT_EQ(payload.Size(), 1U);
	EXPECT_EQ(storage.front(), first);
}

TEST(ParallelEncoder, ZeroWorkersFailsBeforeCheckingInputOrOpeningOutput) {
	TemporaryDirectory    temp("parallel_invalid");
	fastlanes::Connection connection;
	EXPECT_THROW(connection.to_fls(temp.path / "invalid.fls", 0), std::invalid_argument);
	EXPECT_TRUE(std::filesystem::is_empty(temp.path));
}

TEST(ParallelEncoder, WorkerAndOutputErrorsJoinAllLanes) {
	TemporaryDirectory    temp("parallel_failure");
	CsvInput              input(temp.path, 4 * fastlanes::CFG::VEC_SZ);
	fastlanes::Connection invalid(csv_config(true));
	invalid.read_csv(input.directory).force_schema({fastlanes::OperatorToken::INVALID});
	EXPECT_THROW(invalid.to_fls(temp.path / "invalid.fls", 2), std::exception);
	fastlanes::Connection prepared(csv_config(true));
	prepared.read_csv(input.directory).to_fls(temp.path / "prepared.fls");
	EXPECT_THROW(fastlanes::Encoder::encode(prepared, temp.path, 2), std::runtime_error);
}

} // namespace
