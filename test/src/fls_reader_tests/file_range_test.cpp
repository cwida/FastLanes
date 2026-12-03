// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// test/src/fls_reader_tests/file_range_test.cpp
// ────────────────────────────────────────────────────────
#include "data/test.hpp"
#include "flatbuffers/flatbuffer_builder.h"
#include "flatbuffers/verifier.h"
#include "fls/connection.hpp"
#include "fls/cor/lyt/buf.hpp"
#include "fls/footer/table_descriptor.hpp"
#include "fls/io/io.hpp"
#include "fls/io/read_source.hpp"
#include <array>
#include <chrono>
#include <cstring>
#include <fstream>
#include <gtest/gtest.h>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

namespace fastlanes {

TEST(ReadSourceTest, VerifiesDescriptorsBeyondTheDefaultTableBudget) {
	flatbuffers::FlatBufferBuilder                       builder;
	std::vector<flatbuffers::Offset<RowgroupDescriptor>> groups;
	const auto                                           count = flatbuffers::Verifier::Options {}.max_tables;
	groups.reserve(count);
	for (size_t i = 0; i < count; ++i) {
		groups.push_back(CreateRowgroupDescriptor(builder));
	}
	builder.Finish(CreateTableDescriptor(builder, builder.CreateVector(groups)));
	const auto*           data = builder.GetBufferPointer();
	flatbuffers::Verifier default_verifier(data, builder.GetSize());
	EXPECT_FALSE(VerifyTableDescriptorBuffer(default_verifier));
	vector<uint8_t> bytes(data, data + builder.GetSize());
	auto            handle = TableDescriptorHandle::FromBytes(bytes);
	ASSERT_EQ(handle->m_rowgroup_descriptors()->size(), count);
	bytes.at(0) = 0xff;
	EXPECT_THROW(TableDescriptorHandle::FromBytes(std::move(bytes)), std::runtime_error);
}

TEST(ReadSourceTest, FileAndMemoryShareCheckedRangeContract) {
	const path    filename(test_dataset::VALID_FLS);
	std::ifstream stream(filename, std::ios::binary);
	ASSERT_TRUE(stream);
	std::vector<char> bytes {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
	ASSERT_GE(bytes.size(), 9U);
	io file   = make_unique<File>(filename);
	io memory = make_unique<ExternalMemory>(std::as_writable_bytes(std::span(bytes)));
	{
		auto&                handle = *std::get<up<File>>(file);
		Buf                  buf(bytes.size());
		std::vector<uint8_t> dst(bytes.size() + 2, 0x7f);
		buf.Swap(dst.data() + 1);
		buf.SetSize(2);
		handle.ReadRange(buf, 3, 5);
		EXPECT_EQ(std::memcmp(dst.data() + 1, bytes.data() + 3, 5), 0);
		EXPECT_EQ(buf.Size(), 2U);
		handle.Read(buf);
		EXPECT_EQ(buf.data(), dst.data() + 1);
		EXPECT_EQ(buf.Size(), 2U);
		EXPECT_EQ(std::memcmp(dst.data() + 1, bytes.data(), bytes.size()), 0);
		EXPECT_EQ(dst.front(), 0x7f);
		EXPECT_EQ(dst.back(), 0x7f);
	}
	for (const io* input : {&file, &memory}) {
		EXPECT_EQ(IO::get_size(*input), bytes.size());
		Buf                  buf(bytes.size());
		std::vector<uint8_t> active(bytes.size() + 2, 0x7f);
		buf.Swap(active.data() + 1);
		buf.SetSize(2);
		IO::range_read(*input, buf, 3, 5);
		ASSERT_EQ(buf.Size(), 2U);
		EXPECT_EQ(buf.data(), active.data() + 1);
		EXPECT_EQ(std::memcmp(buf.data(), bytes.data() + 3, 5), 0);
		IO::read(*input, buf);
		EXPECT_EQ(buf.Size(), 2U);
		EXPECT_EQ(active.front(), 0x7f);
		EXPECT_EQ(active.back(), 0x7f);
		EXPECT_EQ(std::memcmp(buf.data(), bytes.data(), bytes.size()), 0);
		char dst {};
		IO::range_read(*input, &dst, 8, 1);
		EXPECT_EQ(dst, bytes[8]);
		EXPECT_THROW(IO::range_read(*input, &dst, bytes.size(), 1), std::runtime_error);
		EXPECT_THROW(IO::range_read(*input, &dst, 1, std::numeric_limits<n_t>::max()), std::runtime_error);
		EXPECT_THROW(IO::range_read(*input, nullptr, 0, 1), std::invalid_argument);
		EXPECT_NO_THROW(IO::range_read(*input, nullptr, bytes.size(), 0));
	}
	for (const auto source :
	     {ReadSource(*std::get<up<File>>(file)), ReadSource(*std::get<up<ExternalMemory>>(memory))}) {
		Buf owned(1);
		source.ReadRange(owned, 1, 8);
		ASSERT_EQ(owned.Size(), 8U);
		EXPECT_EQ(std::memcmp(owned.data(), bytes.data() + 1, 8), 0);
		Buf                    borrowed(4);
		std::array<uint8_t, 6> guards {9, 0, 0, 0, 0, 7};
		borrowed.Swap(guards.data() + 1);
		source.ReadRange(borrowed, 2, 4);
		EXPECT_EQ(borrowed.Size(), 4U);
		EXPECT_EQ(borrowed.data(), guards.data() + 1);
		EXPECT_THROW(source.ReadRange(borrowed, 0, 5), std::runtime_error);
		EXPECT_EQ(guards.front(), 9U);
		EXPECT_EQ(guards.back(), 7U);

		Buf   view(8);
		auto* owned_data = view.data();
		view.Swap(borrowed);
		ASSERT_EQ(view.Capacity(), borrowed.Capacity());
		source.ReadRange(view, 1, 4);
		EXPECT_THROW(source.ReadRange(view, 0, 5), std::runtime_error);
		EXPECT_EQ(view.Size(), 4U);
		EXPECT_EQ(view.data(), guards.data() + 1);
		EXPECT_EQ(std::memcmp(guards.data() + 1, bytes.data() + 1, 4), 0);
		EXPECT_EQ(guards.front(), 9U);
		EXPECT_EQ(guards.back(), 7U);
		view.Reset();
		EXPECT_EQ(view.Capacity(), 8U);
		EXPECT_EQ(view.data(), owned_data);
	}
}

namespace {
struct TempDirectory {
	path dir = fs::temp_directory_path() /
	           ("fls_read_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	TempDirectory() {
		fs::create_directory(dir);
	}
	~TempDirectory() {
		std::error_code ec;
		fs::remove_all(dir, ec);
	}
};
std::vector<char> bytes_from(const path& name) {
	std::ifstream input(name, std::ios::binary);
	return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
} // namespace

TEST(ReadSourceTest, SizeGrowthPartialEofAndSharedPositionalReads) {
	TempDirectory     temp;
	const auto        name = temp.dir / "data.bin";
	std::vector<char> data(2048);
	for (size_t i = 0; i < data.size(); ++i)
		data[i] = static_cast<char>(i % 251);
	std::ofstream(name, std::ios::binary).write(data.data(), 1024);
	File                                 file(name);
	char                                 direct {}, last {};
	std::array<char, 2>                  first {};
	std::array<FileScatterReadTarget, 2> scatter {{{first.data(), first.size()}, {&last, 1}}};
	std::array<FileRangeReadTarget, 2>   ranges {{{&direct, 8, 1}, {nullptr, 0, 3, scatter}}};
	file.ReadRangesUnchecked(ranges);
	EXPECT_EQ(direct, data[8]);
	EXPECT_EQ(first[0], data[0]);
	EXPECT_EQ(first[1], data[1]);
	EXPECT_EQ(last, data[2]);
	ranges[1].size = 4;
	EXPECT_THROW(file.ReadRangesUnchecked(ranges), std::invalid_argument);

	ASSERT_EQ(file.Size(), 1024U);
	std::array<char, 4>                      tail {0, 0, 7, 8};
	const std::array<FileRangeReadTarget, 1> end {{{tail.data(), 1022, 4}}};
	EXPECT_THROW(file.ReadRangesUnchecked(end), std::runtime_error);
	EXPECT_EQ(tail[0], data[1022]);
	EXPECT_EQ(tail[1], data[1023]);
	EXPECT_EQ(tail[2], 7);
	std::ofstream(name, std::ios::binary | std::ios::app).write(data.data() + 1024, 1024);
	ASSERT_EQ(file.Size(), 2048U);
	file.ReadRange(tail.data(), 1022, 4);
	EXPECT_EQ(std::memcmp(tail.data(), data.data() + 1022, 4), 0);
	EXPECT_THROW(file.ReadRangeUnchecked(tail.data(), std::numeric_limits<n_t>::max(), 1), std::overflow_error);
	std::vector<char>                  got(1400);
	std::vector<FileScatterReadTarget> parts;
	for (auto& c : got)
		parts.push_back({&c, 1});
	std::array<char, 256> other {};
	std::thread           reader([&] { file.ReadRange(other.data(), 7, other.size()); });
	auto                  count = file.ReadScatterUnchecked(parts, 13);
	reader.join();
	EXPECT_GT(count, 0U);
	EXPECT_EQ(std::memcmp(got.data(), data.data() + 13, got.size()), 0);
	EXPECT_EQ(std::memcmp(other.data(), data.data() + 7, other.size()), 0);
}

TEST(ReadSourceTest, ChildOwnsPayloadAndDescriptorAfterBorrowedSourcesExpire) {
	TempDirectory temp;
	const auto    csv_dir = temp.dir / "input";
	fs::create_directory(csv_dir);
	std::ofstream(csv_dir / "schema.json") << R"({"columns":[{"name":"value","type":"FLS_I32"}]})";
	{
		std::ofstream csv(csv_dir / "values.csv");
		for (size_t i = 0; i < 2 * CFG::VEC_SZ; ++i)
			csv << i << '\n';
	}
	for (bool inlined : {false, true}) {
		const auto name = temp.dir / (inlined ? "inline.fls" : "external.fls");
		Config     config;
		config.n_vector_per_rowgroup = 1;
		config.inline_footer         = inlined ? FLS_TRUE : FLS_FALSE;
		Connection writer(config), reader;
		writer.read_csv(csv_dir).to_fls(name);
		auto               file_reader = reader.read_fls(name);
		auto               expected    = file_reader->materialize();
		up<RowgroupReader> child;
		{
			const auto data = bytes_from(name);
			ReadSource source(std::as_bytes(std::span(data)));
			ASSERT_TRUE(reader.verify_fls(source).success);
			up<TableReader> table;
			if (inlined)
				table = reader.read_fls(source);
			else {
				EXPECT_THROW(reader.read_fls(source), std::invalid_argument);
				const auto desc = bytes_from(temp.dir / "table_descriptor.fbb");
				table           = reader.read_fls(source, ReadSource(std::as_bytes(std::span(desc))));
			}
			for (const auto* input : {file_reader.get(), table.get()}) {
				EXPECT_THROW((void)input->get_rowgroup_reader(2), std::out_of_range);
				EXPECT_THROW((void)(*input)[n_t {1} << 32], std::out_of_range);
			}
			auto from_memory = table->materialize();
			EXPECT_TRUE((*expected == *from_memory).is_equal);
			child = table->get_rowgroup_reader(1);
		}
		EXPECT_TRUE((expected->GetRowgroup(1) == *child->materialize()).is_equal);
	}
}
} // namespace fastlanes
