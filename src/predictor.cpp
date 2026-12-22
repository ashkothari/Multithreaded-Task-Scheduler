#include "predictor.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace scheduler {

const char* workload_type_name(WorkloadType type) noexcept {
    switch (type) {
    case WorkloadType::text_processing: return "text_processing";
    case WorkloadType::array_sorting: return "array_sorting";
    case WorkloadType::matrix_multiplication: return "matrix_multiplication";
    case WorkloadType::file_checksum: return "file_checksum";
    }
    return "unknown";
}

bool parse_workload_type(const std::string& name, WorkloadType& type) noexcept {
    if (name == "text_processing") type = WorkloadType::text_processing;
    else if (name == "array_sorting") type = WorkloadType::array_sorting;
    else if (name == "matrix_multiplication") type = WorkloadType::matrix_multiplication;
    else if (name == "file_checksum") type = WorkloadType::file_checksum;
    else return false;
    return true;
}

bool Predictor::load(const std::filesystem::path& file, std::string* error) {
    std::ifstream input(file);
    if (!input) {
        if (error) *error = "cannot open model coefficients: " + file.string();
        return false;
    }
    std::map<WorkloadType, LinearModel> parsed;
    std::string line;
    bool header = true;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        if (header) { header = false; if (line == "workload_type,bias_ms,weight_ms_per_feature") continue; }
        std::stringstream row(line);
        std::string name, bias_text, weight_text, extra;
        if (!std::getline(row, name, ',') || !std::getline(row, bias_text, ',') ||
            !std::getline(row, weight_text, ',') || std::getline(row, extra, ',')) {
            if (error) *error = "malformed coefficient row: " + line;
            return false;
        }
        WorkloadType type{};
        if (!parse_workload_type(name, type)) {
            if (error) *error = "unknown workload type in model: " + name;
            return false;
        }
        try {
            std::size_t bias_used = 0, weight_used = 0;
            const double bias = std::stod(bias_text, &bias_used);
            const double weight = std::stod(weight_text, &weight_used);
            if (bias_used != bias_text.size() || weight_used != weight_text.size() ||
                !std::isfinite(bias) || !std::isfinite(weight)) throw std::invalid_argument("invalid number");
            if (parsed.contains(type)) throw std::invalid_argument("duplicate workload coefficient row");
            parsed.emplace(type, LinearModel{bias, weight});
        } catch (const std::exception&) {
            if (error) *error = "invalid numeric coefficient row: " + line;
            return false;
        }
    }
    for (const auto type : {WorkloadType::text_processing, WorkloadType::array_sorting,
                            WorkloadType::matrix_multiplication, WorkloadType::file_checksum}) {
        if (!parsed.contains(type)) {
            if (error) *error = "model file is missing coefficients for " + std::string(workload_type_name(type));
            return false;
        }
    }
    models_ = std::move(parsed);
    return true;
}

bool Predictor::has_model(WorkloadType type) const noexcept { return models_.contains(type); }

double Predictor::complexity_feature(const Task& task) noexcept {
    switch (task.type) {
    case WorkloadType::text_processing:
    case WorkloadType::file_checksum:
        return static_cast<double>(task.input_size_bytes);
    case WorkloadType::array_sorting: {
        const double n = static_cast<double>(task.dimension);
        return n > 1.0 ? n * std::log2(n) : n;
    }
    case WorkloadType::matrix_multiplication: {
        const double n = static_cast<double>(task.dimension);
        return n * n * n;
    }
    }
    return 0.0;
}

double Predictor::predict(const Task& task) const {
    const auto found = models_.find(task.type);
    if (found == models_.end()) throw std::runtime_error("no trained model for workload " + std::string(workload_type_name(task.type)));
    const double estimate = found->second.bias_ms + found->second.weight_ms_per_feature * complexity_feature(task);
    return std::max(0.001, estimate);
}

} // namespace scheduler
