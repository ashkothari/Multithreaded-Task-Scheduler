#include "scheduler.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <system_error>

namespace scheduler {
namespace {

double milliseconds(Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

std::string csv_escape(const std::string& value) {
    std::string escaped = "\"";
    for (const char character : value) {
        if (character == '"') escaped += '"';
        escaped += character;
    }
    escaped += '"';
    return escaped;
}

} // namespace

bool Scheduler::Compare::operator()(const QueuedTask& a, const QueuedTask& b) const {
    // priority_queue places the element for which Compare is false at its top.
    switch (policy) {
    case SchedulingPolicy::fcfs:
        return a.task.submission_sequence > b.task.submission_sequence;
    case SchedulingPolicy::priority:
        if (a.task.priority != b.task.priority) return a.task.priority < b.task.priority;
        return a.task.submission_sequence > b.task.submission_sequence;
    case SchedulingPolicy::smallest_input:
        if (a.task.input_size_bytes != b.task.input_size_bytes)
            return a.task.input_size_bytes > b.task.input_size_bytes;
        return a.task.submission_sequence > b.task.submission_sequence;
    case SchedulingPolicy::ml_sjf:
        if (a.task.predicted_duration != b.task.predicted_duration)
            return a.task.predicted_duration > b.task.predicted_duration;
        return a.task.submission_sequence > b.task.submission_sequence;
    }
    return a.task.submission_sequence > b.task.submission_sequence;
}

Scheduler::Scheduler(SchedulerConfig config)
    : config_(std::move(config)), queue_(Compare{config_.policy}), paused_(config_.start_paused) {
    if (config_.worker_count == 0) throw std::invalid_argument("worker_count must be greater than zero");
    std::string model_error;
    model_loaded_ = predictor_.load(config_.model_file, &model_error);
    if (config_.policy == SchedulingPolicy::ml_sjf && !model_loaded_)
        throw std::runtime_error("ML-SJF requires model coefficients: " + model_error);
    try {
        workers_.reserve(config_.worker_count);
        for (std::size_t id = 0; id < config_.worker_count; ++id)
            workers_.emplace_back(&Scheduler::worker_loop, this, id);
    } catch (...) {
        shutdown();
        wait();
        throw;
    }
}

Scheduler::~Scheduler() {
    shutdown();
    wait();
}

bool Scheduler::submit(Task task) {
    if (!task.work) return false;
    std::lock_guard lock(mutex_);
    if (stopping_) return false;
    if (task.id == 0) {
        while (task_ids_.contains(next_generated_id_)) ++next_generated_id_;
        task.id = next_generated_id_++;
    } else if (task_ids_.contains(task.id)) {
        throw std::invalid_argument("task id was already submitted to this scheduler");
    }
    task_ids_.insert(task.id);
    task.submission_sequence = next_sequence_++;
    task.arrival_time = Clock::now();
    if (config_.policy == SchedulingPolicy::ml_sjf) {
        if (!model_loaded_) throw std::runtime_error("ML-SJF model is unavailable");
        task.predicted_duration = std::chrono::duration_cast<Clock::duration>(
            std::chrono::duration<double, std::milli>(predictor_.predict(task)));
    }
    queue_.push({std::move(task)});
    condition_.notify_one();
    return true;
}

void Scheduler::start() {
    {
        std::lock_guard lock(mutex_);
        paused_ = false;
    }
    condition_.notify_all();
}

void Scheduler::worker_loop(std::size_t worker_id) {
    for (;;) {
        QueuedTask queued;
        {
            std::unique_lock lock(mutex_);
            condition_.wait(lock, [this] { return stopping_ || (!paused_ && !queue_.empty()); });
            if (stopping_ && queue_.empty()) return;
            if (paused_) continue; // shutdown may wake a worker while the batch is still paused
            queued = queue_.top();
            queue_.pop();
        }

        const auto started = Clock::now();
        TaskMetrics result;
        result.id = queued.task.id;
        result.name = queued.task.name;
        result.type = queued.task.type;
        result.input_size_bytes = queued.task.input_size_bytes;
        result.dimension = queued.task.dimension;
        result.worker_id = worker_id;
        result.submission_sequence = queued.task.submission_sequence;
        result.arrival_time = queued.task.arrival_time;
        result.predicted_ms = milliseconds(queued.task.predicted_duration);
        result.wait_ms = milliseconds(started - queued.task.arrival_time);
        result.start_time = started;
        try {
            queued.task.work();
            result.succeeded = !(queued.task.failed && queued.task.failed());
            if (!result.succeeded) result.error = "callback exception delivered through future";
        } catch (const std::exception& error) {
            result.error = error.what();
        } catch (...) {
            result.error = "unknown task exception";
        }
        const auto finished = Clock::now();
        result.completion_time = finished;
        result.actual_ms = milliseconds(finished - started);
        result.turnaround_ms = milliseconds(finished - queued.task.arrival_time);

        {
            std::lock_guard lock(mutex_);
            metrics_.push_back(result);
        }
        record(result); // file I/O is intentionally outside the task-queue mutex
        condition_.notify_all();
    }
}

void Scheduler::record(const TaskMetrics& result) {
    if (config_.metrics_file.empty()) return;
    std::lock_guard log_lock(log_mutex_);
    std::ofstream output(config_.metrics_file, std::ios::app);
    if (!output) {
        std::lock_guard error_lock(error_mutex_);
        logging_errors_.push_back("cannot open metrics file: " + config_.metrics_file.string());
        return;
    }
    if (output.tellp() == std::streampos(0))
        output << "task_id,name,type,input_bytes,dimension,sequence,worker,predicted_ms,actual_ms,wait_ms,turnaround_ms,succeeded,error\n";
    output << result.id << ',' << csv_escape(result.name) << ',' << workload_type_name(result.type) << ','
           << result.input_size_bytes << ',' << result.dimension << ',' << result.submission_sequence << ','
           << result.worker_id << ',' << std::fixed << std::setprecision(6) << result.predicted_ms << ','
           << result.actual_ms << ',' << result.wait_ms << ',' << result.turnaround_ms << ','
           << (result.succeeded ? "true" : "false") << ',' << csv_escape(result.error) << '\n';
    if (!output) {
        std::lock_guard error_lock(error_mutex_);
        logging_errors_.push_back("write failed for metrics file: " + config_.metrics_file.string());
    }
}

void Scheduler::shutdown() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        paused_ = false; // accepted paused work is drained by shutdown
    }
    condition_.notify_all();
}

void Scheduler::wait() {
    for (auto& worker : workers_)
        if (worker.joinable()) worker.join();
}

std::vector<TaskMetrics> Scheduler::metrics() const {
    std::lock_guard lock(mutex_);
    return metrics_;
}

std::size_t Scheduler::worker_count() const noexcept { return workers_.size(); }

std::vector<std::string> Scheduler::logging_errors() const {
    std::lock_guard lock(error_mutex_);
    return logging_errors_;
}

bool Scheduler::model_available() const noexcept { return model_loaded_; }

} // namespace scheduler
