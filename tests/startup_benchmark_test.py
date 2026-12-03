"""Startup benchmark statistics, charting, scheduling, and process failures."""
import contextlib
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest import mock
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import bench_startup as bench


def fixture():
    return {
        "runs": 5, "warmup": 2, "cpu": "Fixture CPU & <test>", "date": "2026-01-02",
        "rows": [{"terminal": key, "label": label, "samples_ms": [10, 11, 12, 13, 100]}
                 for key, label in bench.SERIES.items()],
    }


class Statistics(unittest.TestCase):
    def test_quartiles_whiskers_and_outliers(self):
        summary = bench.summarize([100, 13, 10, 12, 11])
        self.assertEqual([summary[k] for k in ("q1_ms", "median_ms", "q3_ms")], [11, 12, 13])
        self.assertEqual(summary["whisker_low_ms"], 10)
        self.assertEqual(summary["whisker_high_ms"], 13)
        self.assertEqual(summary["outliers_ms"], [100])

    def test_single_and_constant_samples(self):
        for values in ([12], [12] * 100):
            summary = bench.summarize(values)
            self.assertEqual(summary["median_ms"], 12)
            self.assertEqual(summary["outliers_ms"], [])
            ticks = bench.log_ticks(12, 12)
            self.assertLess(ticks[0], 12)
            self.assertGreater(ticks[-1], 12)

    def test_invalid_samples(self):
        for values in ([], [0], [-1], [float("nan")], [float("inf")]):
            with self.subTest(values=values), self.assertRaises(ValueError):
                bench.summarize(values)

    def test_extreme_tick_ranges(self):
        for low, high in ((0.001, 0.002), (1, 100000), (1000, 1000)):
            ticks = bench.log_ticks(low, high)
            self.assertLessEqual(ticks[0], low)
            self.assertGreaterEqual(ticks[-1], high)
            self.assertEqual(ticks, sorted(set(ticks)))


class Charts(unittest.TestCase):
    def test_svg_labels_and_escaping(self):
        svg = bench.chart(fixture())
        root = ET.fromstring(svg)
        content = " ".join(root.itertext())
        for label in ("Velocitty", "foot", "Monstar", "Lower is better", "Fixture CPU & <test>"):
            self.assertIn(label, content)
        self.assertIn("not time to first frame", content)
        self.assertNotIn("nan", svg)

    def test_single_sample_chart(self):
        result = fixture()
        for row in result["rows"]:
            row["samples_ms"] = [10]
        ET.fromstring(bench.chart(result))

    def test_chart_only_does_not_launch_or_modify_results(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "results.json"
            original = json.dumps(fixture())
            path.write_text(original)
            # An empty PATH makes any attempt to launch a terminal fail.
            with mock.patch.dict(os.environ, {"PATH": ""}), \
                    contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(bench.main(["--chart-only", "--out", directory]), 0)
            self.assertEqual(path.read_text(), original)
            self.assertEqual(sorted(p.name for p in Path(directory).iterdir()), ["chart.svg", "results.json"])
            ET.parse(Path(directory) / "chart.svg")


def fixture_terminal(directory, name, log):
    """A terminal stand-in that records its launch in `log` and runs `-e`."""
    terminal = directory / name
    terminal.write_text(
        f"#!{sys.executable}\n"
        "import os, sys\n"
        "if sys.argv[1:] == ['--version']:\n"
        "    print('fixture version 1')\n"
        "else:\n"
        "    assert sys.argv[1] == '-e'\n"
        f"    with open({str(log)!r}, 'a') as f: f.write({name!r} + '\\n')\n"
        "    os.execv(sys.argv[2], sys.argv[2:])\n"
    )
    terminal.chmod(0o755)
    return terminal


def alive(pid):
    try:
        stat = Path(f"/proc/{pid}/stat").read_text()
    except FileNotFoundError:
        return False
    return stat.rsplit(")", 1)[1].split()[0] != "Z"


class Measurement(unittest.TestCase):
    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux measurement harness")
    def test_interleaved_rounds_and_excluded_warmups(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            log = directory / "launches"
            paths = {key: str(fixture_terminal(directory, key, log)) for key in bench.SERIES}
            args = SimpleNamespace(**paths, runs=4, warmup=2, seed=0, timeout=10)
            with contextlib.redirect_stdout(io.StringIO()):
                result = bench.measure(args)
            launches = log.read_text().split()
        self.assertEqual(len(launches), (args.warmup + args.runs) * len(bench.SERIES))
        self.assertEqual(len(result["round_order"]), args.runs)
        for order in result["round_order"]:
            self.assertEqual(sorted(order), sorted(bench.SERIES))
        measured = launches[args.warmup * len(bench.SERIES):]
        self.assertEqual(measured, [key for order in result["round_order"] for key in order])
        self.assertGreater(len({tuple(order) for order in result["round_order"]}), 1)
        for row in result["rows"]:
            self.assertEqual(len(row["samples_ms"]), args.runs)
            self.assertTrue(all(sample > 0 for sample in row["samples_ms"]))
            self.assertEqual(row["command"][1:], ["-e", bench.resolve_binary("true")])

    def test_real_child_success_and_failure(self):
        self.assertGreater(bench.timed([sys.executable, "-c", "pass"], 5), 0)
        with self.assertRaisesRegex(RuntimeError, "exited 7: fixture failure"):
            bench.timed([sys.executable, "-c",
                         "import sys; sys.stderr.write('fixture failure'); sys.exit(7)"], 5)

    @unittest.skipUnless(sys.platform.startswith("linux"), "POSIX process groups and /proc")
    def test_timeout_leaves_no_child_of_the_terminal_alive(self):
        with tempfile.TemporaryDirectory() as directory:
            pid_file = Path(directory) / "child.pid"
            script = ("import subprocess, sys, time\n"
                      "child = subprocess.Popen([sys.executable, '-c', 'import time; time.sleep(30)'],\n"
                      "                         stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)\n"
                      f"open({str(pid_file)!r}, 'w').write(str(child.pid))\n"
                      "time.sleep(30)\n")
            with self.assertRaises(subprocess.TimeoutExpired):
                bench.timed([sys.executable, "-c", script], 1.5)
            pid = int(pid_file.read_text())
        deadline = time.monotonic() + 5
        while alive(pid) and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertFalse(alive(pid))

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux measurement harness")
    def test_full_cli_with_fixture_executables(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            terminal = fixture_terminal(directory, "fixture-terminal", directory / "launches")
            out = directory / "out"
            arguments = ["--runs", "2", "--warmup", "1", "--out", str(out)]
            for key in bench.SERIES:
                arguments += [f"--{key}", str(terminal)]
            with mock.patch.dict(os.environ, {"WAYLAND_DISPLAY": "fixture-no-display"}), \
                    contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(bench.main(arguments), 0)
            result = json.loads((out / "results.json").read_text())
            self.assertEqual(result["runs"], 2)
            for row in result["rows"]:
                self.assertEqual(len(row["samples_ms"]), 2)
                self.assertEqual(len(row["binary"]["sha256"]), 64)
                self.assertGreater(row["summary"]["median_ms"], 0)
            ET.parse(out / "chart.svg")

    def test_missing_binary_before_launch(self):
        with self.assertRaisesRegex(ValueError, "executable not found"):
            bench.resolve_binary("/does/not/exist/fixture-terminal")

    def test_invalid_cli_values(self):
        for flag, value in (("--runs", "0"), ("--runs", "-1"), ("--warmup", "-1"),
                            ("--timeout", "0"), ("--timeout", "nan"), ("--timeout", "inf")):
            with self.subTest(flag=flag, value=value), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as raised:
                    bench.main([flag, value])
                self.assertEqual(raised.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
