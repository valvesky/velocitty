"""Exact/text-skipping measurement modes and three-series Ghostty charts."""
import base64
import contextlib
import io
import json
import os
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest import mock
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import bench_vs_ghostty as bench


def fixture(skipping=True):
    row = {"test": "ascii", "label": "ASCII & UTF-8", "bytes": bench.MIB}
    for key in bench.SERIES:
        if key != "velocitty_skip" or skipping:
            row[key] = {"cpu_mbps": 100, "wall_mbps": 50}
    return {
        "metric": "cpu", "rows": [row], "cpu": "Fixture CPU & <test>",
        "velocitty": "revision-dirty", "ghostty": "1.4.0", "grid": "120x80",
        "runs": 5, "date": "2026-01-02", "load_avg_1m": 1.0,
    }


class Charts(unittest.TestCase):
    def test_equal_rates_have_separate_lanes_and_aligned_values(self):
        root = ET.fromstring(bench.chart(fixture()))
        text = " ".join(root.itertext())
        for label in ("Velocitty exact", "Velocitty text skipping", "Ghostty", "--drop",
                      "no rendering/presentation", "Fixture CPU & <test>", "ASCII & UTF-8"):
            self.assertIn(label, text)
        bars = root.findall('{*}rect[@data-role="bar"]')
        self.assertEqual(len(bars), 3)
        self.assertEqual(len({b.attrib["width"] for b in bars}), 1)
        self.assertEqual(len({b.attrib["y"] for b in bars}), 3)
        self.assertEqual({b.attrib["data-series"] for b in bars}, set(bench.SERIES))
        values = [c for c in root.findall("{*}text") if c.text == "100.0 MB/s"]
        self.assertEqual(len(values), 3)
        self.assertEqual(len({c.attrib["x"] for c in values}), 1)
        self.assertIn("reference", text)

    def test_linear_bars_start_at_zero_and_preserve_rate_ratios(self):
        for metric in ("cpu", "wall"):
            with self.subTest(metric=metric):
                result = fixture()
                result["metric"] = metric
                for key, rate in zip(bench.SERIES, (100, 200, 300)):
                    result["rows"][0][key][f"{metric}_mbps"] = rate
                root = ET.fromstring(bench.chart(result))
                self.assertIn("linear scale from zero", " ".join(root.itertext()))
                bars = root.findall('{*}rect[@data-role="bar"]')
                self.assertEqual(len({b.attrib["x"] for b in bars}), 1)
                widths = [float(b.attrib["width"]) for b in bars]
                self.assertAlmostEqual(widths[1], 2 * widths[0], delta=0.2)
                self.assertAlmostEqual(widths[2], 3 * widths[0], delta=0.2)

    def test_each_workload_has_an_independent_linear_scale(self):
        result = fixture()
        other = fixture()["rows"][0]
        for row, multiplier in ((result["rows"][0], 1), (other, 1000)):
            for key, rate in zip(bench.SERIES, (100, 200, 300)):
                row[key]["cpu_mbps"] = rate * multiplier
        result["rows"].append(other)
        root = ET.fromstring(bench.chart(result))
        bars = root.findall('{*}rect[@data-role="bar"]')
        self.assertEqual([b.attrib["width"] for b in bars[:3]],
                         [b.attrib["width"] for b in bars[3:]])
        self.assertIn("compare bar lengths within each workload only", " ".join(root.itertext()))

    def test_legacy_exact_only_results_still_render(self):
        root = ET.fromstring(bench.chart(fixture(skipping=False)))
        self.assertEqual(len(root.findall('{*}rect[@data-role="bar"]')), 2)
        self.assertNotIn("Velocitty text skipping", " ".join(root.itertext()))

    def test_markers_are_embedded_and_distinct_per_series(self):
        root = ET.fromstring(bench.chart(fixture()))
        symbols = {s.attrib["id"]: s for s in root.findall("{*}defs/{*}symbol")}
        markers = root.findall("{*}use")
        self.assertEqual({m.attrib["data-series"] for m in markers}, set(bench.SERIES))
        self.assertEqual(len({m.attrib["href"] for m in markers}), len(bench.SERIES))
        for marker in markers:
            uri = symbols[marker.attrib["href"].removeprefix("#")].find("{*}image").attrib["href"]
            self.assertTrue(uri.startswith("data:image/png;base64,"))
            self.assertTrue(base64.b64decode(uri.split(",", 1)[1]).startswith(b"\x89PNG\r\n\x1a\n"))

    def test_inconsistent_modes_are_rejected(self):
        result = fixture()
        other = fixture(skipping=False)["rows"][0]
        result["rows"].append(other)
        with self.assertRaisesRegex(ValueError, "same benchmark modes"):
            bench.chart(result)

    def test_chart_only_preserves_measurements_and_does_not_run_benchmarks(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "results.json"
            original = json.dumps(fixture())
            path.write_text(original)
            # An empty PATH makes any attempt to build or run a benchmark fail.
            with mock.patch.object(sys, "argv", ["bench_vs_ghostty.py", "--chart-only", "--out", directory]), \
                    mock.patch.dict(os.environ, {"PATH": ""}), \
                    contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
                bench.main()
            self.assertEqual(path.read_text(), original)
            self.assertEqual(sorted(p.name for p in Path(directory).iterdir()), ["chart.svg", "results.json"])
            ET.parse(Path(directory) / "chart.svg")


FAKE_BENCH = """#!{python}
import pathlib, sys
args = sys.argv[1:]
print("ghostty version=1.4.0", file=sys.stderr)
if "--dump" in args:
    out = pathlib.Path(args[args.index("--dump") + 1])
    for name in ("csi", "single_image", "future_payload", "ascii"):
        with (out / f"kitten-{{name}}.bin").open("wb") as stream:
            stream.truncate({size})
elif args[:1] == ["+terminal-stream"]:
    data = next(a for a in args if a.startswith("--data="))
    pathlib.Path(data.removeprefix("--data=")).read_bytes()
"""


class Measurement(unittest.TestCase):
    def test_every_dumped_payload_is_timed_in_all_modes_on_the_same_file(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            tools = {}
            for name in ("velocitty-bench", "ghostty-bench"):
                tools[name] = directory / name
                tools[name].write_text(FAKE_BENCH.format(python=sys.executable, size=bench.MIB))
                tools[name].chmod(0o755)
            out = directory / "out"
            (out / "data").mkdir(parents=True)
            (out / "data" / "kitten-removed.bin").write_bytes(b"stale")
            args = SimpleNamespace(velocitty_bench=str(tools["velocitty-bench"]),
                                   ghostty_bench=str(tools["ghostty-bench"]),
                                   out=str(out), reps=2, runs=3, metric="cpu")
            with contextlib.redirect_stdout(io.StringIO()):
                result = bench.measure(args)
        self.assertEqual([row["test"] for row in result["rows"]], ["ascii", "csi", "future_payload"])
        self.assertEqual([row["label"] for row in result["rows"]], ["ASCII", "CSI", "future_payload"])
        self.assertEqual(result["ghostty"], "1.4.0")
        for row in result["rows"]:
            self.assertEqual(row["bytes"], bench.MIB)
            payloads = {next(a for a in row[key]["command"] if a.startswith("--data=")) for key in bench.SERIES}
            self.assertEqual(len(payloads), 1)
            self.assertEqual(row["velocitty"]["command"][0], str(tools["velocitty-bench"]))
            self.assertEqual(row["velocitty_skip"]["command"][0], str(tools["velocitty-bench"]))
            self.assertEqual(row["ghostty"]["command"][0], str(tools["ghostty-bench"]))
            self.assertIn("--drop", row["velocitty_skip"]["command"])
            for key in ("velocitty", "ghostty"):
                self.assertNotIn("--drop", row[key]["command"])
            self.assertEqual({order[0] for order in row["round_order"]}, set(bench.SERIES))
            for key in bench.SERIES:
                self.assertEqual(len(row[key]["samples"]), args.runs)
                self.assertGreater(row[key]["cpu_mbps"], 0)


if __name__ == "__main__":
    unittest.main()
