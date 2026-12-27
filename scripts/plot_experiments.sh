#!/usr/bin/env bash
set -euo pipefail
results=$1 here=$(dirname "$0") python=${PYTHON:-python} work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"$python" "$here/summarize_experiments.py" "$results"
draw() { local prefix=$1; shift; "$python" "$here/plot_results.py" --prefix "$work/$prefix" "$@" >/dev/null; }
draw windows "$results/windows/main.csv"
draw wsl "$results/wsl/main.csv" "$results/wsl"/main_mpi*.csv
draw groups "$results/windows/opencl_groups.csv"
draw continuous "$results/windows/opencl_continuous.csv"
draw quality "$results/windows/quality.csv"
plots=$results/plots
mv "$work/windows_skalowanie_openmp.png" "$work/wsl_skalowanie_mpi.png" "$plots/"
mv "$work/groups_opencl_kafle.png" "$plots/opencl_grupy.png"
mv "$work/continuous_opencl_czas.png" "$plots/opencl_czas.png"
mv "$work/quality_jakosc_prog.png" "$plots/jakosc_prog.png"
