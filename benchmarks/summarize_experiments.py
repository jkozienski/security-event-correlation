"""Tables and combined plots of the T14 experiments.

Usage: python benchmarks/summarize_experiments.py RESULTS_DIR
RESULTS_DIR has subdirectories windows/ and wsl/ written by run_experiments.sh. Writes
summary.md and PNG files to RESULTS_DIR/plots. A speedup is always computed against the
sequential version measured in the same environment.
"""
import csv
import re
import statistics
import sys
from collections import defaultdict
from pathlib import Path

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

BLUE, ORANGE, AQUA, YELLOW, GRAY = "#257de0", "#f47230", "#00b894", "#f2a600", "#666666"
ENVIRONMENTS = {"windows": "Windows", "wsl": "WSL"}
LABELS = {"sequential": "sekwencyjna", "openmp": "OpenMP", "mpi": "MPI (lokalne)", "opencl": "OpenCL (GPU)"}
lines = []  # Markdown output


def read(path):
    with open(path, newline="") as f:
        return list(csv.DictReader(f))


def grouped(rows, *keys):
    groups = defaultdict(list)
    for r in rows:
        groups[tuple(r[k] for k in keys)].append(r)
    return groups


def median(rows, column):
    return statistics.median(float(r[column]) for r in rows)


def spread(rows, column, digits=3):
    v = [float(r[column]) for r in rows]
    return f"{statistics.median(v):.{digits}f} ({min(v):.{digits}f}–{max(v):.{digits}f})"


def table(title, header, rows):
    lines.extend(["", f"### {title}", "", "| " + " | ".join(header) + " |", "|" + " --- |" * len(header)])
    lines.extend("| " + " | ".join(str(c) for c in row) + " |" for row in rows)


def config_name(backend, threads, processes):
    return LABELS[backend] + {"openmp": f", {threads} wątk.", "mpi": f", {processes} proc."}.get(backend, "")


def order(path):
    return [int(x) if x.isdigit() else x for x in re.split(r"(\d+)", path.name)]


def load(folder, pattern):
    rows = []
    for path in sorted(folder.glob(pattern), key=order):
        if path.name.endswith(".summary.csv"):
            continue
        rows += [dict(r, file=path.stem) for r in read(path)]
    return rows


def finish(fig, ax, path, **settings):
    ax.set(**settings)
    ax.grid(color="#e6e6e6", linewidth=0.8)
    ax.set_axisbelow(True)
    ax.spines[["top", "right"]].set_visible(False)
    fig.tight_layout()
    fig.savefig(path, dpi=150)
    plt.close(fig)


def comparison(root, plots):
    for title, pattern, image in (("Porównanie wersji, top-k", "main*.csv", None), ("Tryb progu", "threshold*.csv", None)):
        body = []
        for env, label in ENVIRONMENTS.items():
            rows = load(root / env, pattern)
            if pattern == "main*.csv":
                rows += [dict(r, note="ciągła") for r in load(root / env, "opencl_continuous.csv")]
            base = [r for r in rows if r["backend"] == "sequential"]
            for (backend, t, p, note), data in grouped([dict(r, note=r.get("note", "")) for r in rows],
                                                       "backend", "threads", "processes", "note").items():
                s = median(base, "core_s") / median(data, "core_s")
                workers = {"openmp": int(t), "mpi": int(p)}.get(backend)
                name = config_name(backend, t, p) + (", praca ciągła" if note else "")
                body.append([label, name, spread(data, "core_s"), spread(data, "total_s"), f"{s:.2f}",
                             f"{s / workers:.2f}" if workers else "—", f"{median(data, 'queries_per_s'):.0f}"])
        table(title, ["Środowisko", "Wersja", "core_s: mediana (min–max)", "total_s z jednym pomiarem odczytu: mediana (min–max)",
                      "Przyspieszenie", "Efektywność", "Zapytania/s"], body)


def scaling(root):
    """S(p) and E(p) with T(1) of the same version, as opposed to the sequential base above."""
    body = []
    for env, label in ENVIRONMENTS.items():
        for backend, column, pattern in (("openmp", "threads", "main.csv"), ("mpi", "processes", "main_mpi*.csv")):
            groups = grouped([r for r in load(root / env, pattern) if r["backend"] == backend], column)
            for (p,), data in groups.items():
                s = median(groups[("1",)], "core_s") / median(data, "core_s")
                body.append([label, config_name(backend, p, p), spread(data, "core_s"), f"{s:.2f}", f"{s / int(p):.2f}"])
    table("Skalowanie: S(p) = T(1)/T(p), E(p) = S(p)/p", ["Środowisko", "Wersja", "core_s: mediana (min–max)", "S(p)", "E(p)"], body)


def full_time(root):
    names = dict(LABELS, preselection="preselekcja operacja+urządzenie, 1 wątek")
    tasks = {"full": "Pełny czas: osobne uruchomienia programu z odczytem plików",
             "labeled_3600": "Preselekcja i OpenMP na tych samych danych: próg 0,8, okno 3600 s",
             "labeled_1000000000": "Preselekcja i OpenMP na tych samych danych: próg 0,8, okno obejmuje całą historię"}
    for task, title in tasks.items():
        body = []
        for env, label in ENVIRONMENTS.items():
            if not (root / env / "full_time.csv").exists():
                continue
            groups = grouped([r for r in read(root / env / "full_time.csv") if r["task"] == task], "version", "workers")
            base = groups[("sequential", "1")]
            for (version, n), data in groups.items():
                name = config_name(version, n, n) if version in LABELS else names[version]
                body.append([label, name, spread(data, "core_s"), f"{median(base, 'core_s') / median(data, 'core_s'):.2f}",
                             spread(data, "total_s"), f"{median(base, 'total_s') / median(data, 'total_s'):.2f}"])
        if not body:
            continue
        table(title, ["Środowisko", "Wersja", "Obliczenia [s]: mediana (min–max)", "Przyspieszenie obliczeń",
                      "Cały program [s]: mediana (min–max)", "Przyspieszenie całości"], body)


def growth(root, plots, column, patterns, xlabel, image):
    points = defaultdict(dict)  # backend -> x -> (speedup, core)
    body = []
    for env, label in ENVIRONMENTS.items():
        rows = [r for p in patterns for r in load(root / env, p)]
        for (x,), data in grouped(rows, column).items():
            base = [r for r in data if r["backend"] == "sequential"]
            for (backend, t, p), selected in grouped(data, "backend", "threads", "processes").items():
                if (backend == "openmp" and t != "12") or (backend == "mpi" and p != "6"):
                    continue
                s = median(base, "core_s") / median(selected, "core_s")
                body.append([int(x), label, config_name(backend, t, p), spread(selected, "core_s", 4), f"{s:.2f}",
                             f"{median(selected, 'queries_per_s'):.0f}"])
                if backend != "sequential" and not (backend == "openmp" and env == "wsl"):
                    points[config_name(backend, t, p) + f", {label}"][int(x)] = s
    table(xlabel, [xlabel, "Środowisko", "Wersja", "core_s: mediana (min–max)", "Przyspieszenie", "Zapytania/s"],
          sorted(body, key=lambda r: r[0]))
    fig, ax = plt.subplots(figsize=(8, 4.6))
    for (name, data), colour, marker in zip(sorted(points.items()), (BLUE, AQUA, ORANGE, YELLOW), "os^D"):
        xs = sorted(data)
        ax.plot(xs, [data[x] for x in xs], marker=marker, color=colour, linewidth=2, markersize=7, label=name)
    ax.set_xscale("log", base=2)
    ax.set_xticks(sorted({x for d in points.values() for x in d}), sorted({x for d in points.values() for x in d}))
    ax.minorticks_off()
    ax.legend(frameon=False)
    finish(fig, ax, plots / image, xlabel=xlabel, ylabel="przyspieszenie względem sekwencyjnej", ylim=(0, None))


def balance(root):
    # mpi_balance_blocks.csv was measured before the change from contiguous blocks to a cyclic split.
    groups = {}
    for split, name in (("ciągłe bloki", "mpi_balance_blocks.csv"), ("cykliczny", "mpi_balance.csv")):
        for key, rows in grouped(read(root / "wsl" / name), "history_order", "processes").items():
            groups[(split, *key)] = rows
    names = {"sorted": "według czasu", "shuffled": "przetasowana"}
    table("Lokalne MPI: podział historii w trybie progu, okno 36000 s",
          ["Podział", "Kolejność historii", "Procesy", "core_s: mediana (min–max)", "S(p) = T(1)/T(p)"],
          [[s, names[o], p, spread(d, "core_s"), f"{median(groups[(s, o, '1')], 'core_s') / median(d, 'core_s'):.2f}"]
           for (s, o, p), d in groups.items()])


def opencl(root):
    for name in ("opencl_tiles", "opencl_groups"):
        rows = load(root / "windows", name + ".csv")
        body = [[q, h, g if g != "0" else "auto", spread(d, "core_s", 4), f"{median(d, 'kernel_s'):.4f}"]
                for (q, h, g), d in grouped(rows, "query_tile", "history_tile", "work_group").items()]
        table("OpenCL: " + {"opencl_tiles": "kafle", "opencl_groups": "grupa robocza"}[name],
              ["Kafel zapytań", "Kafel historii", "Grupa robocza", "core_s: mediana (min–max)", "kernel_s"], body)
    rows = load(root / "windows", "opencl_continuous.csv")
    table("OpenCL: podział czasu (praca ciągła)", ["Etap", "Mediana [ms]"],
          [[c, f"{1000 * median(rows, c):.2f}"] for c in ("setup_s", "validate_s", "pack_s", "upload_s", "kernel_s", "download_s", "select_s", "core_s")])


def latency(root):
    body = []
    for env, label in ENVIRONMENTS.items():
        for path in sorted((root / env).glob("latency*.summary.csv")):
            for r in read(path):
                body.append([label, config_name(r["backend"], r["threads"], r["processes"]),
                             "samo wyszukiwanie" if r["scope"] == "core" else "całe wywołanie", r["samples"]]
                            + [f"{1000 * float(r[c]):.2f}" for c in ("median_s", "p95_s", "p99_s", "max_s")])
    table("Opóźnienie pojedynczego zapytania [ms]", ["Środowisko", "Wersja", "Zakres", "Próbki", "Mediana", "P95", "P99", "Maks."], body)


def memory(root):
    body = []
    for env, label in ENVIRONMENTS.items():
        for (backend, h, t, p), data in grouped(load(root / env, "memory_*.csv"), "backend", "history", "threads", "processes").items():
            device = data[0]["device_bytes"]
            body.append([label, config_name(backend, t, p), int(h), f"{median(data, 'peak_memory_bytes') / 2**20:.0f}",
                         f"{median(data, 'peak_memory_max_rank_bytes') / 2**20:.0f}",
                         f"{int(device) / 2**20:.0f}" if device else "—"])
    table("Szczytowa pamięć [MiB]", ["Środowisko", "Wersja", "Historia", "Suma procesów", "Największy proces", "Bufory GPU"],
          sorted(body, key=lambda r: (r[0], r[1], r[2])))


def quality(root):
    body = []
    for (mode, k, threshold), d in grouped(load(root / "windows", "quality.csv"), "mode", "k", "threshold").items():
        def mean(c):
            v = [float(r[c]) for r in d if r[c]]
            return f"{statistics.mean(v):.3f} ({min(v):.3f}–{max(v):.3f})" if v else "—"
        body.append([f"k = {k}" if mode == "top-k" else f"próg {threshold}", mean("precision"), mean("recall"), mean("f1")])
    table("Jakość na danych z etykietami (średnia z seedów, min–max)", ["Ustawienie", "Precision", "Recall", "F1"], body)


def preselection(root, plots):
    rows = load(root / "windows", "preselection.csv")
    for r in rows:
        r["time"] = float(r["index_s"]) + float(r["query_s"])
    body, points = [], []
    for (window, mode, threshold), data in grouped(rows, "window", "mode", "threshold").items():
        variants = {v: d for (v,), d in grouped(data, "variant").items()}
        for v, d in variants.items():
            r = d[0]
            lost = int(r["lost_matches"]) / int(r["reference_matches"]) if int(r["reference_matches"]) else 0.0
            s = median(variants["full"], "time") / median(d, "time")
            guaranteed = v in ("full", "time") or (mode == "threshold" and float(threshold) > float(r["max_skipped_similarity"]))
            body.append([window, "top-10" if mode == "top-k" else f"próg {threshold}", v, spread(d, "time"), f"{s:.1f}",
                         f"{100 * lost:.2f}%", r["changed_queries"], "tak" if guaranteed else "nie",
                         f"{int(r['true_positives']) / max(1, int(r['retrieved'])):.3f}", f"{int(r['true_positives']) / int(r['relevant']):.3f}"])
            if v != "full" and window == "3600" and (mode == "top-k" or threshold == "0.8"):
                points.append((v, mode, s, 100 * lost))
    table("Preselekcja (budowa indeksu + zapytania, 1 wątek)",
          ["Okno [s]", "Tryb", "Wariant", "Czas [s]: mediana (min–max)", "Przyspieszenie", "Utracone", "Zmienione zapytania",
           "Gwarancja braku strat", "Precision", "Recall"], body)
    names = list(dict.fromkeys(p[0] for p in points))
    fig, axes = plt.subplots(1, 2, figsize=(11, 4.2), sharey=True)
    for ax, index, xlabel in ((axes[0], 2, "przyspieszenie względem pełnej wersji"), (axes[1], 3, "utracone dopasowania [%]")):
        for i, (mode, colour, label) in enumerate((("top-k", BLUE, "top-10"), ("threshold", ORANGE, "próg 0.8"))):
            values = [next(p[index] for p in points if p[0] == n and p[1] == mode) for n in names]
            bars = ax.barh([j + (i - 0.5) * 0.4 for j in range(len(names))], values, 0.36, color=colour, label=label)
            ax.bar_label(bars, fmt="%.1f", padding=3, fontsize=8)
        ax.set_yticks(range(len(names)), names)
        ax.margins(x=0.12)
        ax.set(xlabel=xlabel)
        ax.grid(axis="x", color="#e6e6e6")
        ax.set_axisbelow(True)
        ax.spines[["top", "right"]].set_visible(False)
    axes[0].invert_yaxis()
    axes[1].legend(frameon=False)
    fig.suptitle("Preselekcja, okno 3600 s", fontsize=10)
    fig.tight_layout()
    fig.savefig(plots / "preselekcja.png", dpi=150)
    plt.close(fig)


def check(root):
    bad = [r["file"] for env in ENVIRONMENTS for r in load(root / env, "*.csv") if r.get("equal_to_reference") == "0"]
    total = sum(r.get("equal_to_reference") == "1" for env in ENVIRONMENTS for r in load(root / env, "*.csv"))
    lines.append(f"Pomiary porównane z referencją: {total}, niezgodne: {len(bad)}.")
    if bad:
        raise SystemExit(f"Results differ from the reference: {sorted(set(bad))}")


def main():
    root = Path(sys.argv[1])
    plots = root / "plots"
    plots.mkdir(exist_ok=True)
    lines.extend(["# Wyniki eksperymentów (tabele)", "", "Plik tworzy `benchmarks/summarize_experiments.py`; nie edytuj go ręcznie.", ""])
    check(root)
    comparison(root, plots)
    scaling(root)
    full_time(root)
    growth(root, plots, "history", ["history_*.csv"], "Liczba zdarzeń w historii", "historia.png")
    growth(root, plots, "features", ["features_*.csv"], "Liczba cech", "cechy.png")
    balance(root)
    opencl(root)
    latency(root)
    memory(root)
    quality(root)
    preselection(root, plots)
    (root / "summary.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("Wrote", root / "summary.md")


if __name__ == "__main__":
    main()
