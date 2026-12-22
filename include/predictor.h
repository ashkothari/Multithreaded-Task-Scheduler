#pragma once

#include "task.h"
#include <filesystem>
#include <map>
#include <string>

namespace scheduler {

struct LinearModel {
    double bias_ms{};
    double weight_ms_per_feature{};
};

class Predictor {
public:
    bool load(const std::filesystem::path& file, std::string* error = nullptr);
    bool has_model(WorkloadType type) const noexcept;
    double predict(const Task& task) const;
    static double complexity_feature(const Task& task) noexcept;

private:
    std::map<WorkloadType, LinearModel> models_;
};

} // namespace scheduler
