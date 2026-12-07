#!/usr/bin/env bash
# locality.sh - working-set experiment for the "dense" vs "sort" strategies.
#
# Keeps the log at a fixed number of sets and grows the number of lifters, so
# the dense stats table grows from ~1 MB (fits in L2) through the L3 size to
# hundreds of MB (DRAM). For each size it runs the real optimized binary with
# LIFTLOG_STRATEGY forced to each strategy and records the median process_ms
# (the stats phase only; loading is the same for both).
#
# Output: results/locality.csv
#   users,table_mb,strategy,median_process_ms,ns_per_set
#
# Environment overrides: SETS (default 2000000), RUNS (default 7),
#                        USERS_LIST (default "1000 5000 10000 20000 50000 100000 200000")
set -euo pipefail
cd "$(dirname "$0")/.."

SETS=${SETS:-2000000}
RUNS=${RUNS:-7}
USERS_LIST=${USERS_LIST:-"1000 5000 10000 20000 50000 100000 200000"}
EXERCISES=20   # gen_log uses 20 exercise names

gcc -O2 -Wall gen_log.c -o gen_log
gcc -O2 -Wall optimized.c -o optimized
mkdir -p data results

median() {
    sort -g | awk '{a[NR]=$1} END {
        if (NR % 2) printf "%.2f", a[(NR+1)/2];
        else printf "%.2f", (a[NR/2] + a[NR/2+1]) / 2 }'
}

out=results/locality.csv
echo "users,table_mb,strategy,median_process_ms,ns_per_set" > "$out"
for users in $USERS_LIST; do
    log="data/locality_${SETS}_${users}.csv"
    [[ -f "$log" ]] || ./gen_log "$SETS" "$users" "$log"
    # Dense table bytes: rows * (exercises * 24-byte Acc + 64 weeks * 8 bytes)
    table_mb=$(awk -v u="$users" -v e="$EXERCISES" 'BEGIN { printf "%.2f", (u + 1) * (e * 24 + 64 * 8) / 1048576 }')
    for strategy in dense sort; do
        times=""
        for ((r = 1; r <= RUNS; r++)); do
            t=$(LIFTLOG_STRATEGY=$strategy ./optimized "$log" 2>&1 >/dev/null |
                sed -E 's/.*process_ms=([0-9.]+).*/\1/')
            ((r > 1)) && times+="$t"$'\n'          # first run is a warmup
        done
        med=$(printf "%s" "$times" | median)
        ns=$(awk -v m="$med" -v n="$SETS" 'BEGIN { printf "%.1f", m * 1e6 / n }')
        echo "$users,$table_mb,$strategy,$med,$ns" | tee -a "$out"
    done
    rm -f "$log"          # each log is ~70 MB; regenerate on the next run
done
echo "wrote $out"
