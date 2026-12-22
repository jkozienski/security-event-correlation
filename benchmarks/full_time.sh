#!/usr/bin/env bash
# Full processing time of the real program: every measurement is a separate run of main that
# reads its files, sets up MPI or the GPU, searches and writes the results. It also compares
# preselection (1 thread) with OpenMP on the same labelled data. Works in Linux/WSL and Git Bash.
# Each output is compared with the sequential one. Backends missing from the build are left out.
# Usage: benchmarks/full_time.sh BUILD_DIR OUTPUT.csv
set -euo pipefail
build=$1 out=$2 work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
exe=""; [ -f "$build/main.exe" ] && exe=.exe
main="$build/main$exe"
has() { local text; text=$("$main" --backend "$1" --history /nonexistent --queries /nonexistent 2>&1 || true)
  [[ $text == *"Cannot open input"* ]]; }
gpu=""; if has opencl; then gpu=1; fi
mpi=""; if has mpi; then mpi=1; fi
echo "OpenCL: ${gpu:-no}, MPI: ${mpi:-no}"
size="--count 200000 --query-count 1000 --features 4 --seed 1337"
"$build/generate_events$exe" $size --history "$work/h.csv" --queries "$work/q.csv" >/dev/null
"$build/generate_events$exe" $size --series 1000 --labels "$work/labels.csv" --history "$work/lh.csv" --queries "$work/lq.csv" >/dev/null

# mpiexec sometimes moves a piece of stdout into stderr when a program writes to both (seen
# with Open MPI 5.0.10), so every MPI process writes straight to its own files instead.
cat > "$work/direct.sh" <<'SCRIPT'
prefix=$1; shift
rank=${OMPI_COMM_WORLD_RANK:-${PMI_RANK:-0}}
exec "$@" > "$prefix.out.$rank" 2> "$prefix.err.$rank"
SCRIPT

# run TASK VERSION WORKERS LAUNCHER OPTIONS...: the sequential version of a task runs first.
run() {
  local task=$1 version=$2 workers=$3 launcher=$4 times; shift 4
  if [ -n "$launcher" ]; then
    $launcher bash "$work/direct.sh" "$work/mpi" "$main" "$@" --timing 1
    mv "$work/mpi.out.0" "$work/result.csv"; mv "$work/mpi.err.0" "$work/time.txt"
  else
    "$main" "$@" --timing 1 > "$work/result.csv" 2> "$work/time.txt"
  fi
  if [ "$version" = sequential ]; then cp "$work/result.csv" "$work/$task.expected"; fi
  cmp "$work/result.csv" "$work/$task.expected" # stops the script when results differ
  times=$(sed -n 's/.*core_seconds=\([^ ]*\) total_seconds=\([0-9.e-]*\).*/\1,\2/p' "$work/time.txt")
  [ -n "$times" ]
  [ "$repeat" = 0 ] || echo "$task,$version,$workers,$repeat,$times,1" >> "$out"
}
echo "task,version,workers,repeat,core_s,total_s,equal_to_reference" > "$out"
for repeat in 0 1 2 3 4 5 6 7; do # repeat 0 is a warm-up
  data="--history $work/h.csv --queries $work/q.csv --mode top-k --k 10 --window 1000000000"
  run full sequential 1 "" $data
  for n in 1 6 12; do run full openmp $n "" $data --backend openmp --threads $n; done
  [ -z "$gpu" ] || run full opencl "" "" $data --backend opencl
  [ -z "$mpi" ] || for n in 1 6 12; do
    run full mpi $n "mpiexec --use-hwthread-cpus --bind-to none -n $n" $data --backend mpi
  done
  for window in 3600 1000000000; do
    data="--history $work/lh.csv --queries $work/lq.csv --mode threshold --threshold 0.8 --window $window"
    run "labeled_$window" sequential 1 "" $data
    run "labeled_$window" openmp 12 "" $data --backend openmp --threads 12
    run "labeled_$window" preselection 1 "" $data --preselect operation+device
  done
  echo "repeat $repeat done"
done
