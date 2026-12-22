# ML-Assisted Multithreaded Task Scheduler

This C++20 project executes independent work on a fixed pool of worker threads. It includes four real workloads, four non-preemptive scheduling policies, an offline linear-regression predictor, and controlled benchmarks that compare the policies on the same heterogeneous task batches.

The project studies the question: **Can simple execution-time prediction reduce average waiting time for heterogeneous computational workloads?** The benchmark measures waiting, turnaround, and total completion time separately; the scheduler does not assume a better estimate automatically makes the whole batch finish sooner.

The repository also preserves a recursive file-processing application that counts text, searches keywords, filters extensions, and detects exact duplicates using the same scheduler.

## Workloads

- **Text processing:** read an actual text file in 64 KiB chunks, count lines and whitespace-separated words, and find case-insensitive keyword occurrences across chunk boundaries.
- **Array sorting:** create deterministic integer arrays from a seed, sort with `std::sort`, check sortedness, and consume the result checksum.
- **Matrix multiplication:** generate two seeded square matrices, use an understandable triple-loop multiplication, and consume a checksum of the result.
- **File checksum:** read actual files in 64 KiB chunks and calculate standard CRC32.

Synthetic inputs are created under ignored `workload_data/`. Training and benchmark file contents use separate dataset seeds. No personal directories are scanned. Input files are read only.

## Architecture

```mermaid
flowchart LR
    CLI[Demo or file processor] --> T[Task metadata and callable]
    T --> S[Scheduler submission]
    PY[Offline Python training] --> CSV[Model coefficient CSV]
    CSV --> P[C++ Predictor]
    P --> S
    S --> Q[Policy ordered shared queue]
    Q -->|condition variable| W[Fixed worker threads]
    W -->|callback outside queue lock| R[Real workload]
    R --> F[Future value or exception]
    W --> M[Wait and execution metrics]
    B[Controlled benchmark] --> S
```

`Scheduler::submit` assigns an ID when one is omitted, rejects duplicate explicit IDs, records a sequence and arrival time, and queues the callback. A worker removes one task while holding the queue mutex, releases the mutex, runs the callback, and records the result. Shutdown rejects later submissions, drains accepted tasks, and joins the workers. See [architecture](docs/architecture.md) and [concurrency details](docs/concurrency.md).

```text
include/                    Public task, scheduler, predictor and workload types
src/                        Scheduler, predictor, workloads, demo and benchmark engine
apps/file_processor/        Existing recursive file-processing application
ml/                         Offline regression training and Python unit tests
tests/                      Scheduler tests and file-processor integration test
scripts/                    PowerShell build, test, demo, benchmark and plot scripts
docs/                       Architecture, concurrency, ML and benchmark methodology
results/                    Measured training CSV, coefficients, benchmark CSVs and PNG graphs
workload_data/              Generated inputs; ignored by Git
learning/                   Local student notes; intentionally ignored by Git
```

## Scheduling policies

| Policy | Queue key | Limitation |
|---|---|---|
| FCFS | earliest submission sequence | a long task near the front delays later short tasks |
| Priority | greater integer priority first, then sequence | priority values are supplied by the application and can defer low-priority work |
| Smallest input first | lower input size in bytes, then sequence | file size does not represent equal work across task types |
| ML-SJF | lower predicted execution time, then sequence | prediction can be inaccurate and long jobs can wait longer |

All policies use the same fixed workers and workload callbacks. Jobs are non-preemptive. The benchmark queues a complete batch before releasing workers, which provides a controlled comparison but does not model online arrivals.

File size is insufficient across heterogeneous tasks: sorting has a comparison cost near `n log2(n)`, matrix multiplication near `n^3`, and streaming file operations near the number of bytes read. Smallest-input-first is retained as a simple baseline; it uses byte counts as a common but imperfect measure.

## Regression model

The Python training script fits one ordinary linear regression per workload:

```text
predicted_time_ms = bias_ms + weight_ms_per_feature * feature
```

| Workload | Feature |
|---|---|
| Text processing | input bytes |
| Array sorting | `n * log2(n)` |
| Matrix multiplication | `n^3` |
| File checksum | input bytes |

`src/predictor.cpp` implements the same transformations in C++. It loads `ml/model_coefficients.csv`; Python is not needed during normal C++ execution after training. Estimates below 0.001 ms are clamped to 0.001 ms. Non-ML policies run without a model. ML-SJF reports a clear error when the coefficient file is missing or incomplete.

The C++ data collector times real `run_workload` calls with `steady_clock`, records 200 observations (10 observations at five sizes per workload), and includes checksums in the CSV. File inputs are prepared before timing; file reads, sorting input generation, and matrix input generation are timed. The Python script validates rows and features, holds out all observations at each workload's largest size to avoid repeated-instance leakage, fits on smaller sizes, and compares against a training-mean baseline. See [machine_learning.md](docs/machine_learning.md).

### Measured held-out model evaluation

Results from the current 200-row dataset. The test set for each type contains 10 observations at its largest size.

| Workload | MAE (ms) | RMSE (ms) | R² | Mean-baseline MAE (ms) |
|---|---:|---:|---:|---:|
| Text processing | 13.569 | 16.017 | -1.653 | 63.523 |
| Array sorting | 8.224 | 18.598 | -0.127 | 33.343 |
| Matrix multiplication | 0.274 | 0.283 | -1.699 | 0.743 |
| File checksum | 3.432 | 4.254 | -1.207 | 52.006 |

The regression's absolute errors are lower than this simple baseline for this split. Negative R² for every workload shows that it does not explain the variation among held-out timings well. This is useful evidence about the limitations of the simple model, not a claim of a robust predictor.

## Controlled benchmark results

The Release benchmark uses balanced and long-heavy batches, 1/2/4/8 workers, one warm-up per configuration, and five measured repetitions. Configuration order is shuffled with seed `20261221`. It checks that each policy produces the same task-ID-to-checksum map. The table shows the median across five runs for four workers; wait P95 is the median of each run's per-task P95.

| Distribution | Policy | Avg wait (ms) | P95 wait (ms) | Avg turnaround (ms) | Makespan (ms) | Throughput (tasks/s) | Prediction MAE (ms) |
|---|---|---:|---:|---:|---:|---:|---:|
| Balanced | FCFS | 5.129 | 19.759 | 16.093 | 74.725 | 267.65 | — |
| Balanced | Priority | 11.722 | 35.094 | 22.833 | 69.274 | 288.71 | — |
| Balanced | Smallest input | 3.957 | 19.354 | 14.567 | 79.778 | 250.70 | — |
| Balanced | ML-SJF | 3.703 | 17.433 | 13.926 | 75.059 | 266.46 | 0.786 |
| Long-heavy | FCFS | 38.958 | 138.623 | 59.662 | 186.799 | 171.31 | — |
| Long-heavy | Priority | 58.169 | 122.033 | 79.053 | 189.101 | 169.22 | — |
| Long-heavy | Smallest input | 23.103 | 108.932 | 44.281 | 173.061 | 184.91 | — |
| Long-heavy | ML-SJF | 23.324 | 107.362 | 44.910 | 177.048 | 180.74 | 2.151 |

These runs show a wait/turnaround trade-off, not a universal winner. Under the balanced batch, ML-SJF had lower average wait and turnaround than FCFS but a higher makespan. Under the long-heavy batch, ML-SJF and smallest-input had similar waiting and turnaround; smallest-input had the lower makespan. Differences between ML-SJF and smallest-input are small relative to run-to-run spread in several measures. Results are local observations from one Windows/MSYS2 machine, not general performance guarantees.

The experiment records average wait, median wait, P95 wait, average turnaround, makespan, throughput, model prediction MAE, and estimated worker busy percentage. It includes submission and ML inference overhead in makespan. It excludes scheduler construction and task-list creation. See [benchmark methodology](docs/benchmarking.md), [raw runs](results/benchmark_raw.csv), and [summary CSV](results/benchmark_summary.csv).

![Average waiting time by policy](results/graphs/average_wait_by_policy.png)
![Average turnaround time by policy](results/graphs/average_turnaround_by_policy.png)
![Makespan by policy](results/graphs/makespan_by_policy.png)
![Throughput by worker count](results/graphs/throughput_by_worker_count.png)
![Predicted versus actual duration](results/graphs/predicted_vs_actual.png)
![Prediction error by workload](results/graphs/prediction_error_by_workload.png)

## Build and test

Requirements for this checkout: Windows, MSYS2 UCRT64 GCC 16.1 or compatible, CMake, and Ninja. Add the MSYS2 UCRT64 `bin` directory and the CMake/Ninja directories to `PATH`, then run these commands from the repository root in PowerShell:

```powershell
cmake -G Ninja -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++
cmake --build build --parallel 4
$env:SCHEDULER_FILE_PROCESSOR = (Join-Path (Get-Location) 'build\file_processor.exe')
ctest --test-dir build --output-on-failure
```

The tests cover task values and exceptions, concurrent producers, unique task IDs, exactly-once draining, repeated shutdown, rejection after shutdown, all policy orders and tie-breaks, predictor calculations and missing models, real sorting/matrix/text/CRC checks, and file-processor CSV/JSON/equivalence integration. The Python model tests are included by CTest when `.venv` exists.

Convenience scripts can be launched through a process-scoped execution-policy bypass if local PowerShell policy blocks scripts:

```powershell
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\build.ps1
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\test.ps1
& powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\demo.ps1
```

## Python setup and experiments

The local verification used MSYS2's UCRT64 Python and packages (NumPy, pandas, scikit-learn, matplotlib), with a project-local venv that can see those MSYS2 packages:

```powershell
python -m venv --system-site-packages .venv
$env:MPLCONFIGDIR = Join-Path (Get-Location) '.cache\matplotlib'
New-Item -ItemType Directory -Path $env:MPLCONFIGDIR -Force | Out-Null
& '.\.venv\bin\python.exe' -m unittest discover -s ml -p 'test_*.py' -v
```

`ml/requirements.txt` lists the Python dependencies for a regular pip-managed virtual environment. In the MSYS2 setup above, the matching packages are installed through MSYS2 and are visible through `--system-site-packages`.

Collect and evaluate a fresh model, cross-check predictions, benchmark and regenerate graphs:

```powershell
& 'build\scheduler_demo.exe' --generate-training-data --training-csv results\training_data.csv --data-dir workload_data\training
& '.\.venv\bin\python.exe' ml\train_model.py --data results\training_data.csv --model ml\model_coefficients.csv --results-dir results
& 'build\scheduler_demo.exe' --verify-model --model ml\model_coefficients.csv --cases results\prediction_cases.csv
& 'build\scheduler_benchmark.exe' --model ml\model_coefficients.csv --data-dir workload_data\benchmark --results-dir results
& '.\.venv\bin\python.exe' scripts\generate_plots.py --results-dir results
```

Or run the full sequence with `scripts\benchmark.ps1` using the process-scoped command above. C++ usage examples:

```powershell
& 'build\scheduler_demo.exe' --help
& 'build\scheduler_demo.exe' --demo --policy fcfs --threads 4
& 'build\scheduler_demo.exe' --demo --policy priority --threads 4
& 'build\scheduler_demo.exe' --demo --policy smallest --threads 4
& 'build\scheduler_demo.exe' --demo --policy ml-sjf --threads 4 --model ml\model_coefficients.csv
```

The existing file application can be run on an explicit synthetic directory:

```powershell
& 'build\dataset_generator.exe' small workload_data\file_demo
& 'build\file_processor.exe' --input workload_data\file_demo --threads 4 --duplicates --keyword 'machine learning' --extensions .txt --export results\file_report.csv
```

`--export` also supports JSON output by using a `.json` file extension.

## Limitations and future work

- One linear feature per workload ignores cache state, CPU model, operating-system scheduling, contention, and file contents.
- The synthetic batches are small and the benchmark is a preloaded batch experiment. It does not model online arrivals, cancellation, or preemption.
- The scheduler uses a fixed worker count; it has no work stealing or dynamic resizing.
- Smallest-input-first compares bytes even for CPU-bound tasks. File processing retains per-file metadata for duplicate grouping and reports.
- The model's negative held-out R² values and local benchmark variability should be considered when interpreting results.
- Future work could collect broader workload sizes, repeat measurements across machines, add confidence intervals, and evaluate whether a richer but still interpretable model improves generalization.

Substantial AI assistance was used during development. The goal was to inspect, verify, and learn the implementation rather than present it as academically novel or production ready.

The `learning/` directory is intentionally ignored by Git and contains a project walkthrough, C++ and ML explanations, 30 interview questions with answers, and five independent exercises. No license has been selected or added.
