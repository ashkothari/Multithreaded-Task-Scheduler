# Benchmark methodology

The `scheduler_benchmark` executable compares FCFS, priority, smallest-input-first, and ML-SJF at 1, 2, 4, and 8 fixed workers. It runs a balanced batch and a long-heavy batch. The balanced batch contains 20 tasks with five sizes of each of the four workload types. The long-heavy batch contains 32 tasks and repeats the largest size four times per type. Every policy and worker-count cell receives an identical task list, seeds, and files within its distribution.

Each cell receives one warm-up and five measured runs. The order of configurations is shuffled with a fixed seed before each round. All tasks are submitted while the scheduler is paused; workers start only after the complete batch has been submitted. Scheduling is non-preemptive. The workload callable is identical under every policy.

## Timed work

The end-to-end timer starts immediately before task submissions and ends after all workers have joined and futures have been read. It includes queue submission and ML inference, so inference overhead is included for ML-SJF. It excludes scheduler construction and initial task-list/file creation. Task actual duration includes text/checksum file reads and sorting/matrix input generation. The same synthetic input files are reused by every configuration.

Arrival is recorded at each call to `submit`; therefore, a task can accumulate waiting time while the remainder of the controlled batch is being submitted. This behavior is the same for every policy. It differs from online scheduling with concurrent arrivals.

## Measures

- Average wait, median wait, and P95 wait: per-task time from submission to callback start.
- Average turnaround: per-task submission to callback completion.
- Makespan: measured wall time for the full batch, including prediction and submission overhead.
- Throughput: completed tasks divided by makespan, in tasks per second.
- Prediction MAE: mean absolute difference between ML predicted milliseconds and actual callback milliseconds. It is only meaningful for ML-SJF rows.
- Worker busy percentage: sum of callback durations divided by makespan times worker count.

The benchmark checks task ID to output-checksum maps against direct reference executions. It aborts instead of exporting results if outputs differ. `results/benchmark_raw.csv` contains warm-ups and measured runs; `results/benchmark_summary.csv` contains medians of the five measured runs.

`scripts/generate_plots.py` uses those saved measurements. Policy charts show the configured worker count and error bars from run-to-run standard deviation. Throughput charts include all worker counts. The prediction charts use held-out training observations, not benchmark results.

## Interpretation cautions

Smaller predicted tasks can reduce mean wait or turnaround while pushing long tasks later. Makespan is a separate measure and can move in the opposite direction. Small workload batches and operating-system scheduling noise can dominate short tasks. The dataset is synthetic, filesystem caching affects file workloads, and one machine cannot establish general performance. Report measured values and variability rather than describing ML-SJF as a winner by design.
