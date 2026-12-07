#!/usr/bin/env bash
# bench.sh - build every variant, generate logs, benchmark, check outputs.
#
# For each input size and each program variant: run RUNS times on the same
# file, drop the first run as a warmup, and report medians of the rest.
# Every variant's report is compared byte-for-byte with baseline -O2.
#
# Variants (name = source + flags):
#   baseline_O0/O2/O3   baseline.c                  the naive version
#   mvp_O2              experiments/optimized_mvp.c the Unit 11 MVP
#   optimized_O0/O2/O3  optimized.c                 the final version
#   optimized_O3native  optimized.c with -O3 -march=native
#
# Output: a summary on screen and results/bench.csv with one row per
#         (variant, size): medians of load/process/cleanup/total in ms.
#
# Environment overrides:
#   SIZES="100000 500000 1000000 2500000 5000000"   sets per log
#   USERS=10000      RUNS=10      VARIANTS="baseline_O2 optimized_O2 ..."
#
# Works in Linux/macOS shells and in Git Bash on Windows.
set -euo pipefail
cd "$(dirname "$0")"

SIZES=${SIZES:-"100000 500000 1000000 2500000 5000000"}
USERS=${USERS:-10000}
RUNS=${RUNS:-10}
VARIANTS=${VARIANTS:-"baseline_O0 baseline_O2 baseline_O3 mvp_O2 optimized_O0 optimized_O2 optimized_O3 optimized_O3native"}

source_of() { case $1 in baseline_*) echo baseline.c ;; mvp_*) echo experiments/optimized_mvp.c ;; *) echo optimized.c ;; esac; }
flags_of()  { case $1 in *_O0) echo "-O0" ;; *_O2) echo "-O2" ;; *_O3) echo "-O3" ;; *_O3native) echo "-O3 -march=native" ;; esac; }

mkdir -p bin data results
echo "Building (gcc -Wall):"
gcc -O2 -Wall gen_log.c -o bin/gen_log
for v in $(printf "%s\n" baseline_O2 $VARIANTS | sort -u); do   # baseline_O2 is the reference
    echo "  $v: gcc $(flags_of "$v") -Wall $(source_of "$v")"
    gcc $(flags_of "$v") -Wall "$(source_of "$v")" -o "bin/$v"
done

median() {
    sort -g | awk '{a[NR]=$1} END {
        if (NR % 2) printf "%.2f", a[(NR+1)/2];
        else printf "%.2f", (a[NR/2] + a[NR/2+1]) / 2 }'
}
col() { awk -v c="$1" '{print $c}' "$2" | median; }

csv=results/bench.csv
echo "variant,sets,load_ms,process_ms,cleanup_ms,total_ms,mallocs,identical" > "$csv"

for n in $SIZES; do
    log="data/log_${n}.csv"
    [[ -f "$log" ]] || bin/gen_log "$n" "$USERS" "$log"
    echo
    echo "== $n sets =="
    # Reference report from baseline -O2 (also its warmup run).
    bin/baseline_O2 "$log" > "results/ref_${n}.txt" 2> /dev/null
    for v in $VARIANTS; do
        times="results/${v}_${n}.times"
        : > "$times"
        for ((r = 1; r <= RUNS; r++)); do
            bin/"$v" "$log" > "results/${v}_${n}.txt" 2> "results/${v}_${n}.err"
            if ((r > 1)); then
                sed -E 's/.*load_ms=([0-9.]+) process_ms=([0-9.]+) cleanup_ms=([0-9.]+) total_ms=([0-9.]+).*/\1 \2 \3 \4/' \
                    "results/${v}_${n}.err" >> "$times"
            fi
        done
        same=no
        cmp -s "results/ref_${n}.txt" "results/${v}_${n}.txt" && same=yes
        mallocs=$(sed -E 's/.*mallocs=([0-9]+).*/\1/' "results/${v}_${n}.err")
        row="$v,$n,$(col 1 "$times"),$(col 2 "$times"),$(col 3 "$times"),$(col 4 "$times"),$mallocs,$same"
        echo "$row" >> "$csv"
        printf "  %-20s total %10s ms   (load %9s  process %9s)  identical=%s\n" \
            "$v" "$(col 4 "$times")" "$(col 1 "$times")" "$(col 2 "$times")" "$same"
        rm -f "results/${v}_${n}.txt"
    done
done

echo
echo "Speedup of optimized_O2 over baseline_O2 (median total time):"
printf "%-10s | %12s | %12s | %8s\n" "Sets" "Baseline ms" "Optimized ms" "Speedup"
for n in $SIZES; do
    b=$(awk -F, -v n="$n" '$1=="baseline_O2" && $2==n {print $6}' "$csv")
    o=$(awk -F, -v n="$n" '$1=="optimized_O2" && $2==n {print $6}' "$csv")
    [[ -n "$b" && -n "$o" ]] && printf "%-10s | %12s | %12s | %7.1fx\n" "$n" "$b" "$o" "$(awk -v b="$b" -v o="$o" 'BEGIN{print b/o}')"
done
echo
echo "Full results: $csv"
