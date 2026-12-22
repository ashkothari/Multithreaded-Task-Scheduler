#pragma once

#include "predictor.h"
#include "task.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace scheduler {

struct SchedulerConfig {
    std::size_t worker_count{2};
    SchedulingPolicy policy{SchedulingPolicy::fcfs};
    std::filesystem::path model_file{"ml/model_coefficients.csv"};
    std::filesystem::path metrics_file{"execution_logs.csv"};
    bool start_paused{false};
};

class Scheduler {
public:
    explicit Scheduler(SchedulerConfig config);
    ~Scheduler();
    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;

    bool submit(Task task);

    template<class F>
    auto submit(Task task, F&& function) -> std::future<std::invoke_result_t<F>> {
        using Result = std::invoke_result_t<F>;
        auto failed = std::make_shared<std::atomic<bool>>(false);
        auto callable = [fn = std::forward<F>(function), failed]() mutable -> Result {
            try {
                if constexpr (std::is_void_v<Result>) { std::invoke(fn); return; }
                else return std::invoke(fn);
            } catch (...) { failed->store(true); throw; }
        };
        auto packaged = std::make_shared<std::packaged_task<Result()>>(std::move(callable));
        auto future = packaged->get_future();
        task.work = [packaged] { (*packaged)(); };
        task.failed = [failed] { return failed->load(); };
        if (!submit(std::move(task))) throw std::runtime_error("scheduler is shut down or task is invalid");
        return future;
    }

    template<class F>
    auto submit(std::string name, F&& function, int priority = 0,
                Clock::duration prediction = Clock::duration::zero())
        -> std::future<std::invoke_result_t<F>> {
        Task task;
        task.name = std::move(name);
        task.priority = priority;
        task.predicted_duration = prediction;
        return submit(std::move(task), std::forward<F>(function));
    }

    // start_paused allows a complete experimental batch to queue before workers execute it.
    void start();
    void shutdown();
    void wait();
    std::vector<TaskMetrics> metrics() const;
    std::size_t worker_count() const noexcept;
    std::vector<std::string> logging_errors() const;
    bool model_available() const noexcept;

private:
    struct QueuedTask { Task task; };
    struct Compare {
        SchedulingPolicy policy;
        bool operator()(const QueuedTask& a, const QueuedTask& b) const;
    };
    void worker_loop(std::size_t worker_id);
    void record(const TaskMetrics& metrics);

    SchedulerConfig config_;
    Predictor predictor_;
    bool model_loaded_{false};
    mutable std::mutex mutex_;
    std::condition_variable condition_;
    std::priority_queue<QueuedTask, std::vector<QueuedTask>, Compare> queue_;
    std::vector<std::thread> workers_;
    std::vector<TaskMetrics> metrics_;
    mutable std::mutex log_mutex_;
    mutable std::mutex error_mutex_;
    std::vector<std::string> logging_errors_;
    bool stopping_{false};
    bool paused_{false};
    std::uint64_t next_sequence_{0};
    std::uint64_t next_generated_id_{1};
    std::set<std::uint64_t> task_ids_;
};

} // namespace scheduler
