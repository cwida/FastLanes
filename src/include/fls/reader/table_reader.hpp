// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/include/fls/reader/table_reader.hpp
// ────────────────────────────────────────────────────────
#ifndef FLS_READER_TABLE_READER_HPP
#define FLS_READER_TABLE_READER_HPP

#include "fls/api/api.hpp"
#include "fls/common/alias.hpp"
#include "fls/footer/table_descriptor.hpp" // for TableDescriptorHandle (complete type needed for dllexport)
#include "fls/io/read_source.hpp"
#include "fls/std/filesystem.hpp"
#include "fls/std/string.hpp"
#include <optional>
#include <variant>

namespace fastlanes {
/*--------------------------------------------------------------------------------------------------------------------*/
class Connection;
class RowgroupReader;
class Table;
/*--------------------------------------------------------------------------------------------------------------------*/
class FLS_API TableReader {
public:
	explicit TableReader(const path& file_path, Connection& fls);

	// Borrows the source for subsequent rowgroup reads. Descriptor bytes are copied
	// during construction. The connection must outlive this reader and its children.
	TableReader(ReadSource source, Connection& fls, std::optional<ReadSource> external_descriptor = {});

	~TableReader();
	TableReader(const TableReader&)            = delete;
	TableReader& operator=(const TableReader&) = delete;
	TableReader(TableReader&&)                 = delete;
	TableReader& operator=(TableReader&&)      = delete;

public:
	up<RowgroupReader> operator[](n_t rowgroup_idx) const;
	//
	[[nodiscard]] up<RowgroupReader> get_rowgroup_reader(n_t rowgroup_idx) const;
	//
	[[nodiscard]] up<Table> materialize() const;
	// API: append to the existing csv.
	// write to the fle path
	void to_csv(const path& file_path) const;
	void to_csv(const string& file_path) const;
	void to_csv(const char* file_path) const;

private:
	void                           load_descriptor(const ReadSource& source, std::optional<ReadSource> external);
	sp<TableDescriptorHandle>      m_table_descriptor_handle;
	Connection&                    m_connection;
	std::variant<path, ReadSource> m_input;
};

} // namespace fastlanes

#endif
