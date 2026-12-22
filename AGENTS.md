# Repository instructions

- Read `readme.md`, `PROGRESS.md`, and the relevant source before changing code. Keep the checkpoint current when a milestone or verification result changes.
- Preserve a buildable C++20 project and use the existing MSYS2 UCRT64 GCC toolchain. Prefer small, readable changes and standard-library facilities.
- Keep `Scheduler` a fixed-size worker pool. Protect queue state and scheduler metrics with `Scheduler::mutex_`; never execute callbacks while holding it.
- Shutdown must reject new submissions, drain every accepted task exactly once, and join workers. Preserve `std::future` value and exception behavior.
- Keep workload inputs deterministic and synthetic. File-processing commands must take an explicit root directory and must not modify input files.
- Measure actual workload results. Do not use sleep callbacks as benchmark work, fabricate training/benchmark results, or claim prediction/performance improvements without saved measurements.
- Keep generated input files under ignored `workload_data/`. Preserve small, real coefficient, evaluation, benchmark-summary, and graph outputs under `ml/` or `results/` when they help review the project.
- Do not commit, push, merge, install dependencies, or change machine-wide configuration unless the user explicitly authorizes it.
- Do not add a license without the user's selection.
