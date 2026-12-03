// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/table/memory_table.cpp
// ────────────────────────────────────────────────────────
#include "fls/table/memory_table.hpp"
#include "fls/cfg/cfg.hpp"
#include "fls/common/alias.hpp"
#include "fls/connection.hpp"
#include "fls/footer/column_descriptor_generated.h"
#include "fls/footer/datatype_generated.h"
#include "fls/footer/footer_generated.h"
#include "fls/footer/rowgroup_descriptor_generated.h"
#include "fls/footer/rpn_generated.h"
#include "fls/footer/table_descriptor.hpp"
#include "fls/std/string.hpp"
#include "fls/table/rowgroup.hpp"
#include "fls/table/table.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <span>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace fastlanes {

namespace {

template <typename T>
constexpr DataType data_type_for();

template <>
constexpr DataType data_type_for<int8_t>() {
	return DataType::INT8;
}

template <>
constexpr DataType data_type_for<int16_t>() {
	return DataType::INT16;
}

template <>
constexpr DataType data_type_for<int32_t>() {
	return DataType::INT32;
}

template <>
constexpr DataType data_type_for<int64_t>() {
	return DataType::INT64;
}

template <>
constexpr DataType data_type_for<uint8_t>() {
	return DataType::UINT8;
}

template <>
constexpr DataType data_type_for<uint16_t>() {
	return DataType::UINT16;
}

template <>
constexpr DataType data_type_for<uint32_t>() {
	return DataType::UINT32;
}

template <>
constexpr DataType data_type_for<uint64_t>() {
	return DataType::UINT64;
}

template <>
constexpr DataType data_type_for<float>() {
	return DataType::FLOAT;
}

template <>
constexpr DataType data_type_for<double>() {
	return DataType::DOUBLE;
}

template <>
constexpr DataType data_type_for<string>() {
	return DataType::FLS_STR;
}

size_t column_size(const MemoryColumn& column) {
	return std::visit([](const auto span) { return span.size(); }, column.data);
}

DataType column_data_type(const MemoryColumn& column) {
	return std::visit(
	    [](const auto span) {
		    using SpanT = decltype(span);
		    using T     = std::remove_cv_t<typename SpanT::element_type>;
		    return data_type_for<T>();
	    },
	    column.data);
}

void validate_columns(std::span<const MemoryColumn> columns) {
	if (columns.empty()) {
		throw std::runtime_error("read_memory requires at least one column");
	}

	const auto n_rows = column_size(columns.front());
	for (size_t col_idx = 0; col_idx < columns.size(); ++col_idx) {
		const auto& column = columns[col_idx];
		if (column.name.empty()) {
			std::ostringstream msg;
			msg << "MemoryColumn " << col_idx << " has an empty name";
			throw std::runtime_error(msg.str());
		}
		const auto size = column_size(column);
		if (size != n_rows) {
			std::ostringstream msg;
			msg << "MemoryColumn '" << column.name << "' has " << size << " values; expected " << n_rows;
			throw std::runtime_error(msg.str());
		}
	}
}

void validate_uint64_range(std::span<const MemoryColumn> columns) {
	constexpr auto kMaxSafeUint64ForDefaultCast = static_cast<uint64_t>(std::numeric_limits<int64_t>::max());
	for (const auto& column : columns) {
		const auto* values = std::get_if<std::span<const uint64_t>>(&column.data);
		if (values == nullptr) {
			continue;
		}
		const auto unsafe = std::find_if(
		    values->begin(), values->end(), [](const uint64_t value) { return value > kMaxSafeUint64ForDefaultCast; });
		if (unsafe != values->end()) {
			std::ostringstream msg;
			msg << "MemoryColumn '" << column.name
			    << "' contains UINT64 values above INT64_MAX, which cannot be encoded losslessly.";
			throw std::runtime_error(msg.str());
		}
	}
}

std::unique_ptr<ColumnDescriptorT> make_column_descriptor(const MemoryColumn& column, const n_t idx) {
	auto descriptor          = std::make_unique<ColumnDescriptorT>();
	descriptor->idx          = idx;
	descriptor->name         = column.name;
	descriptor->data_type    = column_data_type(column);
	descriptor->encoding_rpn = std::make_unique<RPNT>();
	descriptor->max          = std::make_unique<BinaryValueT>();
	return descriptor;
}

std::unique_ptr<RowgroupDescriptorT> make_rowgroup_descriptor(std::span<const MemoryColumn> columns,
                                                              const n_t                     n_tuples) {
	auto descriptor        = std::make_unique<RowgroupDescriptorT>();
	descriptor->m_n_tuples = n_tuples;
	descriptor->m_n_vec    = (n_tuples + CFG::VEC_SZ - 1) / CFG::VEC_SZ;
	descriptor->m_size     = columns.size();
	descriptor->m_column_descriptors.reserve(columns.size());
	for (n_t col_idx = 0; col_idx < columns.size(); ++col_idx) {
		descriptor->m_column_descriptors.push_back(make_column_descriptor(columns[col_idx], col_idx));
	}
	return descriptor;
}

template <typename T>
void assign_typed_column(Rowgroup&          rowgroup,
                         const size_t       col_idx,
                         std::span<const T> values,
                         const size_t       padded_size) {
	auto* typed = std::get_if<up<TypedCol<T>>>(&rowgroup.internal_rowgroup[col_idx]);
	if (typed == nullptr || !*typed) {
		std::ostringstream msg;
		msg << "MemoryColumn " << col_idx << " could not be mapped to the requested FastLanes physical type";
		throw std::runtime_error(msg.str());
	}
	(*typed)->data.assign(values.begin(), values.end());
	if ((*typed)->data.empty() && padded_size != 0) {
		throw std::runtime_error("memory table cannot pad an empty rowgroup");
	}
	if ((*typed)->data.size() < padded_size) {
		(*typed)->data.resize(padded_size, (*typed)->data.back());
	}
}

void append_string(FLSStrColumn& column, const string& value) {
	static_assert(CFG::String::max_bytes_per_string <= std::numeric_limits<len_t>::max());
	if (value.size() > CFG::String::max_bytes_per_string) {
		std::ostringstream msg;
		msg << "Memory string value has " << value.size() << " bytes; maximum is " << CFG::String::max_bytes_per_string;
		throw std::runtime_error(msg.str());
	}

	if (column.byte_arr.size() > std::numeric_limits<ofs_t>::max() - value.size()) {
		throw std::overflow_error("memory string column exceeds the rowgroup offset range");
	}

	column.ofs_arr.push_back(static_cast<ofs_t>(column.byte_arr.size()));
	column.byte_arr.insert(column.byte_arr.end(), value.begin(), value.end());
	column.length_arr.push_back(static_cast<len_t>(value.size()));
	column.fsst_byte_arr.insert(column.fsst_byte_arr.end(), value.begin(), value.end());
	column.fsst_length_arr.push_back(static_cast<len_t>(value.size()));
	column.m_stats.maximum_n_bytes_p_value =
	    std::max<n_t>(column.m_stats.maximum_n_bytes_p_value, static_cast<n_t>(value.size()));
}

void assign_string_column(Rowgroup&               rowgroup,
                          const size_t            col_idx,
                          std::span<const string> values,
                          const size_t            padded_size) {
	auto* string_column = std::get_if<up<FLSStrColumn>>(&rowgroup.internal_rowgroup[col_idx]);
	if (string_column == nullptr || !*string_column) {
		std::ostringstream msg;
		msg << "MemoryColumn " << col_idx << " could not be mapped to the FastLanes string type";
		throw std::runtime_error(msg.str());
	}
	if (values.empty() && padded_size != 0) {
		throw std::runtime_error("memory table cannot pad an empty string rowgroup");
	}
	for (const auto& value : values) {
		append_string(**string_column, value);
	}
	for (size_t value_idx = values.size(); value_idx < padded_size; ++value_idx) {
		append_string(**string_column, values.back());
	}
}

void assign_column_slice(Rowgroup&           rowgroup,
                         const size_t        col_idx,
                         const MemoryColumn& column,
                         const size_t        offset,
                         const size_t        n,
                         const size_t        padded_size) {
	std::visit(
	    [&](const auto span) {
		    using SpanT = decltype(span);
		    using T     = std::remove_cv_t<typename SpanT::element_type>;
		    if constexpr (std::is_same_v<T, string>) {
			    assign_string_column(rowgroup, col_idx, span.subspan(offset, n), padded_size);
		    } else {
			    assign_typed_column<T>(rowgroup, col_idx, span.subspan(offset, n), padded_size);
		    }
	    },
	    column.data);
}

} // namespace

Connection& Connection::read_memory(std::span<const MemoryColumn> columns, std::span<const n_t> rowgroup_sizes) {
	validate_columns(columns);
	if (m_config->n_vector_per_rowgroup > std::numeric_limits<n_t>::max() / CFG::VEC_SZ) {
		throw std::overflow_error("memory table rowgroup capacity exceeds the supported range");
	}
	if (m_config->n_vector_per_rowgroup == 0) {
		throw std::runtime_error("n_vectors_per_rowgroup must be greater than zero");
	}

	const auto rowgroup_capacity = m_config->n_vector_per_rowgroup * CFG::VEC_SZ;
	const auto n_rows            = column_size(columns.front());
	if (!rowgroup_sizes.empty()) {
		n_t row_count_sum = 0;
		for (size_t rowgroup_idx = 0; rowgroup_idx < rowgroup_sizes.size(); ++rowgroup_idx) {
			const auto n_tuples = rowgroup_sizes[rowgroup_idx];
			if (n_tuples == 0) {
				std::ostringstream msg;
				msg << "rowgroup_sizes[" << rowgroup_idx << "] must be greater than zero";
				throw std::runtime_error(msg.str());
			}
			if (n_tuples > std::numeric_limits<n_t>::max() - (CFG::VEC_SZ - 1)) {
				throw std::overflow_error("explicit rowgroup is too large to pad");
			}
			if (n_tuples > n_rows - row_count_sum) {
				throw std::runtime_error("explicit rowgroup sizes exceed the number of input rows");
			}
			row_count_sum += n_tuples;
		}
		if (row_count_sum != n_rows) {
			std::ostringstream msg;
			msg << "rowgroup_sizes sum is " << row_count_sum << "; expected " << n_rows;
			throw std::runtime_error(msg.str());
		}
	}

	validate_uint64_range(columns);
	if (m_config->is_forced_schema && m_config->forced_schema.size() != columns.size()) {
		throw std::runtime_error("forced schema requires one token per memory column");
	}

	auto       loaded       = std::make_unique<Table>(*this);
	size_t     offset       = 0;
	const auto add_rowgroup = [&](const n_t n_this) {
		auto       desc        = make_rowgroup_descriptor(columns, n_this);
		const auto padded_size = desc->m_n_vec * CFG::VEC_SZ;
		auto       rg          = std::make_unique<Rowgroup>(*desc, *this, std::max(rowgroup_capacity, padded_size));

		for (size_t col_idx = 0; col_idx < columns.size(); ++col_idx) {
			assign_column_slice(*rg, col_idx, columns[col_idx], offset, n_this, padded_size);
		}
		loaded->m_rowgroups.push_back(std::move(rg));
		offset += n_this;
	};
	if (!rowgroup_sizes.empty()) {
		for (const auto n_this : rowgroup_sizes) {
			add_rowgroup(n_this);
		}
	} else {
		while (offset < n_rows) {
			add_rowgroup(std::min(rowgroup_capacity, static_cast<n_t>(n_rows - offset)));
		}
	}
	m_table_descriptor.reset();
	m_table = std::move(loaded);
	return *this;
}

} // namespace fastlanes
