# Concurrency and task lifecycle

`Scheduler` creates a fixed number of `std::thread` workers in its constructor. A worker does not spin while the queue is empty. It waits on `condition_variable::wait` with a predicate, which also handles spurious wakeups.

## Shared state

`Scheduler::mutex_` protects the queue, stopping/paused flags, submission sequence, and in-memory metrics. Submission and queue selection happen under this mutex. The task callable always runs after the worker releases it; a slow file read or matrix multiplication therefore cannot block another producer from submitting.

The task queue uses a `std::priority_queue`. Its comparator implements the selected non-preemptive policy. Equal policy keys use the sequence number, so ordering is stable. Running tasks are not interrupted when a new task arrives.

## Futures and exceptions

The templated `submit` wraps a callable in `std::packaged_task<Result()>`. Its future contains the returned value. If the callback throws, `packaged_task` stores the exception and rethrows it from `future.get()`. A shared atomic flag lets the worker also record the task as failed without consuming the caller's exception.

If submission happens after shutdown, `submit` throws before returning a future. An empty callback is rejected as invalid.

## Shutdown

`shutdown()` sets the stopping flag, clears the paused state and notifies every worker. A worker exits only when shutdown is requested and the queue is empty. Thus tasks accepted before shutdown drain once, even if shutdown was called while a test or benchmark batch was paused. Calling shutdown more than once is safe. `wait()` joins each worker; coordinating calls to `wait()` from multiple threads is not supported.

## Timing and logging

The scheduler uses `steady_clock` for arrival, start and completion timestamps. Wait is start minus arrival; actual execution is completion minus start; turnaround is completion minus arrival. Metrics are copied while holding `mutex_`. Optional CSV output uses a separate logging mutex and happens after releasing the queue mutex.

The callback can outlive the submitting thread, so its captured objects must remain valid. The submitted callables in this repository capture task metadata and file paths by value. Filesystem inputs are read-only.

## Worker identity

Worker IDs are zero-based indices from the scheduler's fixed worker vector. They identify which thread ran each callback; they do not imply CPU-core affinity.
