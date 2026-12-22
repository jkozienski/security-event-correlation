#!/usr/bin/env bash
# Load balance of the MPI backend with a short window and a time-ordered or shuffled
# history. Both orders give the same results; with a good split they also scale alike.
# results/t14/wsl/mpi_balance_blocks.csv holds the same test for the earlier split into
# contiguous blocks. Linux/WSL with Open MPI.
# Usage: benchmarks/mpi_balance.sh BUILD_DIR OUTPUT.csv
set -euo pipefail
build=$1 out=$2 work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$build/generate_events" --count 200000 --query-count 1000 --history "$work/sorted.csv" --queries "$work/queries.csv" >/dev/null
{ head -1 "$work/sorted.csv"; tail -n +2 "$work/sorted.csv" | shuf --random-source=<(yes 2>/dev/null); } > "$work/shuffled.csv"
options="--queries $work/queries.csv --mode threshold --threshold 0.8 --window 36000"
cmp <("$build/main" $options --history "$work/sorted.csv") <("$build/main" $options --history "$work/shuffled.csv")
echo "history_order,processes,repeat,core_s" > "$out"
for repeat in 0 1 2 3 4 5 6 7; do # repeat 0 is a warm-up
  for order in sorted shuffled; do
    for n in 1 6; do
      seconds=$(mpiexec --use-hwthread-cpus --bind-to none -n $n "$build/main" --backend mpi $options \
        --history "$work/$order.csv" --timing 1 2>&1 >/dev/null | sed -n 's/.*core_seconds=\([0-9.]*\).*/\1/p')
      [ "$repeat" = 0 ] || echo "$order,$n,$repeat,$seconds" >> "$out"
    done
  done
done
