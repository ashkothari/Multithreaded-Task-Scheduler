#!/usr/bin/env python3
"""Create the portfolio graphs from saved benchmark and model evaluation CSVs."""

from __future__ import annotations

import argparse
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd


ROOT = Path(__file__).resolve().parents[1]
POLICY_ORDER = ("fcfs", "priority", "smallest_input", "ml_sjf")
COLORS = {"fcfs": "#4477aa", "priority": "#ee9933", "smallest_input": "#228866", "ml_sjf": "#aa4499"}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results-dir", type=Path, default=ROOT / "results")
    parser.add_argument("--workers", type=int, default=4, help="worker count for the policy comparison graphs")
    return parser.parse_args()


def policy_bars(summary: pd.DataFrame, raw: pd.DataFrame, results: Path, workers: int,
                field: str, spread_field: str, ylabel: str, title: str, filename: str) -> None:
    selected = summary.loc[summary["workers"] == workers]
    distributions = sorted(selected["distribution"].unique())
    x = np.arange(len(POLICY_ORDER), dtype=float)
    width = 0.34 if len(distributions) > 1 else 0.65
    figure, axis = plt.subplots(figsize=(8.4, 5.0), constrained_layout=True)
    for index, distribution in enumerate(distributions):
        values = []
        errors = []
        for policy in POLICY_ORDER:
            row = selected.loc[(selected["distribution"] == distribution) & (selected["policy"] == policy)]
            values.append(float(row.iloc[0][field]))
            samples = raw.loc[(raw["run_type"] == "measured") & (raw["distribution"] == distribution) &
                              (raw["policy"] == policy) & (raw["workers"] == workers), spread_field]
            errors.append(float(samples.std(ddof=1)) if len(samples) > 1 else 0.0)
        offset = (index - (len(distributions) - 1) / 2.0) * width
        axis.bar(x + offset, values, width=width, yerr=errors, capsize=3, label=distribution)
    axis.set_xticks(x, POLICY_ORDER)
    axis.set(ylabel=ylabel, title=f"{title} ({workers} workers)")
    axis.legend(title="Input distribution")
    axis.grid(axis="y", alpha=0.2)
    figure.savefig(results / "graphs" / filename, dpi=160)
    plt.close(figure)


def benchmark_plots(results: Path, workers: int) -> None:
    summary_path = results / "benchmark_summary.csv"
    raw_path = results / "benchmark_raw.csv"
    if not summary_path.is_file() or not raw_path.is_file():
        raise FileNotFoundError("benchmark_summary.csv and benchmark_raw.csv must exist before plotting")
    summary = pd.read_csv(summary_path)
    raw = pd.read_csv(raw_path)
    if not raw["outputs_equivalent"].astype(str).str.lower().eq("true").all():
        raise ValueError("refusing to graph benchmark data with non-equivalent workload outputs")
    (results / "graphs").mkdir(parents=True, exist_ok=True)
    policy_bars(summary, raw, results, workers, "median_average_wait_ms", "average_wait_ms",
                "Average task waiting time (ms)", "Average wait by policy", "average_wait_by_policy.png")
    policy_bars(summary, raw, results, workers, "median_average_turnaround_ms", "average_turnaround_ms",
                "Average turnaround time (ms)", "Average turnaround by policy", "average_turnaround_by_policy.png")
    policy_bars(summary, raw, results, workers, "median_makespan_ms", "makespan_ms",
                "Total completion time (ms)", "Makespan by policy", "makespan_by_policy.png")

    figure, axes = plt.subplots(1, 2, figsize=(11.2, 4.8), constrained_layout=True, sharey=True)
    for axis, distribution in zip(axes, sorted(summary["distribution"].unique())):
        for policy in POLICY_ORDER:
            rows = summary.loc[(summary["distribution"] == distribution) & (summary["policy"] == policy)].sort_values("workers")
            axis.plot(rows["workers"], rows["median_throughput_tasks_per_second"], marker="o",
                      color=COLORS[policy], label=policy)
        axis.set(title=distribution, xlabel="Worker count", ylabel="Throughput (tasks/s)")
        axis.set_xticks(sorted(summary["workers"].unique()))
        axis.grid(alpha=0.2)
    axes[-1].legend(fontsize="small")
    figure.savefig(results / "graphs" / "throughput_by_worker_count.png", dpi=160)
    plt.close(figure)


def model_plots(results: Path) -> None:
    evaluation_path = results / "prediction_evaluation.csv"
    metrics_path = results / "prediction_metrics.csv"
    if not evaluation_path.is_file() or not metrics_path.is_file():
        raise FileNotFoundError("prediction evaluation files must exist before plotting")
    evaluation = pd.read_csv(evaluation_path)
    metrics = pd.read_csv(metrics_path)
    figure, axis = plt.subplots(figsize=(7.2, 5.2), constrained_layout=True)
    for workload, rows in evaluation.groupby("workload_type", sort=False):
        axis.scatter(rows["actual_execution_ms"], rows["predicted_execution_ms"], label=workload, alpha=0.75)
    low = min(evaluation["actual_execution_ms"].min(), evaluation["predicted_execution_ms"].min())
    high = max(evaluation["actual_execution_ms"].max(), evaluation["predicted_execution_ms"].max())
    axis.plot([low, high], [low, high], "k--", linewidth=1, label="perfect prediction")
    axis.set(xlabel="Actual execution time (ms)", ylabel="Predicted execution time (ms)", title="Held-out prediction results")
    axis.legend(fontsize="small")
    axis.grid(alpha=0.2)
    figure.savefig(results / "graphs" / "predicted_vs_actual.png", dpi=160)
    plt.close(figure)

    evaluation = evaluation.assign(abs_error_ms=(evaluation["predicted_execution_ms"] - evaluation["actual_execution_ms"]).abs())
    errors = [evaluation.loc[evaluation["workload_type"] == workload, "abs_error_ms"].to_numpy() for workload in metrics["workload_type"]]
    figure, axis = plt.subplots(figsize=(7.6, 4.8), constrained_layout=True)
    axis.boxplot(errors, tick_labels=list(metrics["workload_type"]), showfliers=False)
    axis.set(ylabel="Absolute prediction error (ms)", title="Prediction error by workload")
    axis.tick_params(axis="x", rotation=18)
    axis.grid(axis="y", alpha=0.2)
    figure.savefig(results / "graphs" / "prediction_error_by_workload.png", dpi=160)
    plt.close(figure)


def main() -> None:
    args = parse_args()
    benchmark_plots(args.results_dir, args.workers)
    model_plots(args.results_dir)
    print(f"Wrote six measured charts to {args.results_dir / 'graphs'}")


if __name__ == "__main__":
    main()
