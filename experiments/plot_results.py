"""plot_results.py - turn results/bench.csv and results/locality.csv into charts.

Usage:  python experiments/plot_results.py        (needs matplotlib)
Writes PNG charts to docs/img/.

Colors: one fixed hue per program version, used the same way in every chart
(baseline = blue, MVP = orange, final = aqua). Lines are labeled directly,
and every chart's numbers also appear as a table in the write-up.
"""
import csv
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import FuncFormatter

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "img")
os.makedirs(OUT, exist_ok=True)

BLUE, ORANGE, AQUA = "#257de0", "#f47230", "#00b894"
TEXT, TEXT2, GRID = "#191919", "#666666", "#e6e6e6"
COLOR = {"baseline_O2": BLUE, "mvp_O2": ORANGE, "optimized_O2": AQUA}
NAME = {"baseline_O2": "Baseline", "mvp_O2": "MVP (Unit 11)", "optimized_O2": "Final optimized"}

plt.rcParams.update({
    "font.family": "Calibri" if sys.platform == "win32" else "DejaVu Sans",
    "font.size": 11, "axes.edgecolor": "#bfbfbf", "axes.labelcolor": TEXT2,
    "xtick.color": TEXT2, "ytick.color": TEXT2, "axes.spines.top": False,
    "axes.spines.right": False, "axes.grid": True, "grid.color": GRID,
    "grid.linewidth": 0.8, "axes.axisbelow": True, "figure.dpi": 150,
})


def read(path):
    with open(os.path.join(ROOT, path), newline="") as f:
        return list(csv.DictReader(f))


def title(ax, text, sub=None):
    ax.set_title(text, loc="left", fontsize=13, fontweight="bold", color=TEXT, pad=22 if sub else 10)
    if sub:
        ax.text(0, 1.02, sub, transform=ax.transAxes, fontsize=10, color=TEXT2, va="bottom")


def ms_fmt(v, _):
    return f"{v / 1000:g} s" if v >= 1000 else f"{v:g} ms"


def sets_fmt(v, _):
    return f"{v / 1e6:g}M" if v >= 1e6 else f"{v / 1e3:g}K"


bench = read("results/bench.csv")
by = {}
for r in bench:
    by.setdefault(r["variant"], {})[int(r["sets"])] = r
sizes = sorted(by["baseline_O2"])

# 1. Scaling: total time vs input size, log-log.
fig, ax = plt.subplots(figsize=(7.5, 4.4))
for v in ["baseline_O2", "mvp_O2", "optimized_O2"]:
    xs = sizes
    ys = [float(by[v][n]["total_ms"]) for n in xs]
    ax.plot(xs, ys, color=COLOR[v], linewidth=2, marker="o", markersize=6,
            markeredgecolor="white", markeredgewidth=1.5)
    ax.annotate(f"{NAME[v]}  {ys[-1] / 1000:.2f} s", (xs[-1], ys[-1]), xytext=(8, 0),
                textcoords="offset points", va="center", fontsize=10, color=TEXT)
ax.set_xscale("log"); ax.set_yscale("log")
ax.xaxis.set_major_formatter(FuncFormatter(sets_fmt)); ax.set_xticks(sizes)
ax.xaxis.set_minor_formatter(FuncFormatter(lambda *_: ""))
ax.yaxis.set_major_formatter(FuncFormatter(ms_fmt))
ax.set_xlabel("Sets in log (10,000 lifters)"); ax.set_ylabel("Median total time (log scale)")
ax.set_xlim(sizes[0] * 0.8, sizes[-1] * 4.2)
title(ax, "Runtime vs input size", "gcc -O2, median of 9 timed runs; lower is better")
fig.tight_layout(); fig.savefig(os.path.join(OUT, "chart_scaling.png")); plt.close(fig)

# 2. Speedup of final over baseline per size (single series, no legend).
fig, ax = plt.subplots(figsize=(7.5, 3.6))
sp = [float(by["baseline_O2"][n]["total_ms"]) / float(by["optimized_O2"][n]["total_ms"]) for n in sizes]
labels = [sets_fmt(n, None) for n in sizes]
bars = ax.bar(labels, sp, color=AQUA, width=0.55)
for b, s in zip(bars, sp):
    ax.text(b.get_x() + b.get_width() / 2, b.get_height(), f"{s:.1f}x", ha="center",
            va="bottom", fontsize=10, color=TEXT, fontweight="bold")
ax.set_ylabel("Baseline time / optimized time"); ax.set_xlabel("Sets in log")
ax.grid(axis="x", visible=False); ax.set_ylim(0, max(sp) * 1.18)
title(ax, "Speedup of the final version over the baseline", "Both built with gcc -O2")
fig.tight_layout(); fig.savefig(os.path.join(OUT, "chart_speedup.png")); plt.close(fig)

# 3. Where the time goes at the largest size: share of load / process / cleanup.
n = sizes[-1]
phases = [("load_ms", "Load (read + parse)", "#1b64be"), ("process_ms", "Process (stats)", "#6aabf1"),
          ("cleanup_ms", "Cleanup (free)", "#b6d5f8")]
fig, ax = plt.subplots(figsize=(7.5, 3.0))
vs = ["optimized_O2", "mvp_O2", "baseline_O2"]
for i, v in enumerate(vs):
    vals = [float(by[v][n][k]) for k, _, _ in phases]
    tot = sum(vals); left = 0
    for (k, lab, col), val in zip(phases, vals):
        w = 100 * val / tot
        ax.barh(i, w, left=left, color=col, height=0.55, edgecolor="white", linewidth=2,
                label=lab if i == 0 else None)
        if w >= 9:
            ax.text(left + w / 2, i, f"{w:.0f}%", ha="center", va="center", fontsize=10,
                    color="white" if col == "#1b64be" else TEXT)
        left += w
    ax.text(101, i, f"{float(by[v][n]['total_ms']) / 1000:.2f} s", va="center", fontsize=10, color=TEXT)
ax.set_yticks(range(len(vs))); ax.set_yticklabels([NAME[v] for v in vs])
ax.set_xlim(0, 112); ax.set_xticks([0, 25, 50, 75, 100])
ax.xaxis.set_major_formatter(FuncFormatter(lambda v, _: f"{v:.0f}%"))
ax.grid(axis="y", visible=False)
ax.legend(loc="upper center", bbox_to_anchor=(0.45, -0.18), ncol=3, frameon=False, fontsize=10)
title(ax, f"Where the time goes ({sets_fmt(n, None)} sets)", "Share of total time per phase; total at right")
fig.tight_layout(); fig.savefig(os.path.join(OUT, "chart_phases.png")); plt.close(fig)

# 4. Compiler optimization levels, indexed to -O0 = 1.0 (one axis for both programs).
levels = [("O0", "-O0"), ("O2", "-O2"), ("O3", "-O3"), ("O3native", "-O3\n-march=native")]
fig, ax = plt.subplots(figsize=(7.5, 3.8))
width = 0.36
for j, (prog, col, label) in enumerate([("baseline", BLUE, "Baseline"), ("optimized", AQUA, "Final optimized")]):
    xs, ys = [], []
    for i, (lv, _) in enumerate(levels):
        key = f"{prog}_{lv}"
        if key in by and n in by[key]:
            xs.append(i + (j - 0.5) * width)
            ys.append(float(by[f"{prog}_O0"][n]["total_ms"]) / float(by[key][n]["total_ms"]))
    bars = ax.bar(xs, ys, width=width - 0.04, color=col, label=label)
    for b, y in zip(bars, ys):
        ax.text(b.get_x() + b.get_width() / 2, y, f"{y:.2f}x", ha="center", va="bottom", fontsize=10, color=TEXT)
ax.axhline(1, color="#999999", linewidth=1); ax.set_ylim(0, ax.get_ylim()[1] * 1.12)
ax.set_xticks(range(len(levels))); ax.set_xticklabels([l for _, l in levels])
ax.set_ylabel("Speed relative to -O0"); ax.grid(axis="x", visible=False)
ax.legend(frameon=False, loc="upper left", fontsize=10)
title(ax, f"What the compiler adds ({sets_fmt(n, None)} sets)", "Each program indexed to its own -O0 time; higher is faster")
fig.tight_layout(); fig.savefig(os.path.join(OUT, "chart_opt_levels.png")); plt.close(fig)

# 5. Working-set experiment: ns per set vs dense-table size.
loc_path = os.path.join(ROOT, "results", "locality.csv")
if os.path.exists(loc_path):
    loc = read("results/locality.csv")
    fig, ax = plt.subplots(figsize=(7.5, 4.2))
    for strat, col, label in [("dense", BLUE, "Dense table (direct updates)"), ("sort", AQUA, "Sort by user, then stream")]:
        rows = [r for r in loc if r["strategy"] == strat]
        xs = [float(r["table_mb"]) for r in rows]; ys = [float(r["ns_per_set"]) for r in rows]
        ax.plot(xs, ys, color=col, linewidth=2, marker="o", markersize=6, markeredgecolor="white", markeredgewidth=1.5)
        ax.annotate(label, (xs[-1], ys[-1]), xytext=(8, 0), textcoords="offset points", va="center", fontsize=10, color=TEXT)
    for size_mb, name in [(1.25, "L2 1.25 MB"), (24, "L3 24 MB")]:
        ax.axvline(size_mb, color="#999999", linewidth=1, linestyle="--")
        ax.text(size_mb * 1.06, ax.get_ylim()[1] * 0.97, name, fontsize=10, color=TEXT2, va="top")
    ax.set_xscale("log")
    ax.xaxis.set_major_formatter(FuncFormatter(lambda v, _: f"{v:g} MB"))
    ax.set_xlim(min(float(r["table_mb"]) for r in loc) * 0.7, max(float(r["table_mb"]) for r in loc) * 6)
    ax.set_ylim(bottom=0)
    ax.set_xlabel("Size of the dense stats table (grows with the number of lifters)")
    ax.set_ylabel("Stats phase, ns per set")
    title(ax, "Cache working-set experiment", "2M sets, i7-11800H; the table outgrowing L3 is where sorting starts to win")
    fig.tight_layout(); fig.savefig(os.path.join(OUT, "chart_locality.png")); plt.close(fig)

print("charts written to", OUT)
