#pragma once

#include "task.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace scheduler {

enum class WorkloadDistribution { balanced, long_heavy };

WorkResult run_workload(const Task& task);
void ensure_synthetic_files(const std::filesystem::path& directory,
                            std::uint64_t dataset_seed = 20261220);
std::vector<Task> make_mixed_workload_batch(const std::filesystem::path& directory,
                                            std::uint64_t seed = 20261220,
                                            WorkloadDistribution distribution = WorkloadDistribution::balanced);
std::vector<std::uint64_t> multiply_matrices(const std::vector<std::uint64_t>& left,
                                             const std::vector<std::uint64_t>& right,
                                             std::size_t dimension);
std::uint32_t crc32_file(const std::filesystem::path& file);

} // namespace scheduler
