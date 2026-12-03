#!/usr/bin/env python3
"""Time from launch until a key press reaches the program inside the terminal.

  python3 scripts/bench_first_key.py [--velocitty NAME=PATH ...] [--terminal NAME=COMMAND ...] [--runs 30]

Hyprland launches each terminal the way a keybind does, on a hidden workspace
so nothing steals focus. The instant Hyprland reports the window open, one key
press is sent to that window; a probe running inside the terminal timestamps
its own start and the arrival of that key. Times are milliseconds after the
launch request:

  mapped  the window is open in the compositor: key presses now reach it
  child   the program in the PTY is running (where a shell would start)
  key     the key press arrived at the program in the PTY

--velocitty builds also report their own stages (VELOCITTY_STARTUP_TRACE) in
milliseconds after process start; "main" is the launch-to-process-start time
spent in Hyprland and the dynamic loader.
--terminal takes a shell command in which {title} and {probe} are substituted:
  --terminal foot='foot -T {title} {probe}'
With no terminals given, zig-out/bin/velocitty is measured. Launches are
interleaved in seeded shuffled rounds. Requires a live Hyprland session and a C
compiler (cc or zig) for the probe. Standard library only.
"""

import argparse
import json
import math
import os
from pathlib import Path
import random
import select
import shutil
import signal
import socket
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent
WORKSPACE = "special:velocitty-bench"
TRACED = "VELOCITTY_STARTUP_TRACE=1 {binary} --title {{title}} -e {{probe}} 2>{{trace}}"


def lua_string(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def opened_window(line, title, hidden):
    if not line.startswith("openwindow>>"):
        return None
    fields = line.split(">>", 1)[1].split(",", 3)
    if len(fields) == 4 and (fields[3] == title or (hidden and fields[1] == WORKSPACE)):
        return fields[0]
    return None


def stage_times(trace_text, start_ns):
    stages = {}
    for line in trace_text.splitlines():
        fields = line.split()
        if len(fields) == 3 and fields[0] == "startup" and fields[2].isdigit():
            stages[fields[1]] = (int(fields[2]) - start_ns) / 1e6
    return stages


def percentile(values, fraction):
    ordered = sorted(values)
    position = (len(ordered) - 1) * fraction
    lower, upper = math.floor(position), math.ceil(position)
    return ordered[lower] + (ordered[upper] - ordered[lower]) * (position - lower)


def summarize(values):
    return {"min": min(values), "median": statistics.median(values),
            "p90": percentile(values, 0.9), "max": max(values)}


def build_probe(out_dir):
    source = ROOT / "scripts" / "keyprobe.c"
    probe = out_dir / "keyprobe"
    if probe.exists() and probe.stat().st_mtime >= source.stat().st_mtime:
        return probe
    out_dir.mkdir(parents=True, exist_ok=True)
    compiler = ["cc"] if shutil.which("cc") else ["zig", "cc"]
    subprocess.run([*compiler, "-O2", "-o", str(probe), str(source)], check=True)
    return probe


class Hyprland:
    def __init__(self):
        runtime = os.environ.get("XDG_RUNTIME_DIR")
        signature = os.environ.get("HYPRLAND_INSTANCE_SIGNATURE")
        if not runtime or not signature:
            raise RuntimeError("requires a live Hyprland session")
        self.base = f"{runtime}/hypr/{signature}"
        self.events = socket.socket(socket.AF_UNIX)
        self.events.connect(self.base + "/.socket2.sock")
        self.events.setblocking(False)
        self.pending = b""
        self.stamp = 0

    def request(self, command):
        with socket.socket(socket.AF_UNIX) as sock:
            sock.connect(self.base + "/.socket.sock")
            sock.sendall(command.encode())
            chunks = []
            while True:
                chunk = sock.recv(65536)
                if not chunk:
                    break
                chunks.append(chunk)
        return b"".join(chunks).decode(errors="replace")

    def dispatch(self, lua):
        reply = self.request("dispatch " + lua).strip()
        if reply != "ok":
            raise RuntimeError(f"hyprland rejected {lua}: {reply}")

    def clients(self):
        return json.loads(self.request("j/clients"))

    def drain(self):
        self.pending = b""
        while select.select([self.events], [], [], 0)[0]:
            if not self.events.recv(65536):
                raise RuntimeError("hyprland event socket closed")

    def wait_event(self, accept, deadline):
        while True:
            while b"\n" in self.pending:
                line, self.pending = self.pending.split(b"\n", 1)
                found = accept(line.decode(errors="replace"))
                if found is not None:
                    return self.stamp, found
            remaining = deadline - time.monotonic()
            if remaining <= 0 or not select.select([self.events], [], [], remaining)[0]:
                raise TimeoutError("timed out waiting for a hyprland event")
            chunk = self.events.recv(65536)
            self.stamp = time.monotonic_ns()
            if not chunk:
                raise RuntimeError("hyprland event socket closed")
            self.pending += chunk


def launch_once(hypr, command, probe, title, workdir, visible, timeout):
    out = os.path.join(workdir, title + ".txt")
    trace = os.path.join(workdir, title + ".trace")
    shell = command.format(title=title, probe=f"{probe} {out}", trace=trace)
    rules = "" if visible else f", {{ workspace = {lua_string(WORKSPACE + ' silent')} }}"
    deadline = time.monotonic() + timeout
    hypr.drain()
    address = None
    try:
        start = time.monotonic_ns()
        hypr.dispatch(f"hl.dsp.exec_cmd({lua_string(shell)}{rules})")
        mapped, address = hypr.wait_event(lambda line: opened_window(line, title, not visible), deadline)
        hypr.dispatch(f'hl.dsp.send_shortcut({{ mods = "", key = "a", window = "address:0x{address}" }})')
        while not os.path.exists(out):
            if time.monotonic() > deadline:
                raise TimeoutError("the key press never reached the probe")
            time.sleep(0.0005)
        child, key, byte = (int(v) for v in Path(out).read_text().split())
        if byte != ord("a") or key == 0:
            raise RuntimeError(f"probe read byte {byte}, expected the key press 'a'")
        hypr.wait_event(lambda line: True if line == f"closewindow>>{address}" else None, deadline)
    except BaseException:
        for client in hypr.clients():
            if client["title"] == title or client["address"] == f"0x{address}":
                os.kill(client["pid"], signal.SIGKILL)
        raise
    row = {"mapped": (mapped - start) / 1e6, "child": (child - start) / 1e6, "key": (key - start) / 1e6}
    if os.path.exists(trace):
        row["stages"] = stage_times(Path(trace).read_text(errors="replace"), start)
    return row


def report(name, rows):
    summary = {}
    print(f"\n{name}  ({len(rows)} launches)")
    print(f"  {'':<10}{'min':>8}{'median':>8}{'p90':>8}{'max':>8}")
    for metric in ("mapped", "child", "key"):
        summary[metric] = summarize([row[metric] for row in rows])
        print(f"  {metric:<10}" + "".join(f"{summary[metric][k]:>8.1f}" for k in ("min", "median", "p90", "max")))
    traced = [row["stages"] for row in rows if "main" in row.get("stages", {})]
    if traced:
        own = [row["key"] - row["stages"]["main"] for row in rows if "main" in row.get("stages", {})]
        summary["key_after_process_start"] = summarize(own)
        print(f"  key press after process start: median {statistics.median(own):.1f}, min {min(own):.1f}")
        names = sorted({stage for stages in traced for stage in stages},
                       key=lambda stage: statistics.median(s[stage] for s in traced if stage in s))
        summary["stages"] = {}
        print("  stages, median ms after process start (launch to main shown as is):")
        for stage in names:
            base = [s[stage] - (s["main"] if stage != "main" else 0) for s in traced if stage in s]
            summary["stages"][stage] = summarize(base)
            print(f"    {stage:<10}{statistics.median(base):>8.2f}")
    return summary


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--velocitty", action="append", default=[], metavar="NAME=PATH")
    parser.add_argument("--terminal", action="append", default=[], metavar="NAME=COMMAND")
    parser.add_argument("--runs", type=int, default=30)
    parser.add_argument("--warmup", type=int, default=3)
    parser.add_argument("--timeout", type=float, default=10, help="seconds per launch (default: 10)")
    parser.add_argument("--settle", type=float, default=0.05, help="seconds between launches (default: 0.05)")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--visible", action="store_true",
                        help="open on the active workspace (takes focus) instead of a hidden one")
    parser.add_argument("--json", type=Path, help="write every sample and the summaries to this file")
    args = parser.parse_args(argv)
    terminals = {}
    try:
        for item in args.velocitty or ([f"velocitty={ROOT / 'zig-out' / 'bin' / 'velocitty'}"] if not args.terminal else []):
            name, binary = item.split("=", 1)
            if not os.access(binary, os.X_OK):
                raise ValueError(f"not an executable: {binary}")
            terminals[name] = TRACED.format(binary=os.path.abspath(binary))
        for item in args.terminal:
            name, command = item.split("=", 1)
            terminals[name] = command
        hypr = Hyprland()
        probe = build_probe(ROOT / "bench" / "tools")
        rng = random.Random(args.seed)
        samples = {name: [] for name in terminals}
        serial = 0
        with tempfile.TemporaryDirectory(prefix="velocitty-first-key-") as workdir:
            for measured, rounds in ((False, args.warmup), (True, args.runs)):
                for index in range(rounds):
                    order = list(terminals)
                    rng.shuffle(order)
                    for name in order:
                        serial += 1
                        try:
                            row = launch_once(hypr, terminals[name], probe, f"vbench-{os.getpid()}-{serial}",
                                              workdir, args.visible, args.timeout)
                        except (RuntimeError, TimeoutError) as error:
                            raise RuntimeError(f"{name}, launch {serial}: {error}") from error
                        if measured:
                            samples[name].append(row)
                        time.sleep(args.settle)
                    print(f"\r{'measured' if measured else 'warmup'}: {index + 1}/{rounds} rounds",
                          end="", file=sys.stderr, flush=True)
                if rounds:
                    print(file=sys.stderr)
    except (OSError, RuntimeError, TimeoutError, ValueError, subprocess.SubprocessError) as error:
        parser.exit(1, f"\nerror: {error}\n")
    result = {"benchmark": "first-key-press", "runs": args.runs, "warmup": args.warmup, "seed": args.seed,
              "visible": args.visible, "load_avg_1m": os.getloadavg()[0], "platform": os.uname().release,
              "terminals": {}}
    for name, rows in samples.items():
        result["terminals"][name] = {"command": terminals[name], "summary_ms": report(name, rows), "samples_ms": rows}
    if args.json:
        args.json.write_text(json.dumps(result, indent=2) + "\n")
        print(f"\nwrote {args.json}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
