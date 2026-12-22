#!/usr/bin/env python3
"""Fit one small linear execution-time model per scheduler workload."""

from __future__ import annotations

import argparse
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
import pandas as pd
from sklearn.linear_model import LinearRegression
from sklearn.metrics import mean_absolute_error, mean_squared_error, r2_score


ROOT = Path(__file__).resolve().parents[1]
WORKLOADS = ("text_processing", "array_sorting", "matrix_multiplication", "file_checksum")
REQUIRED = {
    "task_id",
    "workload_type",
    "input_size_bytes",
    "dimension",
    "complexity",
    "actual_execution_ms",
    "worker_count",
    "random_seed",
    "instance_id",
}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, default=ROOT / "results" / "training_data.csv")
    parser.add_argument("--model", type=Path, default=ROOT / "ml" / "model_coefficients.csv")
    parser.add_argument("--results-dir", type=Path, default=ROOT / "results")
    parser.add_argument("--seed", type=int, default=20261221)
    return parser.parse_args()


def expected_feature(frame: pd.DataFrame) -> pd.Series:
    result = frame["input_size_bytes"].astype(float).copy()
    sorting = frame["workload_type"].eq("array_sorting")
    matrix = frame["workload_type"].eq("matrix_multiplication")
    n = frame["dimension"].astype(float)
    result.loc[sorting] = n.loc[sorting] * np.log2(n.loc[sorting].clip(lower=1.0))
    result.loc[matrix] = n.loc[matrix] ** 3
    return result


def load_data(path: Path) -> tuple[pd.DataFrame, int]:
    if not path.is_file():
        raise FileNotFoundError(f"training data not found: {path}")
    data = pd.read_csv(path)
    missing = REQUIRED.difference(data.columns)
    if missing:
        raise ValueError(f"training CSV is missing columns: {', '.join(sorted(missing))}")

    original_count = len(data)
    numeric = ("task_id", "input_size_bytes", "dimension", "complexity", "actual_execution_ms", "worker_count", "random_seed")
    for column in numeric:
        data[column] = pd.to_numeric(data[column], errors="coerce")
    data["workload_type"] = data["workload_type"].astype("string")
    data["instance_id"] = data["instance_id"].astype("string")
    data = data.dropna(subset=list(REQUIRED)).copy()
    finite = np.ones(len(data), dtype=bool)
    for column in numeric:
        finite &= np.isfinite(data[column].to_numpy(dtype=float))
    valid = finite
    valid &= data["workload_type"].isin(WORKLOADS).to_numpy()
    valid &= (data["input_size_bytes"] >= 0).to_numpy()
    valid &= (data["dimension"] >= 0).to_numpy()
    valid &= (data["actual_execution_ms"] > 0).to_numpy()
    valid &= (data["worker_count"] > 0).to_numpy()
    valid &= data["instance_id"].str.len().gt(0).to_numpy()
    data = data.loc[valid].copy()
    if data.empty:
        raise ValueError("no valid positive-duration observations remain after validation")

    computed = expected_feature(data)
    if not np.allclose(data["complexity"].to_numpy(dtype=float), computed.to_numpy(dtype=float), rtol=1e-10, atol=1e-8):
        raise ValueError("the CSV complexity column does not match the documented feature transformations")
    return data, original_count - len(data)


def fit_and_evaluate(data: pd.DataFrame, seed: int) -> tuple[pd.DataFrame, pd.DataFrame, pd.DataFrame]:
    coefficients: list[dict[str, float | str]] = []
    metrics: list[dict[str, float | str | int]] = []
    predictions: list[pd.DataFrame] = []

    for workload in WORKLOADS:
        rows = data.loc[data["workload_type"] == workload].copy()
        features = np.sort(rows["complexity"].unique())
        if len(features) < 3:
            raise ValueError(f"{workload} needs at least three distinct input sizes; found {len(features)}")
        held_out_feature = float(features[-1])
        train = rows.loc[rows["complexity"] < held_out_feature].sample(frac=1.0, random_state=seed)
        test = rows.loc[rows["complexity"] == held_out_feature].copy()
        if train.empty or test.empty:
            raise ValueError(f"cannot make a size-held-out split for {workload}")
        if set(train["instance_id"]).intersection(test["instance_id"]):
            raise ValueError(f"workload instance leakage detected for {workload}")

        model = LinearRegression()
        model.fit(train[["complexity"]], train["actual_execution_ms"])
        predicted = np.maximum(0.001, model.predict(test[["complexity"]]))
        baseline_value = max(0.001, float(train["actual_execution_ms"].mean()))
        actual = test["actual_execution_ms"].to_numpy(dtype=float)
        baseline = np.full(actual.shape, baseline_value)
        r2 = float(r2_score(actual, predicted)) if len(actual) > 1 and np.ptp(actual) > 0.0 else float("nan")

        coefficients.append(
            {
                "workload_type": workload,
                "bias_ms": float(model.intercept_),
                "weight_ms_per_feature": float(model.coef_[0]),
            }
        )
        metrics.append(
            {
                "workload_type": workload,
                "train_samples": len(train),
                "test_samples": len(test),
                "held_out_complexity": held_out_feature,
                "mae_ms": float(mean_absolute_error(actual, predicted)),
                "rmse_ms": float(np.sqrt(mean_squared_error(actual, predicted))),
                "r_squared": r2,
                "baseline_mae_ms": float(mean_absolute_error(actual, baseline)),
                "baseline_rmse_ms": float(np.sqrt(mean_squared_error(actual, baseline))),
            }
        )
        evaluation = test[["workload_type", "instance_id", "input_size_bytes", "dimension", "complexity", "actual_execution_ms"]].copy()
        evaluation["predicted_execution_ms"] = predicted
        evaluation["baseline_prediction_ms"] = baseline_value
        predictions.append(evaluation)

    return pd.DataFrame(coefficients), pd.DataFrame(metrics), pd.concat(predictions, ignore_index=True)


def write_graphs(evaluation: pd.DataFrame, metrics: pd.DataFrame, graph_dir: Path) -> None:
    graph_dir.mkdir(parents=True, exist_ok=True)
    actual = evaluation["actual_execution_ms"].to_numpy(dtype=float)
    predicted = evaluation["predicted_execution_ms"].to_numpy(dtype=float)
    low = float(min(actual.min(), predicted.min()))
    high = float(max(actual.max(), predicted.max()))

    figure, axis = plt.subplots(figsize=(7.2, 5.2), constrained_layout=True)
    for workload in WORKLOADS:
        selected = evaluation.loc[evaluation["workload_type"] == workload]
        axis.scatter(selected["actual_execution_ms"], selected["predicted_execution_ms"], label=workload, alpha=0.75)
    axis.plot([low, high], [low, high], "k--", linewidth=1, label="perfect prediction")
    axis.set(xlabel="Actual execution time (ms)", ylabel="Predicted execution time (ms)", title="Held-out input-size predictions")
    axis.legend(fontsize="small")
    axis.grid(alpha=0.2)
    figure.savefig(graph_dir / "predicted_vs_actual.png", dpi=160)
    plt.close(figure)

    errors = evaluation.assign(abs_error_ms=(evaluation["predicted_execution_ms"] - evaluation["actual_execution_ms"]).abs())
    grouped = errors.groupby("workload_type")["abs_error_ms"].mean().reindex(WORKLOADS)
    figure, axis = plt.subplots(figsize=(7.2, 4.8), constrained_layout=True)
    axis.bar(grouped.index, grouped.values, color="#4778a8")
    axis.set(ylabel="Mean absolute error (ms)", title="Held-out prediction error by workload")
    axis.tick_params(axis="x", rotation=18)
    axis.grid(axis="y", alpha=0.2)
    figure.savefig(graph_dir / "prediction_error_by_workload.png", dpi=160)
    plt.close(figure)

    figure, axis = plt.subplots(figsize=(7.2, 4.8), constrained_layout=True)
    positions = np.arange(len(metrics))
    axis.bar(positions - 0.18, metrics["mae_ms"], width=0.36, label="Linear regression", color="#4778a8")
    axis.bar(positions + 0.18, metrics["baseline_mae_ms"], width=0.36, label="Training mean baseline", color="#d98647")
    axis.set_xticks(positions, metrics["workload_type"], rotation=18)
    axis.set(ylabel="Mean absolute error (ms)", title="Regression compared with a simple baseline")
    axis.legend()
    axis.grid(axis="y", alpha=0.2)
    figure.savefig(graph_dir / "prediction_mae_vs_baseline.png", dpi=160)
    plt.close(figure)


def main() -> None:
    args = parse_args()
    data, dropped = load_data(args.data)
    coefficients, metrics, evaluation = fit_and_evaluate(data, args.seed)
    args.model.parent.mkdir(parents=True, exist_ok=True)
    args.results_dir.mkdir(parents=True, exist_ok=True)
    coefficients.to_csv(args.model, index=False, float_format="%.17g")
    metrics.to_csv(args.results_dir / "prediction_metrics.csv", index=False, float_format="%.10g")
    evaluation.to_csv(args.results_dir / "prediction_evaluation.csv", index=False, float_format="%.17g")
    evaluation[["workload_type", "input_size_bytes", "dimension", "predicted_execution_ms"]].rename(
        columns={"predicted_execution_ms": "python_prediction_ms"}
    ).to_csv(args.results_dir / "prediction_cases.csv", index=False, float_format="%.17g")
    write_graphs(evaluation, metrics, args.results_dir / "graphs")

    print(f"Valid observations: {len(data)}; dropped invalid/missing rows: {dropped}")
    print("Held out every repeated observation at each workload's largest input size.")
    print(metrics.to_string(index=False, float_format=lambda value: f"{value:.4f}"))
    print(f"Coefficients: {args.model}")
    print(f"Evaluation CSV and graphs: {args.results_dir}")


if __name__ == "__main__":
    main()
