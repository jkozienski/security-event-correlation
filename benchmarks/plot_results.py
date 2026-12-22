"""Plots from the raw CSV files of benchmark, latency and quality.

Usage: python benchmarks/plot_results.py [--prefix results] file.csv [file.csv ...]
Needs only matplotlib. The kind of each file is recognised by its header. Files are merged,
so give only files measured on one computer and environment (e.g. one file per MPI process
count). Central value: median; whiskers: min-max.
"""
import argparse
import csv
import math
import statistics
from collections import defaultdict

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

# Categorical colours in a fixed, colour-blind-checked order.
BLUE, ORANGE, AQUA, YELLOW, MAGENTA, GREEN = "#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17"
GRAY = "#666666"
DATASET = ("history", "queries", "features", "seed", "mode", "k", "threshold", "window")
CONFIG = ("backend", "threads", "processes", "query_tile", "history_tile", "work_group")


def read(paths):
    benchmark, latency, quality = [], [], []
    for path in paths:
        with open(path, newline="") as f:
            reader = csv.DictReader(f)
            columns = reader.fieldnames or []
            rows = [dict(r, file=path) for r in reader]
        if "core_s" in columns:
            for r in rows:
                r.setdefault("processes", "1")  # files written before MPI was measured
            benchmark += rows
        elif "latency_s" in columns:
            latency += rows
        elif "precision" in columns:
            quality += rows
        else:
            print("Skipped (no plot for this file; give the raw CSV):", path)
    bad = [r for r in benchmark if r["equal_to_reference"] == "0"]
    if bad:
        print(f"WARNING: {len(bad)} measurements differ from the reference and are left out.")
    return [r for r in benchmark if r["equal_to_reference"] != "0"], latency, quality


def group(rows, keys):
    groups = defaultdict(list)
    for r in rows:
        groups[tuple(r.get(k) or "" for k in keys)].append(r)
    return groups


def values(rows, column):
    return [float(r[column]) for r in rows]


def whiskers(samples):
    """Median and the [[below], [above]] distances to min and max of every sample list."""
    medians = [statistics.median(s) for s in samples]
    return medians, [[m - min(s) for m, s in zip(medians, samples)], [max(s) - m for m, s in zip(medians, samples)]]


def name(backend, threads="1", processes="1", scope=""):
    label = {"sequential": "sekwencyjna", "openmp": "OpenMP", "mpi": "MPI", "opencl": "OpenCL"}[backend]
    if backend == "openmp":
        label += f", wątki: {threads}"
    if backend == "mpi":
        label += f", procesy: {processes}"
    if scope == "core":
        label += " (sam rdzeń)"
    return label


def tiles(key):
    query_tile, history_tile, work_group = key[3:]
    return f"zap. {query_tile}, hist. {history_tile}, grupa {work_group if work_group != '0' else 'auto'}"


def order(key):
    return [int(x) if x.isdigit() else x for x in key]


def describe(dataset):
    d = dict(zip(DATASET, dataset))
    selection = f"top-{d['k']}" if d["mode"] == "top-k" else f"próg {d['threshold']}"
    return f"historia {d['history']}, zapytania {d['queries']}, cechy {d['features']}, {selection}"


def style(ax, **settings):
    ax.set(**settings)
    ax.grid(color="#e6e6e6", linewidth=0.8)
    ax.set_axisbelow(True)
    ax.spines[["top", "right"]].set_visible(False)


class Output:
    def __init__(self, prefix):
        self.prefix, self.counts = prefix, defaultdict(int)

    def save(self, fig, kind):
        self.counts[kind] += 1
        number = f"_{self.counts[kind]}" if self.counts[kind] > 1 else ""
        path = f"{self.prefix}_{kind}{number}.png"
        fig.tight_layout()
        fig.savefig(path, dpi=150)
        plt.close(fig)
        print("Wrote", path)


def bar_figure(labels, height_per_label=0.45):
    fig, ax = plt.subplots(figsize=(10, 1.8 + height_per_label * len(labels)))
    return fig, ax


def paired_bars(ax, labels, series):
    """Horizontal grouped bars; series: [(label, colour, values, whiskers or None)]."""
    height = 0.8 / len(series)
    for i, (label, colour, data, error) in enumerate(series):
        y = [j + (i - (len(series) - 1) / 2) * height for j in range(len(labels))]
        bars = ax.barh(y, data, height * 0.9, xerr=error, capsize=2, color=colour, label=label,
                       error_kw={"ecolor": "#333333", "elinewidth": 1})
        ax.bar_label(bars, fmt="%.3g", padding=4, fontsize=8)
    ax.set_yticks(range(len(labels)), labels)
    ax.invert_yaxis()
    ax.margins(x=0.12)
    ax.legend(fontsize=8, loc="upper left", bbox_to_anchor=(1.01, 1), frameon=False)


def plot_scaling(rows, out):
    for dataset, data in group(rows, DATASET).items():
        sequential = [r for r in data if r["backend"] == "sequential"]
        for backend, column, unit in (("openmp", "threads", "wątków"), ("mpi", "processes", "procesów")):
            by_p = {int(k[0]): v for k, v in group([r for r in data if r["backend"] == backend], (column,)).items()}
            if 1 not in by_p or len(by_p) < 2:
                if by_p:
                    print(f"No {backend} speedup: it needs p=1 and at least one more p ({describe(dataset)}).")
                continue
            ps = sorted(by_p)
            median = lambda rs, c: statistics.median(values(rs, c))
            lines = [("obliczenia (core_s), baza T(1)", BLUE, "o",
                      [median(by_p[1], "core_s") / median(by_p[p], "core_s") for p in ps]),
                     ("całkowity (total_s), baza T(1)", ORANGE, "s",
                      [median(by_p[1], "total_s") / median(by_p[p], "total_s") for p in ps])]
            if sequential:
                lines.append(("obliczenia, baza: sekwencyjna", AQUA, "^",
                              [median(sequential, "core_s") / median(by_p[p], "core_s") for p in ps]))
            fig, (s, e) = plt.subplots(1, 2, figsize=(11, 4.4))
            for label, colour, marker, speedup in lines:
                s.plot(ps, speedup, marker=marker, color=colour, linewidth=2, markersize=7, label=label)
                e.plot(ps, [v / p for v, p in zip(speedup, ps)], marker=marker, color=colour, linewidth=2,
                       markersize=7, label=label)
            s.plot(ps, ps, "--", color=GRAY, label="idealne")
            e.axhline(1.0, linestyle="--", color=GRAY, label="idealna")
            style(s, xlabel=f"liczba {unit} p", ylabel="przyspieszenie S(p) = T(1)/T(p)", xticks=ps)
            style(e, xlabel=f"liczba {unit} p", ylabel="efektywność E(p) = S(p)/p", xticks=ps)
            e.set_ylim(bottom=0, top=max(1.1, e.get_ylim()[1]))
            s.legend(fontsize=8, frameon=False)
            title = "lokalne MPI, jeden komputer" if backend == "mpi" else "OpenMP"
            fig.suptitle(f"{title} — {describe(dataset)}", fontsize=10)
            out.save(fig, f"skalowanie_{backend}")


def plot_comparison(rows, out):
    for dataset, data in group(rows, DATASET).items():
        configs = group(data, CONFIG)
        opencl = [k for k in configs if k[0] == "opencl"]
        best = min(opencl, key=lambda k: statistics.median(values(configs[k], "core_s")), default=None)
        keys = sorted((k for k in configs if k[0] != "opencl" or k == best),
                      key=lambda k: (["sequential", "openmp", "mpi", "opencl"].index(k[0]), order(k[1:])))
        if len(keys) < 2:
            continue
        labels = [name(*k[:3]) + (f" (najlepsza z {len(opencl)})" if k == best and len(opencl) > 1 else "")
                  for k in keys]
        series = []
        for column, label, colour in (("core_s", "obliczenia (core_s)", BLUE), ("total_s", "całkowity (total_s)", ORANGE)):
            medians, error = whiskers([values(configs[k], column) for k in keys])
            series.append((label, colour, medians, error))
        fig, ax = bar_figure(labels, 0.6)
        paired_bars(ax, labels, series)
        style(ax, xlabel="czas [s] (mediana, min–max)", title=describe(dataset))
        out.save(fig, "porownanie")


def plot_opencl(rows, out):
    for dataset, data in group([r for r in rows if r["backend"] == "opencl"], DATASET).items():
        configs = group(data, CONFIG)
        keys = sorted(configs, key=order)
        labels = [tiles(k) for k in keys]
        if len(keys) > 1:
            medians, error = whiskers([values(configs[k], "core_s") for k in keys])
            fig, ax = bar_figure(labels)
            bars = ax.barh(range(len(keys)), medians, 0.7, xerr=error, capsize=2, color=BLUE)
            ax.bar_label(bars, fmt="%.3g", padding=4, fontsize=8)
            ax.set_yticks(range(len(keys)), labels)
            ax.invert_yaxis()
            ax.margins(x=0.12)
            style(ax, xlabel="czas obliczeń core_s [s] (mediana, min–max)",
                  title="OpenCL: wpływ kafla i grupy roboczej\n" + describe(dataset))
            out.save(fig, "opencl_kafle")

        parts = [("pack_s", "pakowanie", BLUE), ("upload_s", "wysyłanie", ORANGE), ("kernel_s", "kernele", AQUA),
                 ("download_s", "odbiór", YELLOW), ("select_s", "wybór na CPU", MAGENTA), (None, "reszta", GREEN)]
        fig, ax = bar_figure(labels)
        left = [0.0] * len(keys)
        for column, label, colour in parts:
            if column:
                widths = [statistics.median(values(configs[k], column)) for k in keys]
            else:  # validation, buffer allocation and everything not timed separately
                widths = [statistics.median(float(r["core_s"]) - sum(float(r[c]) for c, _, _ in parts if c)
                                            for r in configs[k]) for k in keys]
            ax.barh(range(len(keys)), widths, 0.7, left=left, color=colour, label=label, edgecolor="white")
            left = [a + b for a, b in zip(left, widths)]
        setup = [statistics.median(values(configs[k], "setup_s")) for k in keys]
        ax.set_yticks(range(len(keys)), [f"{label}\n(przygotowanie {s:.2g} s)" for label, s in zip(labels, setup)])
        ax.invert_yaxis()
        ax.legend(fontsize=8, loc="upper left", bbox_to_anchor=(1.01, 1), frameon=False)
        style(ax, xlabel="czas w core_s [s] (mediany części; bez przygotowania urządzenia)",
              title="OpenCL: podział czasu\n" + describe(dataset))
        out.save(fig, "opencl_czas")


def plot_memory(rows, out):
    # Only isolated measurements: one configuration in the file and no reference (--verify 0).
    isolated = []
    for data in group(rows, ("file",)).values():
        if len(group(data, CONFIG + DATASET)) == 1 and data[0]["equal_to_reference"] == "":
            isolated += data
    if not isolated:
        if rows:
            print("No memory plot: it needs files measured with one configuration and --verify 0.")
        return
    lines = group(isolated, CONFIG[:3])  # resolved OpenCL tiles depend on the history size
    fig, ax = plt.subplots(figsize=(10, 4.6))
    colours = [BLUE, ORANGE, AQUA, YELLOW, MAGENTA, GREEN]
    if len(lines) > len(colours):
        print(f"Memory plot shows only the first {len(colours)} configurations.")
    for (key, data), colour, marker in zip(sorted(lines.items(), key=lambda x: order(x[0])), colours, "os^Dvp"):
        by_history = {int(k[0]): v for k, v in group(data, ("history",)).items()}
        xs = sorted(by_history)
        label = name(*key[:3]) + (" (suma rang)" if key[0] == "mpi" else "")
        ax.plot(xs, [statistics.median(values(by_history[x], "peak_memory_bytes")) / 2**20 for x in xs],
                marker=marker, color=colour, linewidth=2, markersize=7, label=label)
    style(ax, xlabel="liczba zdarzeń w historii", ylabel="szczytowa pamięć procesu [MiB]",
          title="Pamięć przy rosnącej historii")
    ax.set_ylim(bottom=0)
    ax.ticklabel_format(axis="x", style="plain")
    ax.legend(fontsize=8, loc="upper left", bbox_to_anchor=(1.01, 1), frameon=False)
    out.save(fig, "pamiec")


def plot_latency(rows, out):
    for (history,), data in group(rows, ("history_key",)).items():
        configs = group(data, ("backend", "threads", "processes", "scope"))
        keys = sorted(configs, key=lambda k: (["sequential", "openmp", "mpi", "opencl"].index(k[0]), order(k[1:])))
        labels = [name(*k) for k in keys]
        ordered = [sorted(values(configs[k], "latency_s")) for k in keys]
        rank = lambda s, p: s[max(1, math.ceil(p * len(s) / 100 - 1e-9)) - 1] * 1000  # nearest-rank
        fig, ax = bar_figure(labels, 0.6)
        paired_bars(ax, labels, [("mediana (P50)", BLUE, [rank(s, 50) for s in ordered], None),
                                 ("P95", ORANGE, [rank(s, 95) for s in ordered], None)])
        style(ax, xlabel="opóźnienie pojedynczego zapytania [ms]",
              title=f"Opóźnienia{history}, próbek: {len(ordered[0])} (percentyl nearest-rank)")
        out.save(fig, "opoznienia")


def plot_quality(rows, out):
    for key, data in group(rows, ("history", "queries", "window")).items():
        for mode, column, label, kind in (("threshold", "threshold", "próg podobieństwa", "prog"),
                                          ("top-k", "k", "k", "k")):
            selected = [r for r in data if r["mode"] == mode]
            if not selected:
                continue
            by_x = group(selected, (column,))
            xs = sorted(by_x, key=lambda x: float(x[0]))
            fig, ax = plt.subplots(figsize=(8, 4.6))
            for metric, text, colour, marker in (("precision", "precision", BLUE, "o"), ("recall", "recall", ORANGE, "s")):
                points = [(float(x[0]), [float(r[metric]) for r in by_x[x] if r[metric] != ""]) for x in xs]
                points = [(x, v) for x, v in points if v]  # undefined values are not drawn
                if not points:
                    continue
                means = [statistics.mean(v) for _, v in points]
                error = [[m - min(v) for m, (_, v) in zip(means, points)], [max(v) - m for m, (_, v) in zip(means, points)]]
                ax.errorbar([x for x, _ in points], means, yerr=error, marker=marker, color=colour,
                            linewidth=2, markersize=7, capsize=3, label=text)
            seeds = len({r["seed"] for r in selected})
            style(ax, xlabel=label, ylabel="wartość (średnia po seedach, min–max)", ylim=(-0.03, 1.03),
                  title=f"Jakość: historia {key[0]}, zapytania {key[1]}, okno {key[2]} s, seedy: {seeds}")
            ax.legend(frameon=False)
            out.save(fig, f"jakosc_{kind}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("files", nargs="+")
    parser.add_argument("--prefix", default="results", help="path prefix of the written PNG files")
    args = parser.parse_args()
    benchmark, latency, quality = read(args.files)
    # The raw latency file has no history size; its summary next to it does.
    for r in latency:
        try:
            with open(r["file"] + ".summary.csv", newline="") as f:
                size = next(csv.DictReader(f))["history"]
            r["history_key"] = f": historia {size}"
        except (OSError, StopIteration, KeyError):
            r["history_key"] = f": {r['file']}"
    out = Output(args.prefix)
    plot_scaling(benchmark, out)
    plot_comparison(benchmark, out)
    plot_opencl(benchmark, out)
    plot_memory(benchmark, out)
    plot_latency(latency, out)
    plot_quality(quality, out)


if __name__ == "__main__":
    main()
