// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// test/src/unit_tests/buffer_test.cpp
// ────────────────────────────────────────────────────────
#include "fls/cor/lyt/buf.hpp"
#include "fls/reader/segment.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>
#include <stdexcept>
#include <vector>

namespace fastlanes {

TEST(Buffer, GrowthPreservesRawWritesAndChecksBounds) {
	Buf                          buf(4);
	const std::array<uint8_t, 4> input {1, 2, 3, 4};
	std::copy(input.begin(), input.end(), buf.mutable_data());
	buf.Advance(1);
	buf.Resize(6);
	ASSERT_EQ(buf.Size(), 1U);
	EXPECT_TRUE(std::equal(input.begin(), input.end(), buf.data()));
	buf.Advance(3);
	buf.Append(buf.data(), input.size());
	ASSERT_EQ(buf.Size(), 8U);
	EXPECT_TRUE(std::equal(input.begin(), input.end(), buf.data() + 4));
	EXPECT_THROW(buf.Advance(std::numeric_limits<n_t>::max()), std::length_error);
	EXPECT_THROW(buf.Append(input.data(), std::numeric_limits<n_t>::max()), std::overflow_error);

	Buf borrowed(20);
	borrowed.Swap(buf);
	const auto remaining = buf.Capacity() - buf.Size();
	borrowed.Advance(remaining);
	EXPECT_THROW(borrowed.Append(input.data(), 1), std::runtime_error);
	EXPECT_EQ(borrowed.mutable_data(), buf.data());
	EXPECT_EQ(borrowed.Size(), buf.Capacity());
}

TEST(Buffer, SegmentGrowsWithinTheFileOffsetRange) {
	Segment segment;
	ASSERT_EQ(segment.buf->Capacity(), 64U * 1024U);
	const std::vector<uint8_t> payload(segment.buf->Capacity(), 0xab);
	segment.Flush(payload.data(), payload.size());
	segment.Flush(payload.data(), 1);
	ASSERT_EQ(segment.entry_points.size(), 2U);
	EXPECT_EQ(segment.entry_points.back(), payload.size() + 1);
	EXPECT_EQ(segment.buf->Size(), payload.size() + 1);
	EXPECT_TRUE(std::equal(payload.begin(), payload.end(), segment.buf->data()));
	EXPECT_THROW(segment.Flush(payload.data(), std::numeric_limits<entry_point_t>::max()), std::overflow_error);
	EXPECT_EQ(segment.entry_points.size(), 2U);
	EXPECT_EQ(segment.buf->Size(), payload.size() + 1);
}

} // namespace fastlanes
