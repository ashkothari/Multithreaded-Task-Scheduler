#include "benchmarks.h"

#include "predictor.h"
#include "scheduler.h"
#include "workloads.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace scheduler {
namespace {

struct RunMetrics {
    std::string distribution;
    std::string policy;
    std::string kind{"measured"};
    std::size_t workers{};
    int repetition{};
    double average_wait_ms{};
    double median_wait_ms{};
    double p95_wait_ms{};
    double average_turnaround_ms{};
    double makespan_ms{};
    double throughput_tasks_per_second{};
    double prediction_mae_ms{};
    double worker_busy_percent{};
    bool outputs_equivalent{true};
};

const char* name(SchedulingPolicy policy) {
    switch (policy) {
    case SchedulingPolicy::fcfs: return "fcfs";
    case SchedulingPolicy::priority: return "priority";
    case SchedulingPolicy::smallest_input: return "smallest_input";
    case SchedulingPolicy::ml_sjf: return "ml_sjf";
    }
    return "unknown";
}

const char* name(WorkloadDistribution distribution) {
    return distribution == WorkloadDistribution::balanced ? "balanced" : "long_heavy";
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const auto index = static_cast<std::size_t>(std::ceil(fraction * static_cast<double>(values.size()))) - 1;
    return values[std::min(index, values.size() - 1)];
}

double median(std::vector<double> values) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    const auto middle = values.size() / 2;
    if (values.size() % 2 != 0) return values[middle];
    return (values[middle - 1] + values[middle]) / 2.0;
}

RunMetrics run_one(SchedulingPolicy policy, std::size_t workers, WorkloadDistribution distribution,
                   int repetition, const std::filesystem::path& model,
                   const std::filesystem::path& data_directory,
                   const std::map<std::uint64_t, std::uint64_t>& expected) {
    SchedulerConfig config;
    config.worker_count = workers;
    config.policy = policy;
    config.model_file = model;
    config.metrics_file.clear();
    config.start_paused = true;
    Scheduler pool(config);

    auto tasks = make_mixed_workload_batch(data_directory, 20261221, distribution);
    std::vector<std::future<WorkResult>> futures;
    futures.reserve(tasks.size());
    const auto begin = Clock::now(); // includes task submission, ML inference, queue wait, and execution
    for (auto task : tasks) {
        task.priority = static_cast<int>((task.id * 7U) % 5U);
        futures.push_back(pool.submit(task, [task] { return run_workload(task); }));
    }
    pool.start();
    pool.shutdown(); // drains the accepted, preloaded batch
    pool.wait();

    std::map<std::uint64_t, std::uint64_t> results;
    for (std::size_t index = 0; index < futures.size(); ++index)
        results.emplace(tasks[index].id, futures[index].get().checksum);
    const auto end = Clock::now();

    RunMetrics run;
    run.distribution = name(distribution);
    run.policy = name(policy);
    run.workers = workers;
    run.repetition = repetition;
    run.kind = repetition == 0 ? "warmup" : "measured";
    run.outputs_equivalent = results == expected;
    run.makespan_ms = std::chrono::duration<double, std::milli>(end - begin).count();
    run.throughput_tasks_per_second = run.makespan_ms > 0.0
        ? 1000.0 * static_cast<double>(tasks.size()) / run.makespan_ms : 0.0;

    const auto metrics = pool.metrics();
    std::vector<double> waits;
    std::vector<double> turnarounds;
    waits.reserve(metrics.size());
    turnarounds.reserve(metrics.size());
    double busy_ms = 0.0;
    double absolute_prediction_error = 0.0;
    for (const auto& item : metrics) {
        waits.push_back(item.wait_ms);
        turnarounds.push_back(item.turnaround_ms);
        busy_ms += item.actual_ms;
        if (policy == SchedulingPolicy::ml_sjf)
            absolute_prediction_error += std::abs(item.predicted_ms - item.actual_ms);
    }
    run.average_wait_ms = waits.empty() ? 0.0 : std::accumulate(waits.begin(), waits.end(), 0.0) / static_cast<double>(waits.size());
    run.median_wait_ms = percentile(waits, 0.5);
    run.p95_wait_ms = percentile(waits, 0.95);
    run.average_turnaround_ms = turnarounds.empty() ? 0.0
        : std::accumulate(turnarounds.begin(), turnarounds.end(), 0.0) / static_cast<double>(turnarounds.size());
    run.prediction_mae_ms = policy == SchedulingPolicy::ml_sjf && !metrics.empty()
        ? absolute_prediction_error / static_cast<double>(metrics.size()) : 0.0;
    run.worker_busy_percent = run.makespan_ms > 0.0
        ? 100.0 * busy_ms / (run.makespan_ms * static_cast<double>(workers)) : 0.0;
    return run;
}

std::map<std::uint64_t, std::uint64_t> reference_results(const std::filesystem::path& data_directory,
                                                        WorkloadDistribution distribution) {
    const auto tasks = make_mixed_workload_batch(data_directory, 20261221, distribution);
    std::map<std::uint64_t, std::uint64_t> results;
    for (const auto& task : tasks) results.emplace(task.id, run_workload(task).checksum);
    return results;
}

void write_run(std::ostream& output, const RunMetrics& run) {
    output << run.distribution << ',' << run.policy << ',' << run.kind << ',' << run.workers << ',' << run.repetition << ','
           << run.average_wait_ms << ',' << run.median_wait_ms << ',' << run.p95_wait_ms << ','
           << run.average_turnaround_ms << ',' << run.makespan_ms << ',' << run.throughput_tasks_per_second << ','
           << run.prediction_mae_ms << ',' << run.worker_busy_percent << ','
           << (run.outputs_equivalent ? "true" : "false") << '\n';
}

} // namespace

void run_scheduler_benchmark(const std::filesystem::path& model,
                             const std::filesystem::path& data_directory,
                             const std::filesystem::path& results_directory) {
    Predictor predictor;
    std::string error;
    if (!predictor.load(model, &error)) throw std::runtime_error("benchmark requires a trained model: " + error);
    ensure_synthetic_files(data_directory, 20261221);
    std::filesystem::create_directories(results_directory);

    constexpr std::array policies{SchedulingPolicy::fcfs, SchedulingPolicy::priority,
                                  SchedulingPolicy::smallest_input, SchedulingPolicy::ml_sjf};
    constexpr std::array worker_counts{std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{8}};
    constexpr std::array distributions{WorkloadDistribution::balanced, WorkloadDistribution::long_heavy};
    std::mt19937 random(20261221);
    std::vector<RunMetrics> runs;

    for (const auto distribution : distributions) {
        const auto expected = reference_results(data_directory, distribution);
        std::vector<std::pair<std::size_t, std::size_t>> configurations;
        for (std::size_t p = 0; p < policies.size(); ++p)
            for (std::size_t w = 0; w < worker_counts.size(); ++w) configurations.emplace_back(p, w);

        // One warm-up per cell; random order reduces systematic thermal and cache-order bias.
        std::shuffle(configurations.begin(), configurations.end(), random);
        for (const auto [p, w] : configurations)
            runs.push_back(run_one(policies[p], worker_counts[w], distribution, 0, model, data_directory, expected));

        // Each measured repetition uses the same task batch, in a counterbalanced random order.
        for (int repetition = 1; repetition <= 5; ++repetition) {
            std::shuffle(configurations.begin(), configurations.end(), random);
            for (const auto [p, w] : configurations)
                runs.push_back(run_one(policies[p], worker_counts[w], distribution, repetition, model, data_directory, expected));
        }
    }

    for (const auto& run : runs)
        if (!run.outputs_equivalent) throw std::runtime_error("workload result equivalence failed; benchmark results were not exported");

    const auto raw_path = results_directory / "benchmark_raw.csv";
    const auto summary_path = results_directory / "benchmark_summary.csv";
    std::ofstream raw(raw_path, std::ios::trunc);
    std::ofstream summary(summary_path, std::ios::trunc);
    if (!raw || !summary) throw std::runtime_error("cannot create benchmark result CSV files");
    raw << std::setprecision(10);
    summary << std::setprecision(10);
    raw << "distribution,policy,run_type,workers,repetition,average_wait_ms,median_wait_ms,p95_wait_ms,average_turnaround_ms,makespan_ms,throughput_tasks_per_second,prediction_mae_ms,worker_busy_percent,outputs_equivalent\n";
    for (const auto& run : runs) write_run(raw, run);

    summary << "distribution,policy,workers,median_average_wait_ms,median_median_wait_ms,median_p95_wait_ms,median_average_turnaround_ms,median_makespan_ms,median_throughput_tasks_per_second,median_prediction_mae_ms,median_worker_busy_percent,all_outputs_equivalent\n";
    for (const auto distribution : distributions) {
        for (const auto policy : policies) {
            for (const auto workers : worker_counts) {
                std::vector<const RunMetrics*> selected;
                for (const auto& run : runs)
                    if (run.kind == "measured" && run.distribution == name(distribution) &&
                        run.policy == name(policy) && run.workers == workers) selected.push_back(&run);
                if (selected.size() != 5) throw std::runtime_error("internal benchmark repetition count mismatch");
                const auto get_median = [&](auto member) {
                    std::vector<double> values;
                    values.reserve(selected.size());
                    for (const auto* run : selected) values.push_back(run->*member);
                    return median(std::move(values));
                };
                summary << name(distribution) << ',' << name(policy) << ',' << workers << ','
                        << get_median(&RunMetrics::average_wait_ms) << ','
                        << get_median(&RunMetrics::median_wait_ms) << ','
                        << get_median(&RunMetrics::p95_wait_ms) << ','
                        << get_median(&RunMetrics::average_turnaround_ms) << ','
                        << get_median(&RunMetrics::makespan_ms) << ','
                        << get_median(&RunMetrics::throughput_tasks_per_second) << ','
                        << get_median(&RunMetrics::prediction_mae_ms) << ','
                        << get_median(&RunMetrics::worker_busy_percent) << ",true\n";
            }
        }
    }
    if (!raw || !summary) throw std::runtime_error("failed while writing benchmark CSV files");
    std::cout << "Completed 2 distributions x 4 policies x 4 worker counts x 5 measured repetitions.\n"
              << "Every configuration had one warm-up; policy order was shuffled with seed 20261221.\n"
              << "Raw runs: " << raw_path << "\nSummary: " << summary_path << '\n';
}

} // namespace scheduler
