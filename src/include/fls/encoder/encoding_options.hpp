// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/include/fls/encoder/encoding_options.hpp
// ────────────────────────────────────────────────────────
#ifndef FLS_ENCODER_ENCODING_OPTIONS_HPP
#define FLS_ENCODER_ENCODING_OPTIONS_HPP

#include "fls/api/api.hpp"
#include "fls/common/alias.hpp"

namespace fastlanes {

// Rowgroups are always written in input order.
struct FLS_API EncodingOptions {
	// A value of one preserves the historical single-threaded encoder path.
	n_t worker_count = 1;
};

struct FLS_API EncodingStats {

	n_t effective_worker_count = 0;
	n_t encoded_rowgroups      = 0;

	double preparation_wall_seconds  = 0.0;
	double encoding_wall_seconds     = 0.0;
	double finalization_wall_seconds = 0.0;
};

} // namespace fastlanes

#endif // FLS_ENCODER_ENCODING_OPTIONS_HPP
