#include "benchmarks.h"
#include "predictor.h"
#include "scheduler.h"
#include "workloads.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct Options {
    scheduler::SchedulingPolicy policy{scheduler::SchedulingPolicy::fcfs};
    std::size_t workers{4};
    std::filesystem::path model{"ml/model_coefficients.csv"};
    std::filesystem::path data_directory{"workload_data/demo"};
    std::filesystem::path results_directory{"results"};
    std::filesystem::path training_csv{"results/training_data.csv"};
    std::filesystem::path prediction_cases{"results/prediction_cases.csv"};
    bool demo{false};
    bool generate_training{false};
    bool benchmark{false};
    bool verify_model{false};
};

const char* policy_name(scheduler::SchedulingPolicy policy) {
    switch (policy) {
    case scheduler::SchedulingPolicy::fcfs: return "fcfs";
    case scheduler::SchedulingPolicy::priority: return "priority";
    case scheduler::SchedulingPolicy::smallest_input: return "smallest_input";
    case scheduler::SchedulingPolicy::ml_sjf: return "ml_sjf";
    }
    return "unknown";
}

scheduler::SchedulingPolicy parse_policy(const std::string& value) {
    if (value == "fcfs") return scheduler::SchedulingPolicy::fcfs;
    if (value == "priority") return scheduler::SchedulingPolicy::priority;
    if (value == "smallest" || value == "smallest_input") return scheduler::SchedulingPolicy::smallest_input;
    if (value == "ml-sjf" || value == "ml_sjf") return scheduler::SchedulingPolicy::ml_sjf;
    throw std::invalid_argument("policy must be fcfs, priority, smallest, or ml-sjf");
}

void print_help() {
    std::cout << "ML-Assisted Multithreaded Task Scheduler\n"
              << "  scheduler_demo.exe --help\n"
              << "  scheduler_demo.exe --demo [--policy fcfs|priority|smallest|ml-sjf] [--threads N] [--model FILE]\n"
              << "  scheduler_demo.exe --generate-training-data [--training-csv FILE] [--data-dir DIR]\n"
              << "  scheduler_demo.exe --verify-model [--model FILE] [--cases FILE]\n"
              << "  scheduler_demo.exe --benchmark [--model FILE] [--data-dir DIR] [--results-dir DIR]\n";
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        const auto value = [&]() -> std::string {
            if (i + 1 >= argc) throw std::invalid_argument("missing value after " + argument);
            return argv[++i];
        };
        if (argument == "--help") { print_help(); std::exit(0); }
        if (argument == "--demo") options.demo = true;
        else if (argument == "--generate-training-data") options.generate_training = true;
        else if (argument == "--benchmark") options.benchmark = true;
        else if (argument == "--verify-model") options.verify_model = true;
        else if (argument == "--policy") options.policy = parse_policy(value());
        else if (argument == "--threads") options.workers = std::stoull(value());
        else if (argument == "--model") options.model = value();
        else if (argument == "--data-dir") options.data_directory = value();
        else if (argument == "--results-dir") options.results_directory = value();
        else if (argument == "--training-csv") options.training_csv = value();
        else if (argument == "--cases") options.prediction_cases = value();
        else throw std::invalid_argument("unknown option: " + argument);
    }
    if (options.workers == 0 || options.workers > 256)
        throw std::invalid_argument("--threads must be between 1 and 256");
    const int selected_modes = static_cast<int>(options.demo) + static_cast<int>(options.generate_training) +
        static_cast<int>(options.benchmark) + static_cast<int>(options.verify_model);
    if (selected_modes > 1) throw std::invalid_argument("choose only one of --demo, --generate-training-data, --benchmark, or --verify-model");
    return options;
}

void generate_training_data(const Options& options) {
    const auto files = options.data_directory / "training_files";
    scheduler::ensure_synthetic_files(files, 20261222);
    if (!options.training_csv.parent_path().empty())
        std::filesystem::create_directories(options.training_csv.parent_path());
    std::ofstream output(options.training_csv, std::ios::trunc);
    if (!output) throw std::runtime_error("cannot create training CSV: " + options.training_csv.string());
    output << "task_id,workload_type,input_size_bytes,dimension,complexity,actual_execution_ms,worker_count,random_seed,instance_id,output_checksum\n";
    output << std::setprecision(12);

    const std::vector<std::uint64_t> byte_sizes{4096, 65536, 262144, 1048576, 4194304};
    const std::vector<std::uint64_t> sort_sizes{1000, 5000, 20000, 50000, 200000};
    const std::vector<std::uint64_t> matrix_sizes{12, 24, 40, 56, 80};
    constexpr std::uint64_t observations_per_size = 10;
    std::uint64_t id = 1;

    const auto collect = [&](scheduler::Task task, std::uint64_t repetition, const std::string& instance) {
        task.id = id++;
        task.random_seed = 20261221ULL + task.id * 7919ULL;
        const double feature = scheduler::Predictor::complexity_feature(task);
        const auto began = scheduler::Clock::now();
        const auto result = scheduler::run_workload(task);
        const auto ended = scheduler::Clock::now();
        const double elapsed_ms = std::chrono::duration<double, std::milli>(ended - began).count();
        output << task.id << ',' << scheduler::workload_type_name(task.type) << ',' << task.input_size_bytes << ','
               << task.dimension << ',' << feature << ',' << elapsed_ms << ",1," << task.random_seed << ','
               << instance << '-' << repetition << ',' << result.checksum << '\n';
        if (!output) throw std::runtime_error("failed writing training observations");
    };

    for (const auto size : byte_sizes) {
        for (std::uint64_t repetition = 0; repetition < observations_per_size; ++repetition) {
            scheduler::Task text;
            text.name = "training-text"; text.type = scheduler::WorkloadType::text_processing;
            text.input_size_bytes = size; text.input_path = files / ("input_" + std::to_string(size) + ".txt");
            text.keyword = "machine learning";
            collect(text, repetition, "text-" + std::to_string(size));

            scheduler::Task checksum = text;
            checksum.name = "training-checksum"; checksum.type = scheduler::WorkloadType::file_checksum;
            checksum.keyword.clear();
            collect(checksum, repetition, "checksum-" + std::to_string(size));
        }
    }
    for (const auto size : sort_sizes) {
        for (std::uint64_t repetition = 0; repetition < observations_per_size; ++repetition) {
            scheduler::Task sorting;
            sorting.name = "training-sort"; sorting.type = scheduler::WorkloadType::array_sorting;
            sorting.dimension = size; sorting.input_size_bytes = size * sizeof(std::int64_t);
            collect(sorting, repetition, "sort-" + std::to_string(size));
        }
    }
    for (const auto dimension : matrix_sizes) {
        for (std::uint64_t repetition = 0; repetition < observations_per_size; ++repetition) {
            scheduler::Task matrix;
            matrix.name = "training-matrix"; matrix.type = scheduler::WorkloadType::matrix_multiplication;
            matrix.dimension = dimension; matrix.input_size_bytes = 2 * dimension * dimension * sizeof(std::uint64_t);
            collect(matrix, repetition, "matrix-" + std::to_string(dimension));
        }
    }
    std::cout << "Collected " << (id - 1) << " measured workload samples in " << options.training_csv << '\n'
              << "Timed work includes array/matrix input generation and file reads; synthetic files were prepared before timing.\n";
}

void verify_predictions(const Options& options) {
    scheduler::Predictor predictor;
    std::string error;
    if (!predictor.load(options.model, &error)) throw std::runtime_error(error);
    std::ifstream input(options.prediction_cases);
    if (!input) throw std::runtime_error("cannot open Python prediction cases: " + options.prediction_cases.string());
    std::string line;
    if (!std::getline(input, line) || line != "workload_type,input_size_bytes,dimension,python_prediction_ms")
        throw std::runtime_error("prediction case CSV has an unexpected header");
    std::size_t checked = 0;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        std::vector<std::string> fields;
        std::size_t start = 0;
        for (;;) {
            const auto comma = line.find(',', start);
            fields.push_back(line.substr(start, comma == std::string::npos ? comma : comma - start));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        if (fields.size() != 4) throw std::runtime_error("invalid prediction case row: " + line);
        scheduler::Task task;
        if (!scheduler::parse_workload_type(fields[0], task.type)) throw std::runtime_error("unknown prediction case type");
        task.input_size_bytes = std::stoull(fields[1]);
        task.dimension = std::stoull(fields[2]);
        const double python_value = std::stod(fields[3]);
        const double cpp_value = predictor.predict(task);
        const double tolerance = 1e-9 * std::max({1.0, std::abs(python_value), std::abs(cpp_value)});
        if (std::abs(python_value - cpp_value) > tolerance)
            throw std::runtime_error("Python/C++ prediction mismatch for " + std::string(scheduler::workload_type_name(task.type)));
        ++checked;
    }
    if (checked == 0) throw std::runtime_error("no prediction cases were checked");
    std::cout << "Python and C++ predictions agree for " << checked << " test cases.\n";
}

void run_demo(const Options& options) {
    auto tasks = scheduler::make_mixed_workload_batch(options.data_directory);
    scheduler::SchedulerConfig config;
    config.worker_count = options.workers;
    config.policy = options.policy;
    config.model_file = options.model;
    config.metrics_file.clear();
    config.start_paused = true;
    scheduler::Scheduler pool(config);
    std::vector<std::future<scheduler::WorkResult>> futures;
    futures.reserve(tasks.size());
    for (const auto& task : tasks)
        futures.push_back(pool.submit(task, [task] { return scheduler::run_workload(task); }));
    pool.start();
    pool.shutdown();
    pool.wait();
    for (auto& future : futures) (void)future.get();

    const auto metrics = pool.metrics();
    std::cout << "policy=" << policy_name(options.policy) << " workers=" << options.workers << '\n';
    std::cout << "id,type,input_bytes,predicted_ms,actual_ms,wait_ms,worker\n";
    double makespan_ms = 0;
    for (const auto& item : metrics) {
        std::cout << item.id << ',' << scheduler::workload_type_name(item.type) << ',' << item.input_size_bytes << ','
                  << std::fixed << std::setprecision(3) << item.predicted_ms << ',' << item.actual_ms << ','
                  << item.wait_ms << ',' << item.worker_id << '\n';
        makespan_ms = std::max(makespan_ms, item.turnaround_ms);
    }
    std::cout << "completed=" << metrics.size() << " makespan_ms=" << makespan_ms << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        Options options = parse_options(argc, argv);
        if (options.generate_training) generate_training_data(options);
        else if (options.verify_model) verify_predictions(options);
        else if (options.benchmark)
            scheduler::run_scheduler_benchmark(options.model, options.data_directory, options.results_directory);
        else run_demo(options); // no arguments is a useful default demonstration
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "scheduler_demo: " << error.what() << '\n';
        return 2;
    }
}
