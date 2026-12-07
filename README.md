# LiftLog: Cache-Aware Workout Log Analytics in C

LiftLog reads a large gym workout log (one line per set) and computes training
stats for every lifter:

- best estimated one-rep max per exercise (Epley: `weight × (1 + reps / 30)`)
- personal record (heaviest weight)
- total and weekly training volume (`weight × reps`), plus each lifter's best week
- set counts

The work per set is tiny, so speed depends almost entirely on how data moves
through memory. The project compares a deliberately naive **baseline** with a
cache-aware **optimized** version. For every valid input, both print a
**byte-identical** report.

**Result:** on a 5-million-set log, total time drops from 14.5 s to 0.66 s
(21.9×) with both built at `gcc -O2`. Heap allocations drop from 10,410,001 to 19.

## Files

| Path | What it is |
|---|---|
| `baseline.c` | Naive version: `fgets` + `strtok`/`atoi`/`atof`, one `malloc` per set plus a `strdup` per exercise name, sets in a linked list, per-lifter stats in a linked list searched with `strcmp`, freed node by node. |
| `optimized.c` | Final optimized version (see "How it is fast" below). |
| `gen_log.c` | Deterministic generator for synthetic logs. |
| `liftlog_common.h` | Shared monotonic timer (`clock_gettime(CLOCK_MONOTONIC)`, or `QueryPerformanceCounter` on Windows) and date helpers. |
| `bench.sh` | Builds every variant (-O0/-O2/-O3), generates logs, benchmarks them, checks that outputs match, and writes `results/bench.csv`. |
| `tests/` | Test data and `run_tests.sh` (correctness, edge cases, leak checks). |
| `experiments/locality.sh` | Cache working-set experiment that picked the dense/sort threshold. |
| `experiments/optimized_mvp.c` | The Unit 11 MVP, kept for comparison. |
| `experiments/plot_results.py` | Turns the CSV results into the charts in `docs/img/`. |
| `asm/` | Self-contained hot loops of each version for Compiler Explorer, plus their -O2 assembly. |
| `docs/results/` | The benchmark and locality results used in the report. |
| `docs/img/` | Charts and Compiler Explorer screenshots. |

## How it is fast

1. **Contiguous memory.** The log is memory-mapped (`mmap`, or
   `MapViewOfFile` on Windows). Every set becomes a 12-byte `struct Set`
   (no padding, no pointers, 5.3 per cache line) in a single array. Exercise
   names are interned once into an arena, and each set stores a 1-byte id.
2. **Hand-written one-pass parser.** It replaces `strtok`/`atoi`/`atof`/`sscanf`
   and validates every field, so malformed lines are rejected and counted.
3. **Fixed-point weights.** Weights are stored as integer hundredths. PR and
   volume become exact integer max/add operations. `weight_c / 100.0` is
   exactly the double that `atof` returns, so the report matches digit for digit.
4. **Cache-aware stats strategy.** If the per-lifter stats table fits in
   `DENSE_TABLE_BUDGET` (16 MB, measured with `experiments/locality.sh`), sets
   update it directly ("dense"). Otherwise the program radix-sorts the sets by
   lifter, so each lifter's ~1 KB accumulator stays in L1 ("sort"). The sort
   path also keeps memory bounded however large or sparse the user ids are.
5. **Work moved out of the hot loop.** The week number is computed during
   parsing, `1 + reps/30` comes from a precomputed table, and the per-set
   update is one `static inline` function.

## Input format

```
user_id,YYYY-MM-DD,exercise,weight,reps
4821,2024-03-17,Bench Press,185.0,5
```

Weeks are counted from 2024-01-01. Both LF and CRLF line endings work, and
the last line doesn't need a newline. The optimized version rejects (and
counts) any line it can't parse exactly:

- bad dates (e.g. Feb 30)
- non-numeric or negative numbers
- more than 2 decimals in a weight
- empty names, or names over 63 characters
- missing or extra fields
- values over the limits: user id ≤ 2,147,483,647, weight ≤ 1,000,000, reps ≤ 65,535, ≤ 256 distinct exercises

## Compiling

Everything compiles with no warnings under `-Wall -Wextra`. This was checked
with GCC 10.3 on Windows and GCC 13.2 on Linux, with and without `-std=c11`.

```bash
gcc -O2 -Wall baseline.c  -o baseline
gcc -O2 -Wall optimized.c -o optimized
gcc -O2 -Wall gen_log.c   -o gen_log
```

The optimization-level builds compared in the report:

```bash
gcc -O0 -Wall optimized.c -o optimized_O0
gcc -O2 -Wall optimized.c -o optimized_O2
gcc -O3 -Wall optimized.c -o optimized_O3
```

Works with GCC on Linux/macOS and with MinGW/TDM-GCC on Windows (run the
scripts from Git Bash).

## Usage

Generate a log (`NUM_SETS NUM_USERS OUTPUT [SEED]`), then run either program.
The report goes to stdout; timing and diagnostics go to stderr.

```bash
./gen_log 1000000 10000 data/log_1000000.csv
./optimized data/log_1000000.csv > optimized_report.txt
./baseline  data/log_1000000.csv > baseline_report.txt
cmp baseline_report.txt optimized_report.txt && echo "outputs identical"
```

Example on the hand-checked test log:

```
$ ./optimized tests/tiny.csv
user 1: total_volume=3440.0 best_week=1 week_volume=1360.0
  Back Squat: e1rm=233.33 pr=200.0 volume=1000.0 sets=1
  Bench Press: e1rm=133.33 pr=120.0 volume=2440.0 sets=3
user 2: total_volume=2300.0 best_week=1 week_volume=2300.0
  Deadlift: e1rm=316.67 pr=300.0 volume=2300.0 sets=2
```

stderr carries one line of timing and memory diagnostics (this example is
a single 5M-set run):

```
optimized: sets=5000000 load_ms=691.96 process_ms=102.30 cleanup_ms=8.31 total_ms=802.57 mallocs=19 frees=19 skipped=0 strategy=dense
```

- `load_ms`: map and parse the file. `process_ms`: the stats. `cleanup_ms`: free everything.
- `mallocs` / `frees`: every allocation is counted; equal numbers mean nothing leaked.
- `skipped`: malformed lines rejected. `strategy`: `dense` or `sort`.

Exit status: 0 on success, 1 for a usage or I/O error, 2 if the input exceeds a limit.
An empty file prints nothing and exits 0.

To force a strategy (for experiments and tests only):
`LIFTLOG_STRATEGY=sort ./optimized log.csv`.

## Tests

```bash
./tests/run_tests.sh
```

21 checks:

- All three programs compile with no warnings under `-Wall -Wextra`.
- Both programs match the hand-checked `tests/tiny_expected.txt`.
- `tests/edge_cases.csv` (blank lines, CRLF, no final newline, leap day, 0 reps, out-of-range dates and 14 kinds of malformed line) gives the same report as the baseline on only the valid lines, with all 14 bad lines counted.
- Sparse ids up to 2,147,483,647 pick the sort strategy and match `tests/sparse_ids_expected.txt`.
- An empty file gives no output and exit 0; a missing file or no argument exits 1.
- Both strategies and the -O0 build match the baseline on a generated log.
- Every run frees exactly what it allocated.

## Benchmarks

```bash
./bench.sh                       # about 15 minutes; logs up to 5M sets (~170 MB)
SIZES="100000 1000000" RUNS=5 VARIANTS="baseline_O2 optimized_O2" ./bench.sh
./experiments/locality.sh        # dense vs sort as the table grows
python experiments/plot_results.py   # charts -> docs/img/ (needs matplotlib)
```

For each size, every variant runs 10 times on the same file. The first run
is dropped as a warmup, and the CSV holds the medians of the remaining 9.
Every variant's report is compared byte for byte with the baseline -O2
report. `data/`, `results/` and `bin/` are git-ignored; the results used in
the write-up are copied to `docs/results/`.

## Performance summary

Measured on an Intel i7-11800H (48 KB L1d, 1.25 MB L2, 24 MB L3), Windows 11,
GCC 10.3, 10,000 lifters. Median of 9 runs; every report is identical to the
baseline.

| Sets | Baseline -O2 (ms) | MVP -O2 (ms) | Final -O2 (ms) | Speedup vs baseline |
|---:|---:|---:|---:|---:|
| 100,000 | 288.9 | 209.5 | 32.9 | 8.8× |
| 500,000 | 2,592.4 | 647.6 | 89.8 | 28.9× |
| 1,000,000 | 3,320.6 | 1,216.5 | 259.0 | 12.8× |
| 2,500,000 | 10,631.4 | 3,346.1 | 349.0 | 30.5× |
| 5,000,000 | 14,505.0 | 6,968.5 | 662.8 | 21.9× |

At 5M sets, by phase:

- Stats: 7,252 ms → 99 ms (74×).
- Load: 7,283 ms → 538 ms (13.5×). Parsing is now 83% of the remaining time.
- Cleanup: 513 ms → 9 ms (10,410,001 frees → 19).

Compiler levels for `optimized.c` at 5M sets:

| -O0 | -O2 | -O3 | -O3 -march=native |
|---:|---:|---:|---:|
| 2,602.6 ms | 662.8 ms (3.9× over -O0) | 633.6 ms | 660.3 ms |

-O2 makes the optimized code about 4× faster but the baseline only 1.14×,
because the baseline is limited by memory, not instructions. -O3 does not
beat -O2 reliably: the hot loop's scattered updates can't be vectorized.

![Runtime vs input size](docs/img/chart_scaling.png)
![Cache working-set experiment](docs/img/chart_locality.png)

The baseline's timings were noisy (the machine had little free RAM during
the run), which is why medians are reported. The full analysis covers
assembly, cache behavior and ARM vs x86. It is in the separately submitted
write-up.
