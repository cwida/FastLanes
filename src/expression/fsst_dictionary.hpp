// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/expression/fsst_dictionary.hpp
// ────────────────────────────────────────────────────────
#ifndef FLS_EXPRESSION_FSST_DICTIONARY_HPP
#define FLS_EXPRESSION_FSST_DICTIONARY_HPP

#include "fls/common/alias.hpp"
#include "fls/common/assert.hpp"
#include "fls/common/bimap.hpp"
#include "fls/cor/lyt/buf.hpp"
#include <algorithm>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace fastlanes {

inline void prepare_fsst_dictionary(
    const BiMapFrequencyStr& dictionary, Buf& bytes, Buf& lengths, Buf& pointers, Buf& encoded, Buf& offsets) {
	constexpr n_t max_offset = std::numeric_limits<ofs_t>::max();
	const n_t     count      = dictionary.size();
	FLS_ASSERT_FALSE(dictionary.empty())
	if (count == 0) {
		throw std::invalid_argument("FSST dictionary must contain at least one entry");
	}
	if (count > max_offset / sizeof(ofs_t)) {
		throw std::overflow_error("FSST dictionary offsets exceed the FLS segment size");
	}

	n_t total = 0;
	for (n_t i = 0; i < count; ++i) {
		const auto length = dictionary.get_key(i).length;
		if (length > std::numeric_limits<n_t>::max() - total) {
			throw std::overflow_error("FSST dictionary size overflow");
		}
		total += length;
	}

	// Reserve all input bytes before retaining pointers, including a valid address for empty strings.
	bytes.Resize(std::max<n_t>(total, 1));
	lengths.Resize(count * sizeof(len_t));
	pointers.Resize(count * sizeof(uint8_t*));
	offsets.Resize((count + 1) * sizeof(ofs_t));
	// Both codecs can use two output bytes per input byte and need eight bytes of store headroom.
	// The compressed offsets written by the codecs are 32-bit.
	encoded.Resize(total > (max_offset - 8) / 2 ? max_offset : 2 * total + 8);
	for (n_t i = 0; i < count; ++i) {
		const auto value = dictionary.get_key(i);
		auto*      start = bytes.end();
		bytes.Append(value.p, value.length);
		lengths.Append(&value.length, sizeof(value.length));
		pointers.Append(&start, sizeof(start));
	}
}

} // namespace fastlanes

#endif // FLS_EXPRESSION_FSST_DICTIONARY_HPP
