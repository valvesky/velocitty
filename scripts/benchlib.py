"""Shared pieces of the benchmark scripts: paths, statistics, machine facts,
argument validators, and the chart palette and PNG export."""

import argparse
import math
import platform
from pathlib import Path
import re
import shutil
import statistics
import subprocess
import sys

ROOT = Path(__file__).resolve().parent.parent
# velocitty-bench saves its logs under bench/ too; .gitignore ignores /bench.
BENCH_DIR = ROOT / "bench"
MIB = 1024 * 1024

FONT_FAMILY = "system-ui, -apple-system, Segoe UI, sans-serif"
SURFACE = "#fcfcfb"
INK = "#0b0b0b"
INK_2 = "#52514e"
MUTED = "#898781"
GRID = "#e1e0d9"
BASELINE = "#c3c2b7"
BLUE = "#2a78d6"
GREEN = "#15836b"
ORANGE = "#eb6834"
PURPLE = "#8963c7"


def percentile(values, fraction):
    """Linearly interpolated sample quantile (including endpoints)."""
    ordered = sorted(values)
    position = (len(ordered) - 1) * fraction
    lower, upper = math.floor(position), math.ceil(position)
    return ordered[lower] + (ordered[upper] - ordered[lower]) * (position - lower)


def summarize(values):
    if not values or any(not math.isfinite(v) for v in values):
        raise ValueError("samples must be a non-empty list of finite numbers")
    return {
        "min": min(values), "q1": percentile(values, 0.25), "median": percentile(values, 0.5),
        "q3": percentile(values, 0.75), "p90": percentile(values, 0.9), "max": max(values),
        "mean": statistics.mean(values),
    }


def positive_int(value):
    number = int(value)
    if number <= 0:
        raise argparse.ArgumentTypeError("must be a positive integer")
    return number


def nonnegative_int(value):
    number = int(value)
    if number < 0:
        raise argparse.ArgumentTypeError("must be a nonnegative integer")
    return number


def positive_float(value):
    number = float(value)
    if not math.isfinite(number) or number <= 0:
        raise argparse.ArgumentTypeError("must be finite and positive")
    return number


def git_rev():
    """Short HEAD hash, with "-dirty" under the same rule as velocitty-bench's
    gitRev (src/bench.zig): any `git status --porcelain` output, untracked
    files included."""
    def git(*args):
        return subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)
    try:
        rev = git("rev-parse", "--short=12", "HEAD")
        if rev.returncode or not rev.stdout.strip():
            return "unknown"
        status = git("status", "--porcelain")
    except OSError:
        return "unknown"
    dirty = status.returncode == 0 and status.stdout.strip()
    return rev.stdout.strip() + ("-dirty" if dirty else "")


def cpu_model():
    """The CPU line velocitty-bench's machineInfo reads ("model name", or
    "Hardware" on some ARM kernels)."""
    try:
        with open("/proc/cpuinfo") as f:
            for line in f:
                if line.startswith(("model name", "Hardware")):
                    return re.sub(r"\s+", " ", line.split(":", 1)[1]).strip()
    except OSError:
        pass
    return platform.processor() or platform.machine()


def esc(s):
    return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def write_png(svg, png):
    """Render svg to png with rsvg-convert; warn and skip when it is missing."""
    renderer = shutil.which("rsvg-convert")
    if renderer is None:
        print("PNG skipped: rsvg-convert not found", file=sys.stderr)
        return False
    subprocess.run([renderer, "-o", str(png), str(svg)], check=True)
    print(f"wrote {png}")
    return True
