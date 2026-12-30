"""Figures of the DOCX report, drawn from the raw CSV files.

Usage: python scripts/plot_report.py results output_directory
"""
import csv
import sys
from collections import defaultdict
from pathlib import Path
from statistics import mean, median

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import FuncFormatter

BLUE, RED, LIGHT, AMBER, GRAY = "#2f6b8f", "#c0392b", "#9dbdcf", "#d98e32", "#8a8a8a"
plt.rcParams.update({"font.family": "serif", "font.serif": ["Times New Roman", "DejaVu Serif"], "font.size": 12,
                     "axes.spines.top": False, "axes.spines.right": False, "axes.axisbelow": True,
                     "axes.grid": True, "grid.color": "#e4e4e4", "legend.frameon": False})
comma = lambda value, digits: f"{value:.{digits}f}".replace(".", ",")
spaced = lambda value: f"{value:,}".replace(",", " ") if value >= 10000 else str(value)
results, output = Path(sys.argv[1]), Path(sys.argv[2])


def rows(*names):
    data = []
    for name in names:
        with open(results / name, newline="") as f:
            data += csv.DictReader(f)
    return data


def medians(data, column, *keys):
    groups = defaultdict(list)
    for r in data:
        groups[tuple(r[k] for k in keys)].append(float(r[column]))
    return {k if len(k) > 1 else k[0]: median(v) for k, v in groups.items()}


def save(fig, name):
    fig.tight_layout()
    fig.savefig(output / f"{name}.png", dpi=220)
    plt.close(fig)


def labels(ax, bars, digits, suffix=""):
    ax.bar_label(bars, [comma(v, digits) + suffix for v in bars.datavalues], padding=4)


def decimal(axis, digits=1):
    axis.set_major_formatter(FuncFormatter(lambda v, _: comma(v, digits)))


def partition():
    fig, axes = plt.subplots(1, 3, figsize=(7.4, 2.7))
    blues = ["#2f6b8f", "#6a9ab5", "#a9c6d5", "#dbe7ed"]
    for i, worker in enumerate([0, 1, 2, 3, 2, 0, 3, 1]):
        axes[0].barh(i, 16, 0.92, color=blues[worker])
    for i in range(16):
        axes[1].bar(i + 0.5, 8, 0.92, bottom=-0.5, color=blues[i % 4])
    for i in range(3):
        for j in range(3):
            axes[2].add_patch(plt.Rectangle((j * 16 / 3 + 0.08, i * 8 / 3 - 0.46), 16 / 3 - 0.16, 8 / 3 - 0.08,
                                            color=RED if (i, j) == (0, 1) else "#ecc9c4"))
    for ax, title in zip(axes, ("OpenMP: zapytania", "MPI: historia", "OpenCL: kafle")):
        ax.set(title=title, xlim=(0, 16), ylim=(7.5, -0.5), xticks=[], yticks=[], xlabel="historia")
        ax.grid(False)
        ax.spines[:].set_visible(False)
    axes[0].set_ylabel("zapytania")
    save(fig, "podzial")


def scaling():
    windows, wsl = rows("windows/main.csv"), rows("wsl/main.csv")
    mpi = rows(*(f"wsl/main_mpi{p}.csv" for p in (1, 2, 4, 6, 8, 12)))
    series = [("OpenMP, Windows", BLUE, "o", windows, "openmp", "threads"),
              ("OpenMP, WSL", LIGHT, "^", wsl, "openmp", "threads"),
              ("MPI lokalne, WSL", RED, "s", mpi, "mpi", "processes")]
    fig, (s, e) = plt.subplots(1, 2, figsize=(7.4, 3.5))
    s.plot([1, 12], [1, 12], "--", color=GRAY, label="idealne")
    for label, colour, marker, data, backend, workers in series:
        time = {int(p): t for p, t in medians([r for r in data if r["backend"] == backend], "core_s", workers).items()}
        ps = sorted(time)
        s.plot(ps, [time[1] / time[p] for p in ps], marker=marker, color=colour, label=label)
        e.plot(ps, [time[1] / time[p] / p for p in ps], marker=marker, color=colour)
    s.set(xlabel="liczba wątków lub procesów p", ylabel="przyspieszenie S(p)", xticks=ps)
    e.set(xlabel="liczba wątków lub procesów p", ylabel="efektywność E(p)", xticks=ps, ylim=(0, 1.05))
    decimal(e.yaxis)
    s.legend(fontsize=10)
    save(fig, "skalowanie")


def balance():
    fig, ax = plt.subplots(figsize=(6.4, 3.1))
    for shift, label, file, colour in ((-0.2, "ciągłe bloki", "mpi_balance_blocks.csv", LIGHT),
                                       (0.2, "podział cykliczny i scalanie list", "mpi_balance.csv", RED)):
        time = medians(rows(f"wsl/{file}"), "core_s", "history_order", "processes")
        bars = ax.bar([shift, 1 + shift], [time[o, "1"] / time[o, "6"] for o in ("sorted", "shuffled")], 0.36,
                      color=colour, label=label)
        labels(ax, bars, 2)
    ax.set_xticks([0, 1], ["historia według czasu", "historia przetasowana"])
    ax.set(ylabel="przyspieszenie S(6)", ylim=(0, 4.6))
    ax.grid(axis="x", visible=False)
    ax.legend(fontsize=10, loc="upper left")
    save(fig, "mpi")


def groups():
    tiles = medians(rows("windows/opencl_tiles.csv"), "core_s", "query_tile", "history_tile")
    sizes = medians(rows("windows/opencl_groups.csv"), "core_s", "work_group")
    fig, (a, b) = plt.subplots(1, 2, figsize=(7.4, 3.3))
    order = sorted(sizes, key=int)
    a.bar_label(a.bar(order, [sizes[k] for k in order], color=BLUE), [comma(sizes[k], 2) for k in order], padding=3)
    a.set(xlabel="rozmiar grupy roboczej", ylabel="czas obliczeń [s]", ylim=(0, 7.2))
    for q, colour, marker in (("16", RED, "s"), ("128", AMBER, "^"), ("1024", BLUE, "o")):
        hs = sorted((h for x, h in tiles if x == q), key=int)
        b.plot([spaced(int(h)) for h in hs], [tiles[q, h] for h in hs], marker=marker, color=colour,
               label=f"kafel: {q} zapytań")
    b.set(xlabel="kafel historii (liczba zdarzeń)", ylabel="czas obliczeń [s]", ylim=(0, 1.2))
    decimal(b.yaxis)
    b.legend(fontsize=10)
    save(fig, "opencl")


def history():
    sizes = (25000, 50000, 100000, 400000)
    windows = medians(rows(*(f"windows/history_{h}.csv" for h in sizes)), "core_s", "backend", "history")
    mpi = medians(rows(*(f"wsl/history_{h}_mpi6.csv" for h in sizes)), "core_s", "history")
    fig, ax = plt.subplots(figsize=(6.4, 3.5))
    for label, colour, marker, time in (("OpenCL (Windows)", RED, "s", lambda h: windows["opencl", str(h)]),
                                        ("OpenMP, 12 wątków (Windows)", BLUE, "o", lambda h: windows["openmp", str(h)]),
                                        ("MPI lokalne, 6 procesów (WSL)", AMBER, "^", lambda h: mpi[str(h)]),
                                        ("sekwencyjna (Windows)", GRAY, "D", lambda h: windows["sequential", str(h)])):
        ax.plot(sizes, [500 / time(h) for h in sizes], marker=marker, color=colour, label=label)
    ax.set(xscale="log", yscale="log", xlabel="liczba zdarzeń w historii (skala logarytmiczna)",
           ylabel="zapytania/s (skala log.)", ylim=(60, 60000))
    ax.set_xticks(sizes, [spaced(h) for h in sizes])
    ax.minorticks_off()
    ax.legend(fontsize=10, loc="upper right")
    save(fig, "historia")


def full_time():
    windows, wsl = rows("windows/full_time.csv"), rows("wsl/full_time.csv")
    names = (("Windows, sekwencyjna", windows, "sequential", "1"), ("Windows, OpenMP, 12 wątków", windows, "openmp", "12"),
             ("Windows, OpenCL", windows, "opencl", None), ("WSL, sekwencyjna", wsl, "sequential", "1"),
             ("WSL, OpenMP, 12 wątków", wsl, "openmp", "12"), ("WSL, lokalne MPI, 12 procesów", wsl, "mpi", "12"))
    core, total = [], []
    for _, data, version, workers in names:
        chosen = [r for r in data if r["task"] == "full" and r["version"] == version and workers in (None, r["workers"])]
        core.append(median(float(r["core_s"]) for r in chosen))
        total.append(median(float(r["total_s"]) for r in chosen))
    fig, ax = plt.subplots(figsize=(7.0, 3.2))
    y = [n for n, *_ in names]
    ax.barh(y, core, 0.65, color=BLUE, label="obliczenia")
    rest = ax.barh(y, [t - c for t, c in zip(total, core)], 0.65, left=core, color=LIGHT,
                   label="odczyt, zapis i przygotowanie")
    ax.bar_label(rest, [comma(t, 2) + " s" for t in total], padding=4)
    ax.invert_yaxis()
    ax.grid(axis="y", visible=False)
    ax.set(xlabel="czas całego programu [s]", xlim=(0, 8.4))
    ax.legend(fontsize=10, loc="lower right")
    save(fig, "pelny_czas")


def quality():
    data = [r for r in rows("windows/quality.csv") if r["mode"] == "threshold"]
    xs = sorted({float(r["threshold"]) for r in data})
    fig, ax = plt.subplots(figsize=(6.4, 3.4))
    for column, label, colour, marker in (("recall", "recall", RED, "s"), ("precision", "precision", BLUE, "o"),
                                          ("f1", "F1", GRAY, "^")):
        values = [[float(r[column]) for r in data if float(r["threshold"]) == x] for x in xs]
        centre = [mean(v) for v in values]
        ax.errorbar(xs, centre, [[c - min(v) for c, v in zip(centre, values)], [max(v) - c for c, v in zip(centre, values)]],
                    marker=marker, color=colour, label=label, capsize=3, linestyle=":" if column == "f1" else "-")
    ax.set(xlabel="próg podobieństwa", ylabel="wartość miary", ylim=(0, 1.02))
    decimal(ax.xaxis)
    decimal(ax.yaxis)
    ax.legend(fontsize=10)
    save(fig, "jakosc")


def preselection():
    time = medians(rows("windows/full_time.csv"), "core_s", "task", "version")
    fig, axes = plt.subplots(1, 2, figsize=(7.4, 3.0))
    for ax, task, title in zip(axes, ("labeled_3600", "labeled_1000000000"), ("okno 1 h", "okno: cała historia")):
        bars = ax.bar(["sekwencyjna", "OpenMP,\n12 wątków", "preselekcja,\n1 wątek"],
                      [time[task, v] for v in ("sequential", "openmp", "preselection")], 0.65, color=[GRAY, BLUE, RED])
        labels(ax, bars, 3)
        ax.set(title=title, ylim=(0, 1.15 * time[task, "sequential"]))
        ax.grid(axis="x", visible=False)
        decimal(ax.yaxis)
    axes[0].set_ylabel("czas obliczeń [s]")
    save(fig, "preselekcja")


def main():
    output.mkdir(parents=True, exist_ok=True)
    partition()
    scaling()
    balance()
    groups()
    history()
    full_time()
    quality()
    preselection()


main()
