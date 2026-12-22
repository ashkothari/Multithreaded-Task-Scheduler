#include "benchmarks.h"

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

int main(int argc, char** argv) {
    try {
        std::filesystem::path model = "ml/model_coefficients.csv";
        std::filesystem::path data = "workload_data/benchmark";
        std::filesystem::path results = "results";
        for (int i = 1; i < argc; ++i) {
            const std::string argument = argv[i];
            if (i + 1 >= argc) throw std::invalid_argument("missing value after " + argument);
            const std::filesystem::path value = argv[++i];
            if (argument == "--model") model = value;
            else if (argument == "--data-dir") data = value;
            else if (argument == "--results-dir") results = value;
            else throw std::invalid_argument("unknown option: " + argument);
        }
        scheduler::run_scheduler_benchmark(model, data, results);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "scheduler_benchmark: " << error.what() << '\n';
        return 2;
    }
}
