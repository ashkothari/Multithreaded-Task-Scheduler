# Machine learning workflow

This project uses four ordinary one-feature linear regressions. Each model predicts execution time in milliseconds for one workload type. A separate model keeps the feature and unit easy to inspect and avoids mixing unrelated units such as bytes and matrix operations.

For a workload with complexity feature `x`, the model is:

```text
predicted_ms = bias_ms + weight_ms_per_feature * x
```

The features are:

| Workload | Feature `x` | Meaning |
|---|---:|---|
| Text processing | input bytes | streaming work scales roughly with bytes read |
| Array sorting | `n * log2(n)` | comparison-sort growth estimate |
| Matrix multiplication | `n^3` | operation-count estimate for the triple loop |
| File checksum | input bytes | streaming checksum work scales roughly with bytes read |

The C++ `Predictor` and Python script use the same transformations. The model CSV contains `workload_type,bias_ms,weight_ms_per_feature`. At runtime, C++ loads these values without starting Python. A predicted duration below 0.001 ms is clamped to 0.001 ms so queue ordering never receives a nonpositive physical duration. A missing or incomplete model prevents ML-SJF from starting; the other policies do not require coefficients.

## Real measurements

`scheduler_demo.exe --generate-training-data` calls the same workload functions used by the scheduler. It measures each callback using `steady_clock` and writes 200 rows: 10 observations at each of five sizes for each workload. Synthetic text files are created before the timer starts. File reading, sorting input generation, and matrix input generation are inside the timed callback. The CSV records task ID, type, bytes, dimension, derived feature, duration, worker count, seed, instance identifier, and an output checksum.

`ml/train_model.py` validates required columns, finite numeric values, positive durations, workload names, and that each saved complexity value matches the documented transform. Invalid or missing rows are dropped and counted. It holds out every observation at the largest input size for each workload, which prevents repeated observations of the same size/instance from leaking into training. Models train on the smaller sizes and are evaluated by extrapolating to the held-out size. This is intentionally a difficult test for a simple linear model.

The script reports MAE, RMSE, and R-squared where defined, then compares with a baseline that predicts the training-set mean duration for that workload. It writes `ml/model_coefficients.csv`, `results/prediction_metrics.csv`, held-out predictions, and model graphs. No performance or prediction-quality claim should be made unless these results support it.

## Cross-language check

The training script writes `results/prediction_cases.csv`. Run `scheduler_demo.exe --verify-model` after training. C++ loads the exported coefficient file, rebuilds each feature, and checks the prediction against Python within a scale-aware floating-point tolerance. This checks both coefficient serialization and the duplicated feature formulas.
