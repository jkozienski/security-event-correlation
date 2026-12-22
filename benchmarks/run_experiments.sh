#!/usr/bin/env bash
# Runs the T14 experiments and writes raw CSV files. Works in Linux/WSL and in Git Bash.
# Usage: benchmarks/run_experiments.sh BUILD_DIR OUTPUT_DIR "hardware and system note"
# Backends missing from the build are left out. Close other programs first.
set -euo pipefail
build=$1 out=$2 note=$3
mkdir -p "$out"
exe=""; [ -f "$build/main.exe" ] && exe=.exe
# An available backend gets as far as opening the input files. The program always fails
# here, so its exit code is ignored (it would fail the pipeline because of pipefail).
has() { local text; text=$("$build/main$exe" --backend "$1" --history /nonexistent --queries /nonexistent 2>&1 || true)
  [[ $text == *"Cannot open input"* ]]; }
gpu=""; if has opencl; then gpu=1; fi
mpi=""; if has mpi; then mpi=1; fi
echo "OpenCL: ${gpu:-no}, MPI: ${mpi:-no}"
bench() { local file=$1; shift; echo "== $file"; "$build/benchmark$exe" "$@" --parse-once 1 --output "$out/$file.csv" --note "$note" 2>/dev/null; }
# --bind-to none: otherwise two processes could be bound to two threads of the same core.
launch="mpiexec --use-hwthread-cpus --bind-to none"
bench_mpi() { local n=$1 file=$2; shift 2; echo "== $file"
  $launch -n "$n" "$build/benchmark$exe" --backends mpi "$@" --parse-once 1 --output "$out/$file.csv" --note "$note; local MPI, one computer" 2>/dev/null; }

# 1. Main comparison and CPU scaling: every query scans and scores the whole history.
main="--history 200000 --queries 1000"
bench main $main --backends sequential,openmp${gpu:+,opencl} --threads 1,2,4,6,8,12
# The GPU lowers its clock while the CPU backends run, so it is also measured continuously.
[ -z "$gpu" ] || bench opencl_continuous $main --backends opencl
[ -z "$mpi" ] || for n in 1 2 4 6 8 12; do bench_mpi $n main_mpi$n $main; done

# 2. Threshold mode with a variable number of results.
threshold="--history 200000 --queries 1000 --mode threshold --threshold 0.8 --window 36000"
bench threshold $threshold --backends sequential,openmp${gpu:+,opencl} --threads 6,12
[ -z "$mpi" ] || bench_mpi 6 threshold_mpi6 $threshold

# 3. Growing history, 4. growing number of features.
for h in 25000 50000 100000 400000; do
  bench history_$h --history $h --queries 500 --repeats 5 --backends sequential,openmp${gpu:+,opencl} --threads 12
  [ -z "$mpi" ] || bench_mpi 6 history_${h}_mpi6 --history $h --queries 500 --repeats 5
done
for d in 1 16 64; do
  bench features_$d --history 50000 --queries 500 --features $d --repeats 5 --backends sequential,openmp${gpu:+,opencl} --threads 12
  [ -z "$mpi" ] || bench_mpi 6 features_${d}_mpi6 --history 50000 --queries 500 --features $d --repeats 5
done

# 5. OpenCL tiles and work-groups.
if [ -n "$gpu" ]; then
  bench opencl_tiles --history 200000 --queries 2000 --backends opencl --cl-query-tile 16,128,1024 --cl-history-tile 1024,16384,200000
  bench opencl_groups --history 200000 --queries 2000 --backends opencl --cl-work-group 1,4,16,32,64,256
fi

# 6. Latency of single queries.
echo "== latency"
"$build/latency$exe" --history 200000 --samples 1000 --backends sequential,openmp${gpu:+,opencl} --threads 12 --output "$out/latency.csv" --note "$note" 2>/dev/null
[ -z "$mpi" ] || for n in 1 6; do
  $launch -n $n "$build/latency$exe" --history 200000 --samples 1000 --backends mpi --output "$out/latency_mpi$n.csv" --note "$note; local MPI, one computer" 2>/dev/null
done

# 7. Peak memory: one backend per process and no reference results in memory.
for h in 100000 200000 400000; do
  memory="--history $h --queries 100 --verify 0 --repeats 5"
  bench memory_sequential_$h $memory --backends sequential
  bench memory_openmp_$h $memory --backends openmp --threads 12
  [ -z "$gpu" ] || bench memory_opencl_$h $memory --backends opencl
  [ -z "$mpi" ] || bench_mpi 6 memory_mpi6_$h $memory
done

# 8. Quality on labelled data and preselection (results do not depend on the backend).
echo "== quality, preselection"
"$build/quality$exe" --count 20000 --query-count 400 --series 100 --seeds 1337,1338,1339,1340,1341 \
  --thresholds 0.4,0.5,0.6,0.7,0.8,0.9 --k 1,3,5,10,20,50 --output "$out/quality.csv" --note "$note" 2>/dev/null
"$build/preselection_benchmark$exe" --history 200000 --queries 1000 --series 1000 --window 3600,1000000000 \
  --output "$out/preselection.csv" --note "$note"
echo "Finished: $out"
