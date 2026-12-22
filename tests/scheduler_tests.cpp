#include "predictor.h"
#include "scheduler.h"
#include "workloads.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <barrier>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::filesystem::path temp_path(const std::string& name) {
    return std::filesystem::temp_directory_path() / ("ml_scheduler_" + name);
}

void write_model(const std::filesystem::path& path) {
    std::ofstream output(path, std::ios::trunc);
    output << "workload_type,bias_ms,weight_ms_per_feature\n"
           << "text_processing,1,1\n"
           << "array_sorting,2,0.1\n"
           << "matrix_multiplication,3,0.01\n"
           << "file_checksum,4,0.5\n";
    require(static_cast<bool>(output), "failed to write test model");
}

std::vector<int> run_order(scheduler::SchedulingPolicy policy,
                           const std::filesystem::path& model_path,
                           const std::vector<std::pair<std::uint64_t, int>>& sizes_and_priorities) {
    scheduler::SchedulerConfig config;
    config.worker_count = 1;
    config.policy = policy;
    config.model_file = model_path;
    config.metrics_file.clear();
    config.start_paused = true;
    scheduler::Scheduler pool(config);
    std::vector<int> order;
    std::vector<std::future<void>> futures;
    for (std::size_t index = 0; index < sizes_and_priorities.size(); ++index) {
        scheduler::Task task;
        task.id = index + 1;
        task.name = "order";
        task.type = scheduler::WorkloadType::text_processing;
        task.input_size_bytes = sizes_and_priorities[index].first;
        task.priority = sizes_and_priorities[index].second;
        futures.push_back(pool.submit(task, [&, index] { order.push_back(static_cast<int>(index + 1)); }));
    }
    pool.start();
    pool.shutdown();
    pool.wait();
    for (auto& future : futures) future.get();
    return order;
}

void test_scheduler_lifecycle() {
    scheduler::SchedulerConfig config;
    config.worker_count = 3;
    config.metrics_file.clear();
    scheduler::Scheduler pool(config);
    std::atomic<int> calls{0};
    auto value = pool.submit("value", [] { return 42; });
    require(value.get() == 42, "future returned the wrong value");
    auto error = pool.submit("exception", []() -> int { throw std::runtime_error("expected exception"); });
    bool propagated = false;
    try { (void)error.get(); } catch (const std::runtime_error&) { propagated = true; }
    require(propagated, "future did not propagate task exception");

    std::vector<std::thread> producers;
    for (int producer = 0; producer < 4; ++producer) {
        producers.emplace_back([&] {
            for (int index = 0; index < 50; ++index)
                (void)pool.submit("producer-task", [&] { calls.fetch_add(1); });
        });
    }
    for (auto& producer : producers) producer.join();
    pool.shutdown();
    pool.shutdown();
    pool.wait();
    require(calls.load() == 200, "concurrent task submission did not execute exactly once");
    require(pool.metrics().size() == 202, "scheduler did not record one metric per accepted task");
    std::vector<std::uint64_t> task_ids;
    for (const auto& item : pool.metrics()) task_ids.push_back(item.id);
    std::sort(task_ids.begin(), task_ids.end());
    require(std::adjacent_find(task_ids.begin(), task_ids.end()) == task_ids.end(),
            "scheduler did not assign unique IDs to tasks without caller IDs");
    bool failure_recorded = false;
    for (const auto& item : pool.metrics()) if (item.name == "exception") failure_recorded = !item.succeeded;
    require(failure_recorded, "failed task was not represented in metrics");
    bool rejected = false;
    try { (void)pool.submit("after-shutdown", [] {}); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, "submission after shutdown was accepted");

    scheduler::SchedulerConfig id_config;
    id_config.worker_count = 1;
    id_config.metrics_file.clear();
    id_config.start_paused = true;
    scheduler::Scheduler id_pool(id_config);
    scheduler::Task explicit_id;
    explicit_id.id = 700;
    explicit_id.name = "explicit-id";
    auto accepted_id = id_pool.submit(explicit_id, [] { return 1; });
    bool duplicate_id_rejected = false;
    try { (void)id_pool.submit(explicit_id, [] { return 2; }); }
    catch (const std::invalid_argument&) { duplicate_id_rejected = true; }
    require(duplicate_id_rejected, "duplicate caller-provided task ID was accepted");
    id_pool.shutdown();
    id_pool.wait();
    require(accepted_id.get() == 1, "task with explicit ID did not complete");

    scheduler::SchedulerConfig empty_config;
    empty_config.worker_count = 1;
    empty_config.metrics_file.clear();
    scheduler::Scheduler empty(empty_config);
    empty.shutdown();
    empty.wait();
    require(empty.metrics().empty(), "empty queue shutdown created task metrics");

    scheduler::SchedulerConfig drain_config;
    drain_config.worker_count = 1;
    drain_config.metrics_file.clear();
    drain_config.start_paused = true;
    scheduler::Scheduler drain(drain_config);
    std::vector<std::future<int>> pending;
    for (int index = 0; index < 20; ++index)
        pending.push_back(drain.submit("pending", [index] { return index; }));
    drain.shutdown(); // shutdown releases the pause and drains already accepted work
    drain.wait();
    for (int index = 0; index < 20; ++index)
        require(pending[static_cast<std::size_t>(index)].get() == index, "shutdown lost an accepted task");

    scheduler::SchedulerConfig invalid;
    invalid.worker_count = 0;
    invalid.metrics_file.clear();
    bool rejected_zero_workers = false;
    try { scheduler::Scheduler bad(invalid); } catch (const std::invalid_argument&) { rejected_zero_workers = true; }
    require(rejected_zero_workers, "zero worker configuration was accepted");
}

void test_parallel_workers() {
    scheduler::SchedulerConfig config;
    config.worker_count = 3;
    config.metrics_file.clear();
    scheduler::Scheduler pool(config);
    std::barrier rendezvous(3);
    std::vector<std::future<int>> futures;
    for (int index = 0; index < 3; ++index)
        futures.push_back(pool.submit("parallel", [&, index] { rendezvous.arrive_and_wait(); return index; }));
    pool.shutdown();
    pool.wait();
    int sum = 0;
    for (auto& future : futures) sum += future.get();
    require(sum == 3, "multiple worker tasks did not complete");
    const auto metrics = pool.metrics();
    std::array<bool, 3> used{};
    for (const auto& item : metrics) if (item.worker_id < used.size()) used[item.worker_id] = true;
    require(std::count(used.begin(), used.end(), true) == 3, "tasks did not run on multiple workers");
}

void test_scheduling_orders(const std::filesystem::path& model_path) {
    const std::vector<std::pair<std::uint64_t, int>> tasks{{30, 1}, {10, 1}, {10, 8}, {10, 1}};
    require(run_order(scheduler::SchedulingPolicy::fcfs, model_path, tasks) == std::vector<int>({1, 2, 3, 4}),
            "FCFS did not preserve submission order");
    require(run_order(scheduler::SchedulingPolicy::priority, model_path, tasks) == std::vector<int>({3, 1, 2, 4}),
            "priority policy or equal-priority tie-break is incorrect");
    require(run_order(scheduler::SchedulingPolicy::smallest_input, model_path, tasks) == std::vector<int>({2, 3, 4, 1}),
            "smallest-input policy or tie-break is incorrect");
    require(run_order(scheduler::SchedulingPolicy::ml_sjf, model_path, tasks) == std::vector<int>({2, 3, 4, 1}),
            "ML-SJF order or equal-prediction tie-break is incorrect");
}

void test_predictor(const std::filesystem::path& model_path) {
    scheduler::Predictor predictor;
    std::string error;
    require(predictor.load(model_path, &error), "known coefficients failed to load: " + error);
    scheduler::Task task;
    task.type = scheduler::WorkloadType::text_processing;
    task.input_size_bytes = 10;
    require(std::abs(predictor.predict(task) - 11.0) < 1e-12, "linear text prediction is incorrect");
    task.type = scheduler::WorkloadType::array_sorting;
    task.dimension = 8;
    require(std::abs(predictor.predict(task) - 4.4) < 1e-12, "n log2(n) feature is incorrect");
    task.type = scheduler::WorkloadType::matrix_multiplication;
    task.dimension = 10;
    require(std::abs(predictor.predict(task) - 13.0) < 1e-12, "n cubed feature is incorrect");

    const auto bad_model = temp_path("bad_model.csv");
    { std::ofstream output(bad_model); output << "workload_type,bias_ms,weight_ms_per_feature\ntext_processing,nan,1\n"; }
    scheduler::Predictor invalid;
    require(!invalid.load(bad_model, &error), "non-finite model coefficient was accepted");
    const auto missing = temp_path("missing_model.csv");
    std::filesystem::remove(missing);
    require(!invalid.load(missing, &error), "missing model file was reported as loaded");
    scheduler::SchedulerConfig ml_config;
    ml_config.worker_count = 1;
    ml_config.policy = scheduler::SchedulingPolicy::ml_sjf;
    ml_config.model_file = missing;
    ml_config.metrics_file.clear();
    bool missing_model_rejected = false;
    try { scheduler::Scheduler pool(ml_config); } catch (const std::runtime_error&) { missing_model_rejected = true; }
    require(missing_model_rejected, "ML-SJF silently started without a model");
    std::error_code ignored;
    std::filesystem::remove(bad_model, ignored);
}

void test_workloads() {
    const auto directory = temp_path("workloads");
    std::filesystem::create_directories(directory);
    const auto text_path = directory / "chunked.txt";
    std::string content(65535, 'a');
    content += "EN";
    content += "D word\nsecond\n";
    { std::ofstream output(text_path, std::ios::binary); output.write(content.data(), static_cast<std::streamsize>(content.size())); }
    scheduler::Task text;
    text.type = scheduler::WorkloadType::text_processing;
    text.input_path = text_path;
    text.input_size_bytes = 0; // line counting must not depend on caller metadata
    text.keyword = "end";
    const auto text_result = scheduler::run_workload(text);
    require(text_result.keyword_matches == 1, "keyword match crossing a chunk boundary was missed");
    require(text_result.words == 3 && text_result.lines == 2, "text counts are incorrect");

    const auto checksum_path = directory / "crc.txt";
    { std::ofstream output(checksum_path, std::ios::binary); output << "123456789"; }
    require(scheduler::crc32_file(checksum_path) == 0xCBF43926U, "CRC32 standard check value failed");

    const std::vector<std::uint64_t> left{1, 2, 3, 4};
    const std::vector<std::uint64_t> right{5, 6, 7, 8};
    require(scheduler::multiply_matrices(left, right, 2) == std::vector<std::uint64_t>({19, 22, 43, 50}),
            "matrix multiplication result is incorrect");
    bool invalid_matrix_rejected = false;
    try { (void)scheduler::multiply_matrices(left, right, 3); } catch (const std::invalid_argument&) { invalid_matrix_rejected = true; }
    require(invalid_matrix_rejected, "invalid matrix storage was accepted");

    scheduler::Task sort;
    sort.type = scheduler::WorkloadType::array_sorting;
    sort.dimension = 2048;
    sort.random_seed = 19;
    const auto sorted_first = scheduler::run_workload(sort);
    const auto sorted_second = scheduler::run_workload(sort);
    require(sorted_first.checksum == sorted_second.checksum, "seeded sort workload is not reproducible");
    scheduler::Task bad_sort = sort;
    bad_sort.dimension = 20'000'001;
    bool invalid_sort_rejected = false;
    try { (void)scheduler::run_workload(bad_sort); } catch (const std::invalid_argument&) { invalid_sort_rejected = true; }
    require(invalid_sort_rejected, "unsafe array size was accepted");

    scheduler::Task bad_file;
    bad_file.type = scheduler::WorkloadType::file_checksum;
    bad_file.input_path = directory / "missing.bin";
    bool missing_file_rejected = false;
    try { (void)scheduler::run_workload(bad_file); } catch (const std::runtime_error&) { missing_file_rejected = true; }
    require(missing_file_rejected, "missing checksum input was accepted");
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
}

} // namespace

int main() {
    try {
        const auto model_path = temp_path("model.csv");
        write_model(model_path);
        test_scheduler_lifecycle();
        test_parallel_workers();
        test_scheduling_orders(model_path);
        test_predictor(model_path);
        test_workloads();
        std::error_code ignored;
        std::filesystem::remove(model_path, ignored);
        std::cout << "All scheduler, policy, predictor, and workload tests passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "scheduler_tests: " << error.what() << '\n';
        return 1;
    }
}
