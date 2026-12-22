#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <filesystem>
#include <string>

namespace scheduler {

using Clock = std::chrono::steady_clock;
enum class SchedulingPolicy { fcfs, priority, smallest_input, ml_sjf };
enum class WorkloadType { text_processing, array_sorting, matrix_multiplication, file_checksum };

const char* workload_type_name(WorkloadType type) noexcept;
bool parse_workload_type(const std::string& name, WorkloadType& type) noexcept;

struct Task {
    std::uint64_t id{};
    std::string name;
    WorkloadType type{WorkloadType::text_processing};
    std::uint64_t input_size_bytes{};
    std::uint64_t dimension{};
    std::uint64_t random_seed{};
    std::filesystem::path input_path;
    std::string keyword;
    int priority{};
    std::uint64_t submission_sequence{};
    Clock::duration predicted_duration{};
    Clock::time_point arrival_time{};
    std::function<void()> work;
    std::function<bool()> failed;
};

struct WorkResult {
    std::uint64_t checksum{};
    std::size_t words{};
    std::size_t lines{};
    std::size_t keyword_matches{};
};

struct TaskMetrics {
    std::uint64_t id{};
    std::string name;
    WorkloadType type{WorkloadType::text_processing};
    std::uint64_t input_size_bytes{};
    std::uint64_t dimension{};
    std::size_t worker_id{};
    std::uint64_t submission_sequence{};
    Clock::time_point arrival_time{};
    Clock::time_point start_time{};
    Clock::time_point completion_time{};
    double predicted_ms{};
    double actual_ms{};
    double wait_ms{};
    double turnaround_ms{};
    bool succeeded{};
    std::string error;
};

} // namespace scheduler
