// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/reader/table_reader.cpp
// ────────────────────────────────────────────────────────
#include "fls/reader/table_reader.hpp"
#include "fls/common/alias.hpp"
#include "fls/csv/csv.hpp"
#include "fls/encoder/materializer.hpp"
#include "fls/file/file_footer.hpp"
#include "fls/file/file_header.hpp"
#include "fls/footer/table_descriptor.hpp"
#include "fls/footer/table_descriptor_generated.h"
#include "fls/io/file.hpp"
#include "fls/io/read_source.hpp"
#include "fls/reader/rowgroup_reader.hpp"
#include "fls/std/filesystem.hpp"
#include "fls/std/string.hpp"
#include <filesystem>         // std::filesystem::path, exists, is_directory, is_regular_file
#include <flatbuffers/base.h> // flatbuffers::uoffset_t
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility> // std::move
#include <variant>

namespace fastlanes {

constexpr static auto const* TABLE_DESCRIPTOR_FILE_NAME {"table_descriptor.fbb"};

up<RowgroupReader> TableReader::get_rowgroup_reader(const n_t rowgroup_idx) const {
	const auto* groups = m_table_descriptor_handle->Get()->m_rowgroup_descriptors();
	if (!groups || rowgroup_idx >= groups->size()) {
		throw std::out_of_range("rowgroup index out of range");
	}
	const auto* rg         = groups->Get(static_cast<flatbuffers::uoffset_t>(rowgroup_idx));
	const auto  make_child = [&](const ReadSource& source) {
        auto child                = make_unique<RowgroupReader>(source, *rg, m_connection);
        child->m_descriptor_owner = m_table_descriptor_handle;
        return child;
	};
	if (const auto* file_path = std::get_if<path>(&m_input)) {
		File file(*file_path);
		return make_child(file);
	}
	return make_child(std::get<ReadSource>(m_input));
}

up<Table> TableReader::materialize() const {
	auto table_up = make_unique<Table>(m_connection);

	const TableDescriptor* td     = m_table_descriptor_handle->Get();
	const auto*            rg_vec = td->m_rowgroup_descriptors();
	if (!rg_vec) {
		return table_up;
	}
	const auto n_rgs = rg_vec->size();

	for (flatbuffers::uoffset_t i = 0; i < n_rgs; ++i) {
		auto rowgroup_up = get_rowgroup_reader(static_cast<n_t>(i))->materialize();
		table_up->m_rowgroups.push_back(std::move(rowgroup_up));
	}

	return table_up;
}

void TableReader::to_csv(const path& file_path) const {
	const TableDescriptor* td     = m_table_descriptor_handle->Get();
	const auto*            rg_vec = td->m_rowgroup_descriptors();
	if (!rg_vec) {
		return;
	}
	const auto n_rgs = rg_vec->size();

	for (flatbuffers::uoffset_t i = 0; i < n_rgs; ++i) {
		auto rowgroup_up = get_rowgroup_reader(static_cast<n_t>(i))->materialize();
		CSV::to_csv(file_path, *rowgroup_up, rowgroup_up->m_descriptor);
	}
}

void TableReader::to_csv(const string& file_path) const {
	to_csv(path(file_path));
}

void TableReader::to_csv(const char* file_path) const {
	to_csv(path(file_path));
}

TableReader::~TableReader() = default;

TableReader::TableReader(const path& file_path, Connection& connection)
    : m_connection(connection)
    , m_input(file_path) {
	File file(file_path);
	File external(file_path.parent_path() / TABLE_DESCRIPTOR_FILE_NAME);
	load_descriptor(file, ReadSource(external));
}

TableReader::TableReader(ReadSource source, Connection& connection, std::optional<ReadSource> external)
    : m_connection(connection)
    , m_input(source) {
	load_descriptor(source, external);
}

void TableReader::load_descriptor(const ReadSource& source, std::optional<ReadSource> external) {
	FileHeader header {};
	FileFooter footer {};
	if (!FileHeader::Load(header, source).success || !FileFooter::Load(footer, source).success) {
		throw std::runtime_error("invalid FastLanes header or footer");
	}
	if (header.settings.inline_footer) {
		m_table_descriptor_handle = std::make_shared<TableDescriptorHandle>(TableDescriptorHandle::FromSourceSlice(
		    source, footer.table_descriptor_offset, footer.table_descriptor_size));
	} else {
		if (!external) {
			throw std::invalid_argument("FastLanes input requires an external table descriptor");
		}
		m_table_descriptor_handle =
		    std::make_shared<TableDescriptorHandle>(TableDescriptorHandle::FromSource(*external));
	}
}

up<RowgroupReader> TableReader::operator[](const n_t rowgroup_idx) const {
	// Delegate to the helper to keep logic in one place
	return get_rowgroup_reader(rowgroup_idx);
}

} // namespace fastlanes
