#!/usr/bin/env bash
# Rebuilds summary.md and all plots from the raw files of run_experiments.sh.
# Usage: benchmarks/plot_experiments.sh benchmarks/results/t14
set -euo pipefail
results=$1 here=$(dirname "$0") python=${PYTHON:-python}
plots=$results/plots
rm -rf "$plots"
"$python" "$here/summarize_experiments.py" "$results"
draw() { local prefix=$1; shift; "$python" "$here/plot_results.py" --prefix "$plots/$prefix" "$@" >/dev/null; }
# Memory files also produce comparison plots of the tiny memory runs; only "pamiec" is kept.
for env in windows wsl; do
  draw "tmp_$env" "$results/$env"/memory_*.csv
  mv "$plots/tmp_${env}_pamiec.png" "$plots/${env}_pamiec.png"
done
draw tmp_kafle "$results/windows/opencl_tiles.csv"; mv "$plots/tmp_kafle_opencl_kafle.png" "$plots/opencl_kafle.png"
draw tmp_grupy "$results/windows/opencl_groups.csv"; mv "$plots/tmp_grupy_opencl_kafle.png" "$plots/opencl_grupy.png"
draw tmp_ciagla "$results/windows/opencl_continuous.csv"; mv "$plots/tmp_ciagla_opencl_czas.png" "$plots/opencl_czas.png"
draw tmp_windows "$results/windows/main.csv" "$results/windows/latency.csv"
for kind in skalowanie_openmp porownanie opoznienia; do mv "$plots/tmp_windows_$kind.png" "$plots/windows_$kind.png"; done
draw wsl "$results/wsl/main.csv" "$results/wsl"/main_mpi*.csv
draw tmp_quality "$results/windows/quality.csv"
mv "$plots/tmp_quality_jakosc_prog.png" "$plots/jakosc_prog.png"; mv "$plots/tmp_quality_jakosc_k.png" "$plots/jakosc_k.png"
rm -f "$plots"/tmp_*
ls "$plots"
