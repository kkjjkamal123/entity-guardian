#!/usr/bin/env python3
"""Compare guardian runs across policies.

    python3 plot.py g_baseline.csv g_fixed.csv g_smart.csv g_signal.csv   ->  compare.png + summary table

Needs matplotlib (pip3 install matplotlib).
"""
import csv
import math
import sys

import matplotlib

matplotlib.use("Agg")
import matplotlib.pyplot as plt

# Validated categorical slots 1-4 (dataviz default palette), fixed per policy, never by rank.
# Contrast < 3:1 on white for slots 2-4, so the summary table printed below is the required table view.
COLOR = {"baseline": "#257de0", "fixed": "#f47230", "smart": "#00b894", "signal": "#f2a600"}
TEXT, MUTED, GRID = "#1f1f1f", "#6b6b6b", "#e6e6e6"
# Unmanaged OTA load scenario from loadgen.c, shifted by the ~4 s startup in run_demo.sh.
LOADGEN_OFFSET = 4
PHASES = [(10, 30, "OTA ramp"), (30, 40, "spike"), (40, 60, "sustained")]
LINK = (20, 59)  # guardian time: sensor link congested (run_demo.sh)


def load(path):
    with open(path) as f:
        rows = list(csv.DictReader(f))
    if not rows:
        sys.exit(f"{path}: no rows")

    def col(k):
        return [float(r[k]) if r[k] not in ("", "nan") else math.nan for r in rows]

    levels = [r["levels"] for r in rows]
    changes = sum(
        sum(a != b for a, b in zip(p, q)) for p, q in zip(levels, levels[1:]) if len(p) == len(q)
    )
    keys = ["t", "worst_slack", "misses", "utility", "contained"]
    keys += [k for k in ("e2e_misses",) if k in rows[0]]  # older logs have no signal columns
    run = {k: col(k) for k in keys}
    run["mode"] = rows[0]["mode"]
    slack = [s for s in run["worst_slack"] if not math.isnan(s)]
    run["summary"] = {
        "misses": int(run["misses"][-1]),
        "min_slack": min(slack) if slack else math.nan,
        "utility": sum(run["utility"]) / len(rows),
        "changes": changes,
        "contained_s": sum(run["contained"]) * 0.05,
        "e2e": int(run["e2e_misses"][-1]) if "e2e_misses" in run else None,
    }
    return run


def main(paths):
    runs = [load(p) for p in paths]
    panels = [
        ("worst_slack", "Worst critical slack\n(fraction of deadline)"),
        ("misses", "Deadline misses\n(cumulative)"),
        ("e2e_misses", "End-to-end violations\n(signal age + response\n> budget, cumulative)"),
        ("utility", "Optional service\nutility kept (%)"),
    ]
    panels = [p for p in panels if all(p[0] in r for r in runs)]
    fig, axes = plt.subplots(len(panels), 1, figsize=(10, 2.6 * len(panels) + 0.4), sharex=True)
    for ax, (key, label) in zip(axes, panels):
        if key == "e2e_misses":
            ax.axvspan(*LINK, ymin=0.96, ymax=1, color="#9c9c9c", lw=0)
            ax.text(sum(LINK) / 2, 1.0, "sensor link congested", transform=ax.get_xaxis_transform(),
                    ha="center", va="bottom", fontsize=8, color=MUTED)
        for a, b, name in PHASES:
            ax.axvspan(a + LOADGEN_OFFSET, b + LOADGEN_OFFSET, color="#f4f4f4", zorder=0, lw=0)
            if ax is axes[0]:
                ax.text((a + b) / 2 + LOADGEN_OFFSET, 1.02, name, transform=ax.get_xaxis_transform(),
                        ha="center", va="bottom", fontsize=8, color=MUTED)
        for r in runs:
            ax.plot(r["t"], r[key], color=COLOR.get(r["mode"], TEXT), lw=1.5, label=r["mode"])
        ax.set_ylabel(label, color=TEXT, fontsize=9)
        ax.grid(axis="y", color=GRID, lw=0.8)
        for s in ("top", "right"):
            ax.spines[s].set_visible(False)
        for s in ("left", "bottom"):
            ax.spines[s].set_color(GRID)
        ax.tick_params(colors=MUTED, labelsize=8)
    axes[0].axhline(0, color=MUTED, lw=1, ls="--")
    axes[0].text(0, 0, " deadline", color=MUTED, fontsize=8, va="bottom")
    axes[-1].set_xlabel("time (s)", color=TEXT, fontsize=9)
    fig.suptitle(f"Same OTA-load scenario on QNX 8.0 / Raspberry Pi 5, {len(runs)} policies", color=TEXT, fontsize=11)
    # lines converge after recovery, so one shared legend instead of end labels
    fig.legend(*axes[0].get_legend_handles_labels(), loc="upper center", bbox_to_anchor=(0.5, 0.955),
               ncol=len(runs), frameon=False, fontsize=9, labelcolor=TEXT)
    fig.tight_layout(rect=(0, 0, 1, 0.93))
    fig.savefig("compare.png", dpi=150)

    print("| policy | deadline misses | end-to-end violations | worst slack | mean utility kept | level changes | contained |")
    print("|---|---|---|---|---|---|---|")
    for r in runs:
        s = r["summary"]
        e2e = "-" if s["e2e"] is None else s["e2e"]
        print(f"| {r['mode']} | {s['misses']} | {e2e} | {s['min_slack']:+.2f} | {s['utility']:.1f}% "
              f"| {s['changes']} | {s['contained_s']:.1f} s |")
    print("\nwrote compare.png")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1:])
