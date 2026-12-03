// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// test/src/unit_tests/alp_scratch_test.cpp
// ────────────────────────────────────────────────────────
#include "alp/config.hpp"
#include "alp/encoder.hpp"
#include "alp/state.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <gtest/gtest.h>
#include <limits>

namespace {
TEST(AlpEncoderScratch, ExceptionPlaceholdersComeFromTheCurrentVector) {
	using Encoder = alp::encoder<float>;
	using State   = alp::state<float>;
	using Encoded = Encoder::ST;

	std::array<float, alp::config::VECTOR_SIZE>    input {};
	std::array<float, alp::config::VECTOR_SIZE>    exceptions {};
	std::array<uint16_t, alp::config::VECTOR_SIZE> exception_positions {};
	std::array<Encoded, alp::config::VECTOR_SIZE>  encoded {};
	State                                          state;
	state.exp = 0;
	state.fac = 0;

	// Seed a preceding call with a longer exception prefix.  Scratch contents
	// from that call must not influence the next vector.
	input.fill(std::numeric_limits<float>::infinity());
	Encoder::encode_simdized(
	    input.data(), exceptions.data(), exception_positions.data(), encoded.data(), state, nullptr);
	ASSERT_EQ(state.n_exceptions, alp::config::VECTOR_SIZE);

	input.fill(17.0F);
	constexpr uint16_t exception_count = 31U;
	std::fill_n(input.begin(), exception_count, std::numeric_limits<float>::infinity());
	Encoder::encode_simdized(
	    input.data(), exceptions.data(), exception_positions.data(), encoded.data(), state, nullptr);

	ASSERT_EQ(state.n_exceptions, exception_count);
	ASSERT_EQ(encoded[exception_count], Encoded {17});
	for (uint16_t index = 0; index < exception_count; ++index) {
		EXPECT_EQ(exception_positions[index], index);
		EXPECT_EQ(encoded[index], encoded[exception_count]);
	}
}

} // namespace
