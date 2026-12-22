"""Unit tests for feature construction and size-held-out model evaluation."""

from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

import numpy as np
import pandas as pd

from train_model import expected_feature, fit_and_evaluate, load_data


def sample_rows() -> pd.DataFrame:
    records = []
    task_id = 1
    for workload in ("text_processing", "array_sorting", "matrix_multiplication", "file_checksum"):
        for size_index, input_bytes in enumerate((100, 400, 900)):
            for repetition in range(3):
                dimension = (size_index + 1) * 10 if workload in ("array_sorting", "matrix_multiplication") else 0
                if workload == "array_sorting":
                    feature = dimension * np.log2(dimension)
                elif workload == "matrix_multiplication":
                    feature = dimension**3
                else:
                    feature = input_bytes
                duration = 1.0 + feature * 0.001 + repetition * 0.01
                records.append(
                    {
                        "task_id": task_id,
                        "workload_type": workload,
                        "input_size_bytes": input_bytes,
                        "dimension": dimension,
                        "complexity": feature,
                        "actual_execution_ms": duration,
                        "worker_count": 1,
                        "random_seed": task_id * 7,
                        "instance_id": f"{workload}-{size_index}-{repetition}",
                    }
                )
                task_id += 1
    return pd.DataFrame(records)


class TrainModelTests(unittest.TestCase):
    def test_features_match_documented_transforms(self) -> None:
        frame = pd.DataFrame(
            {
                "workload_type": ["text_processing", "array_sorting", "matrix_multiplication", "file_checksum"],
                "input_size_bytes": [32, 999, 999, 64],
                "dimension": [0, 8, 10, 0],
            }
        )
        self.assertEqual(expected_feature(frame).tolist(), [32.0, 24.0, 1000.0, 64.0])

    def test_largest_input_sizes_are_held_out_without_instance_leakage(self) -> None:
        coefficients, metrics, evaluation = fit_and_evaluate(sample_rows(), seed=11)
        self.assertEqual(len(coefficients), 4)
        self.assertTrue((metrics["train_samples"] == 6).all())
        self.assertTrue((metrics["test_samples"] == 3).all())
        self.assertEqual(len(evaluation), 12)
        for workload in coefficients["workload_type"]:
            rows = evaluation.loc[evaluation["workload_type"] == workload]
            self.assertTrue(rows["input_size_bytes"].eq(900).all())

    def test_loader_drops_invalid_rows_but_rejects_feature_mismatch(self) -> None:
        rows = sample_rows()
        rows.loc[0, "actual_execution_ms"] = np.nan
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "training.csv"
            rows.to_csv(path, index=False)
            loaded, dropped = load_data(path)
            self.assertEqual(dropped, 1)
            self.assertEqual(len(loaded), len(rows) - 1)
            rows.loc[1, "complexity"] = -42
            rows.to_csv(path, index=False)
            with self.assertRaisesRegex(ValueError, "complexity column"):
                load_data(path)


if __name__ == "__main__":
    unittest.main()
