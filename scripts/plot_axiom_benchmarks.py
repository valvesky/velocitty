#!/usr/bin/env python3
"""Render the captured 1.3 -> 1.3.1 instruction comparison as SVG, and PNG when
rsvg-convert is available."""

import argparse
import json
from pathlib import Path
import statistics

from benchlib import BASELINE, FONT_FAMILY, GREEN, GRID, INK, INK_2, MIB, ROOT, SURFACE, esc, write_png

WORKLOADS = (
    ("progress", "Progress redraws", "106-byte updates"),
    ("progress-short", "Short redraws", "26-byte updates"),
    ("ascii", "Scrolling ASCII", "CRLF lines"),
    ("unicode", "Unicode", "Mixed scripts and emoji"),
    ("csi-short", "CSI redraws", "Cursor moves and short SGR"),
)


def comparison(data):
    rows = []
    for name, label, detail in WORKLOADS:
        samples = [
            [s["instructions"] for s in data["samples"]
             if s["workload"] == name and s["binary"] == binary]
            for binary in (0, 1)
        ]
        if not samples[0] or len(samples[0]) != len(samples[1]):
            raise ValueError(f"missing or unmatched samples for {name}")
        before, after = (statistics.median(s) for s in samples)
        if before <= 0 or after <= 0:
            raise ValueError(f"invalid instruction count for {name}")
        rows.append((label, detail, before, after))
    return rows


def runs_per_median(data):
    counts = {sum(s["workload"] == name and s["binary"] == binary for s in data["samples"])
              for name, _, _ in WORKLOADS for binary in (0, 1)}
    if len(counts) != 1:
        raise ValueError(f"workloads have different sample counts: {sorted(counts)}")
    return counts.pop()


def size_text(n):
    return f"{n // MIB} MiB" if n % MIB == 0 else f"{n // 1024} KiB"


def footer(data):
    """The measurement facts under the chart, from the results' experiment block."""
    exp = data["experiment"]
    return (
        f'{esc(exp["cpu"])} · {exp["grid"]["cols"]}×{exp["grid"]["rows"]} cells · '
        f'{size_text(exp["ring_bytes"])} ring · median of {runs_per_median(data)} interleaved runs',
        f'perf stat {esc(exp["metric"])} · {esc(exp["mode"])} · no rendering or presentation · {exp["date"]}',
    )


def chart(data):
    rows = comparison(data)
    facts = footer(data)
    width, height = 1800, 1120
    left, plot_width, top, pitch = 570, 810, 285, 130
    before_color, after_color = BASELINE, GREEN
    svg = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}" '
        f'viewBox="0 0 {width} {height}" role="img" aria-labelledby="title description" '
        f'font-family="{FONT_FAMILY}">',
        '<title id="title">Velocitty 1.3.1: fewer instructions for progress redraws</title>',
        '<desc id="description">User-mode instructions normalized to the 1.3 baseline. '
        'Lower is better. Progress redraws use about 65 percent fewer instructions.</desc>',
        f'<rect width="{width}" height="{height}" fill="{SURFACE}"/>',
        f'<text x="80" y="100" font-size="54" font-weight="500" fill="{INK}">Less work for progress redraws</text>',
        f'<text x="80" y="151" font-size="28" fill="{INK_2}">User-mode instructions · 1.3 baseline = 100% · lower is better</text>',
        f'<rect x="80" y="190" width="28" height="23" rx="3" fill="{before_color}"/>',
        f'<text x="122" y="210" font-size="24" fill="{INK_2}">1.3 before</text>',
        f'<rect x="370" y="190" width="28" height="23" rx="3" fill="{after_color}"/>',
        f'<text x="412" y="210" font-size="24" fill="{INK_2}">1.3.1 progress proof</text>',
        f'<text x="1720" y="259" text-anchor="end" font-size="23" fill="{INK_2}">Change</text>',
    ]
    for percent in (0, 25, 50, 75, 100):
        x = left + plot_width * percent / 100
        svg.append(f'<line x1="{x}" y1="275" x2="{x}" y2="940" stroke="{GRID}"/>')
        svg.append(f'<text x="{x}" y="259" text-anchor="middle" font-size="21" fill="{INK_2}">{percent}%</text>')
    for i, (label, detail, before, after) in enumerate(rows):
        y = top + i * pitch
        ratio = after / before
        change = (ratio - 1) * 100
        svg.extend((
            f'<text x="80" y="{y + 30}" font-size="29" font-weight="600" fill="{INK}">{esc(label)}</text>',
            f'<text x="80" y="{y + 61}" font-size="22" fill="{INK_2}">{esc(detail)}</text>',
            f'<text x="80" y="{y + 95}" font-size="23" fill="{INK_2}">{before / 1e6:.2f}M → {after / 1e6:.2f}M</text>',
            f'<rect data-row="{i}" data-series="before" x="{left}" y="{y + 20}" width="{plot_width}" height="24" rx="3" fill="{before_color}"/>',
            f'<rect data-row="{i}" data-series="after" x="{left}" y="{y + 58}" width="{plot_width * ratio:.3f}" height="24" rx="3" fill="{after_color}"/>',
            f'<text x="{left + plot_width + 14}" y="{y + 41}" font-size="22" fill="{INK_2}">100%</text>',
            f'<text x="{left + plot_width * ratio + 14:.3f}" y="{y + 79}" font-size="22" fill="{INK}">{ratio * 100:.1f}%</text>',
            f'<text x="1720" y="{y + 72}" text-anchor="end" font-size="30" font-weight="500" fill="{after_color}">{change:+.1f}%</text>',
        ))
    svg.extend((
        f'<line x1="80" y1="969" x2="1720" y2="969" stroke="{GRID}" stroke-width="2"/>',
        f'<text x="80" y="1011" font-size="23" fill="{INK_2}">{facts[0]}</text>',
        f'<text x="80" y="1047" font-size="22" fill="{INK_2}">{facts[1]}</text>',
        f'<text x="80" y="1083" font-size="21" fill="{INK_2}">Identical input per workload. These are instruction counts, not frame rates or input-latency measurements.</text>',
        '</svg>',
    ))
    return "\n".join(svg) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--results", type=Path, default=ROOT / "docs/performance-1.3.1.json")
    parser.add_argument("--output", type=Path, default=ROOT / "docs/velocitty-1.3.1-performance")
    args = parser.parse_args()
    data = json.loads(args.results.read_text())
    # The version contains dots, so preserve the complete prefix when adding a suffix.
    svg, png = Path(str(args.output) + ".svg"), Path(str(args.output) + ".png")
    svg.write_text(chart(data))
    print(f"wrote {svg}")
    write_png(svg, png)


if __name__ == "__main__":
    main()
