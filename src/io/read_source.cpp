// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/io/read_source.cpp
// ────────────────────────────────────────────────────────
#include "fls/io/read_source.hpp"
#include "fls/common/alias.hpp"
#include "fls/cor/lyt/buf.hpp"
#include "fls/io/external_memory.hpp"
#include "fls/io/file.hpp"
#include <cstddef>
#include <cstring>
#include <span>
#include <stdexcept>
#include <variant>

namespace fastlanes {
namespace {
void check_range(n_t offset, n_t size, n_t available) {
	if (offset > available || size > available - offset) {
		throw std::runtime_error("read range exceeds source size");
	}
}
} // namespace
ReadSource::ReadSource(File& file)
    : m_source(&file) {
}
ReadSource::ReadSource(std::span<const std::byte> bytes)
    : m_source(bytes) {
}
ReadSource::ReadSource(const ExternalMemory& memory)
    : ReadSource(std::span<const std::byte>(memory.GetSpan())) {
}

n_t ReadSource::Size() const {
	if (auto file = std::get_if<File*>(&m_source)) {
		return (*file)->Size();
	}
	return std::get<std::span<const std::byte>>(m_source).size();
}

void ReadSource::read_unchecked(void* dst, n_t offset, n_t size) const {
	if (size == 0) {
		return;
	}
	if (!dst) {
		throw std::invalid_argument("range read destination is null");
	}
	if (auto file = std::get_if<File*>(&m_source)) {
		(*file)->ReadRangeUnchecked(dst, offset, size);
	} else {
		std::memmove(dst, std::get<std::span<const std::byte>>(m_source).data() + offset, size);
	}
}

void ReadSource::ReadRange(void* dst, n_t offset, n_t size) const {
	check_range(offset, size, Size());
	read_unchecked(dst, offset, size);
}

void ReadSource::ReadRange(Buf& dst, n_t offset, n_t size) const {
	check_range(offset, size, Size());
	if (size > dst.Capacity()) {
		dst.Resize(size);
	}
	read_unchecked(dst.mutable_data(), offset, size);
	dst.SetSize(size);
}

} // namespace fastlanes
