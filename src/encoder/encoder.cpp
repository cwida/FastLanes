// ────────────────────────────────────────────────────────
// |                      FastLanes                       |
// ────────────────────────────────────────────────────────
// src/encoder/encoder.cpp
// ────────────────────────────────────────────────────────
#include "fls/encoder/encoder.hpp"
#include "fls/common/alias.hpp"                   // for up, n_t
#include "fls/connection.hpp"                     // for Connection
#include "fls/cor/lyt/buf.hpp"                    // for Buf
#include "fls/encoder/encoding_options.hpp"       // for EncodingOptions, EncodingStats
#include "fls/expression/expression_executor.hpp" // for ExprExecutor
#include "fls/expression/interpreter.hpp"         // for Interpreter
#include "fls/expression/physical_expression.hpp" // for PhysicalExpr
#include "fls/file/file_header.hpp"
#include "fls/footer/rowgroup_descriptor_generated.h"
#include "fls/footer/table_descriptor_generated.h"
#include "fls/io/file.hpp" // for File
#include "fls/std/filesystem.hpp"
#include "fls/std/vector.hpp"     // for vector
#include "fls/table/rowgroup.hpp" // for Rowgroup
#include "fls/table/table.hpp"
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <fls/io/io.hpp>
#include <memory> // for unique_ptr
#include <mutex>
#include <stdexcept>
#include <thread>

namespace fastlanes {

namespace {

struct RowgroupPayload {
	const Table&      table;
	TableDescriptorT& descriptor;

	void encode(n_t rowgroup_idx, Buf& buf) const {
		auto&       rowgroup_descriptor = descriptor.m_rowgroup_descriptors[rowgroup_idx];
		const auto& rowgroup            = *table.m_rowgroups[rowgroup_idx];

		vector<uint8_t> helper_buffer(sizeof(entry_point_t) * rowgroup_descriptor->m_n_vec);
		// write each column
		for (auto& column_descriptor : rowgroup_descriptor->m_column_descriptors) {

			// interpret
			InterpreterState state;
			auto             physical_expr_up =
			    Interpreter::Encoding::Interpret(*column_descriptor, rowgroup.internal_rowgroup, state);

			// execute the expression for each vector
			for (n_t vec_idx {0}; vec_idx < rowgroup_descriptor->m_n_vec; ++vec_idx) {
				physical_expr_up->PointTo(vec_idx);
				ExprExecutor::execute(*physical_expr_up, vec_idx);
			}

			physical_expr_up->Finalize();
			physical_expr_up->Flush(buf, *column_descriptor, helper_buffer.data());
		}
	}
};

void append_rowgroup(io& output, const Buf& payload, RowgroupDescriptorT& descriptor, n_t& offset) {
	IO::append(output, payload);
	descriptor.m_size   = payload.Size();
	descriptor.m_offset = offset;
	offset += descriptor.m_size;
}

// Each worker owns one payload slot. Its next rowgroup can start after the
// coordinator has appended the previous one. Only the coordinator writes offsets.
void encode_ordered(const RowgroupPayload& rowgroups, io& file, n_t workers, n_t& offset) {
	const auto& table      = rowgroups.table;
	auto&       descriptor = rowgroups.descriptor;
	struct Slot {
		Buf  payload;
		bool ready = false;
	};
	vector<Slot>            slots(workers);
	std::mutex              mutex;
	std::condition_variable cv;
	std::exception_ptr      error;
	auto                    cancel = [&] {
        std::lock_guard lock(mutex);
        if (!error) {
            error = std::current_exception();
        }
        cv.notify_all();
	};
	auto run = [&](n_t lane) {
		auto& slot = slots[lane];
		try {
			for (n_t i = lane; i < table.get_n_rowgroups(); i += workers) {
				std::unique_lock lock(mutex);
				cv.wait(lock, [&] { return error || !slot.ready; });
				if (error) {
					return;
				}
				lock.unlock();
				rowgroups.encode(i, slot.payload);
				lock.lock();
				slot.ready = true;
				cv.notify_all();
			}
		} catch (...) { cancel(); }
	};

	vector<std::thread> threads;
	threads.reserve(workers);
	try {
		for (n_t lane = 0; lane < workers; ++lane) {
			threads.emplace_back(run, lane);
		}
		auto next_slot = slots.begin();
		for (n_t i = 0; i < table.get_n_rowgroups(); ++i) {
			auto& slot = *next_slot;
			if (++next_slot == slots.end())
				next_slot = slots.begin();
			std::unique_lock lock(mutex);
			cv.wait(lock, [&] { return error || slot.ready; });
			if (error) {
				break;
			}
			lock.unlock();
			append_rowgroup(file, slot.payload, *descriptor.m_rowgroup_descriptors[i], offset);
			slot.payload.Reset();
			lock.lock();
			slot.ready = false;
			cv.notify_all();
		}
	} catch (...) { cancel(); }
	for (auto& thread : threads) {
		thread.join();
	}
	if (error) {
		std::rethrow_exception(error);
	}
}

} // namespace

void Encoder::encode(const Connection& connection, const path& path) {
	(void)encode(connection, path, {});
}

EncodingStats Encoder::encode(const Connection& connection, const path& file_path, const EncodingOptions& options) {
	if (options.worker_count == 0) {
		throw std::invalid_argument("worker_count must be positive");
	}
	const auto&   table      = *connection.m_table;
	auto&         descriptor = *connection.m_table_descriptor;
	EncodingStats stats;
	stats.encoded_rowgroups      = table.get_n_rowgroups();
	stats.effective_worker_count = std::min(options.worker_count, stats.encoded_rowgroups);
	io  output                   = make_unique<File>(file_path);
	n_t offset                   = sizeof(FileHeader);

	const RowgroupPayload rowgroups {table, descriptor};
	if (stats.effective_worker_count > 1) {
		encode_ordered(rowgroups, output, stats.effective_worker_count, offset);
	} else if (stats.encoded_rowgroups != 0) {
		Buf payload;
		for (n_t i = 0; i < stats.encoded_rowgroups; ++i) {
			auto& group = *descriptor.m_rowgroup_descriptors[i];
			rowgroups.encode(i, payload);
			append_rowgroup(output, payload, group, offset);
			payload.Reset();
		}
	}
	descriptor.m_table_binary_size = offset;
	return stats;
}
} // namespace fastlanes
