# File processing

`file_processor` starts only when given an explicit input directory. It recursively discovers regular files, skips directory symlinks, and can filter by comma-separated extension. Traversal submits jobs incrementally; at most twice the worker count of futures is retained at once. Each worker analyzes one file using 64 KiB reads, computes line/word totals and case-insensitive keyword hits, then returns a small result record. Sequential mode invokes the same analyzer directly.

Duplicate detection groups successful results by size, computes streaming 64-bit FNV-1a hashes for candidate groups, then compares bytes in 64 KiB buffers. A hash match alone is never reported as a duplicate. The app only reads inputs.

The fixed-size content buffer is O(64 KiB) per active worker. Outstanding task/future metadata is O(workers). The current report and duplicate implementation retains O(files) result records and O(files) paths in the candidate group map; this is a known limit for directories with extreme file counts. It does not keep file contents in memory.

Text classification uses the presence of NUL bytes as a binary heuristic. Word counting treats `std::isspace` bytes as separators and is not Unicode word segmentation. Line counting counts newline-terminated lines and a final non-newline-terminated line.

CSV and JSON exports contain per-file results. A `.json` export path selects JSON; other extensions produce CSV. Example commands from the repository root:

```powershell
& 'build\file_processor.exe' --input sample_data --threads 4 --duplicates --keyword "machine learning" --extensions .txt --report workload_data\file_report.html --export workload_data\results.csv
& 'build\file_processor.exe' --input sample_data --sequential --export workload_data\results.json
```
