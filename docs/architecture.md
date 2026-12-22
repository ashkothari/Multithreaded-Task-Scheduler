# Architecture

The project has one small C++20 library and three command-line applications. The scheduler owns a fixed pool of workers. A `Task` contains ordering metadata; its callable is packaged by `Scheduler::submit` so callers receive a typed `std::future`.

```mermaid
flowchart LR
    CLI[Demo or file processor] --> TASK[Task metadata and callable]
    TASK --> S[Scheduler::submit]
    P[Predictor and CSV coefficients] --> S
    S --> Q[Shared priority queue]
    Q -->|condition variable| W[Fixed worker threads]
    W -->|outside queue lock| C[Real workload callback]
    C --> F[Future value or exception]
    W --> M[Task metrics]
    M --> CSV[Optional metrics CSV]
    PY[Offline Python training] --> P
    B[Controlled benchmark] --> S
```

## Main files

- `include/task.h`: workload and scheduling enums, task input metadata, return values, and timing metrics.
- `include/scheduler.h`, `src/scheduler.cpp`: fixed workers, queue ordering, futures, shutdown, and metrics.
- `include/predictor.h`, `src/predictor.cpp`: one linear model per workload and the shared complexity feature definitions.
- `include/workloads.h`, `src/workloads.cpp`: streaming text and CRC32, seeded array sorting, matrix multiplication, and repeatable input files.
- `src/main.cpp`: CLI for a workload demo, training data collection, and prediction consistency checks.
- `src/benchmark.cpp`, `src/benchmark_main.cpp`: controlled policy benchmark engine and its executable.
- `apps/file_processor/main.cpp`: existing recursive file analysis and exact duplicate demonstration, using the scheduler for per-file work.
- `ml/train_model.py`: data validation, size-held-out linear regression, baseline comparison, and prediction plots.
- `tests/scheduler_tests.cpp`: standalone C++ tests with no external C++ testing library.

## Execution flow

The CLI creates task metadata and a callable. `Scheduler::submit` assigns an ID when one is omitted, rejects a duplicate explicit ID, and assigns a sequence number and arrival time while holding the queue mutex. It predicts a duration only for ML-SJF, pushes the task, and notifies a worker. Workers sleep on a condition variable, pop one task while locked, then release the lock before invoking the callback. The packaged task stores its return value or exception in the future. The worker records start, completion, wait, turnaround, success and worker ID. Shutdown rejects later submissions, unpauses a controlled batch, drains all accepted work, and joins the fixed worker set.

The experiment starts its scheduler in a paused state, queues the complete batch, then releases workers. This makes a known batch available to every policy before execution. It is a controlled batch scheduling experiment, not an online scheduler where tasks arrive while other tasks are already running.

See [concurrency.md](concurrency.md), [machine_learning.md](machine_learning.md), and [benchmarking.md](benchmarking.md) for details.
