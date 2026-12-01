// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/include/fls/io/file.hpp
// ────────────────────────────────────────────────────────
#ifndef FLS_IO_FILE_HPP
#define FLS_IO_FILE_HPP

#include "fls/api/api.hpp"
#include "fls/common/common.hpp"
#include "fls/std/filesystem.hpp"
#include "fls/std/string.hpp"
#include <mutex>
#include <span>

namespace fastlanes {
/*--------------------------------------------------------------------------------------------------------------------*/
class Buf;
/*--------------------------------------------------------------------------------------------------------------------*/

struct FileScatterReadTarget {
	void* data = nullptr;
	n_t   size = 0;
};

// One destination/file-offset pair for a discontiguous batched read. Unlike
// FileScatterReadTarget, adjacent entries do not imply contiguous source
// bytes.
struct FileRangeReadTarget {
	void*                                  data   = nullptr;
	n_t                                    offset = 0;
	n_t                                    size   = 0;
	std::span<const FileScatterReadTarget> scatter {};
};

class FLS_API File {
public:
	explicit File(const path& path);
	~File();
	File(const File&)            = delete;
	File& operator=(const File&) = delete;

public:
	// write to file_path
	void Write(const Buf& buf);
	// write to file_path
	void Read(Buf& buf);
	// write to file_path
	void Append(const Buf& buf);
	// Append
	void Append(const char* pointer, n_t size);
	//
	void ReadRange(Buf& buf, n_t offset, n_t size);
	//
	void ReadRange(void* dst, n_t offset, n_t size);
	//
	void ReadRangeUnchecked(void* dst, n_t offset, n_t size);
	// Read discontiguous file ranges into caller-provided storage.
	void ReadRangesUnchecked(std::span<const FileRangeReadTarget> targets);
	// Read one contiguous file range directly into multiple destination spans.
	// Counts successful nonempty OS reads (stream extractions on Windows).
	// Unchecked operations skip file-size validation. After an I/O error,
	// any destination may already contain a partial result.
	n_t ReadScatterUnchecked(std::span<const FileScatterReadTarget> targets, n_t offset);
	// get file size
	[[nodiscard]] n_t Size() const;

public:
	/// read from file_path and return string.
	static string read(const path& file_path);
	/// write to file_path
	static void write(const path& file_path, const string& dump);
	/// append to file_path
	static void append(const path& file_path, const string& dump);

private:
#if !defined(_WIN32)
	void open_read_handle();
#endif
	void close_read_handle();

private:
	path              m_path;
	up<std::ofstream> m_of_stream;
	std::mutex        m_read_mutex;
#if defined(_WIN32)
	up<std::ifstream> m_if_stream;
#else
	int m_fd = -1;
#endif
};
} // namespace fastlanes

#endif // FLS_IO_FILE_HPP
