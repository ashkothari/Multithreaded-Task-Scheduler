#pragma once

#include <filesystem>

namespace scheduler {

void run_scheduler_benchmark(const std::filesystem::path& model,
                             const std::filesystem::path& data_directory,
                             const std::filesystem::path& results_directory);

} // namespace scheduler
