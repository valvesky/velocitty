"""First-key benchmark helpers: event matching, stage traces, statistics, quoting, options."""
import contextlib
import io
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import bench_first_key as bench


class Events(unittest.TestCase):
    def test_open_event_matches_title_or_hidden_workspace(self):
        line = f"openwindow>>55aa,{bench.WORKSPACE},,vbench-1-2"
        self.assertEqual(bench.opened_window(line, "vbench-1-2", True), "55aa")
        self.assertEqual(bench.opened_window(line, "another title", True), "55aa")
        self.assertIsNone(bench.opened_window(line, "another title", False))
        self.assertEqual(bench.opened_window("openwindow>>1f,3,kitty,a, b,c", "a, b,c", False), "1f")
        self.assertIsNone(bench.opened_window("openwindow>>1f,3,kitty,other", "vbench-1-2", True))
        self.assertIsNone(bench.opened_window("closewindow>>55aa", "vbench-1-2", True))
        self.assertIsNone(bench.opened_window("openwindow>>55aa,3", "vbench-1-2", True))


class Traces(unittest.TestCase):
    def test_stage_times_are_relative_to_launch_and_skip_noise(self):
        text = "startup main 2000000\nvelocitty: warning\nstartup pty 9500000\nstartup bad x\nstartup key 12000000 extra\n"
        self.assertEqual(bench.stage_times(text, 1_000_000), {"main": 1.0, "pty": 8.5})
        self.assertEqual(bench.stage_times("", 0), {})


class Statistics(unittest.TestCase):
    def test_summary(self):
        summary = bench.summarize([40, 10, 20, 30, 100])
        self.assertEqual((summary["min"], summary["median"], summary["max"]), (10, 30, 100))
        self.assertAlmostEqual(summary["p90"], 76)
        self.assertEqual(bench.summarize([7]), {"min": 7, "median": 7, "p90": 7, "max": 7})
        with self.assertRaises(ValueError):
            bench.summarize([])


class Quoting(unittest.TestCase):
    def test_lua_string_escapes_quotes_and_backslashes(self):
        self.assertEqual(bench.lua_string('a "b" \\c'), '"a \\"b\\" \\\\c"')


class Options(unittest.TestCase):
    def test_invalid_counts_are_rejected_before_launching(self):
        for flag, value in (("--runs", "0"), ("--runs", "-1"), ("--warmup", "-1"), ("--timeout", "0")):
            with self.subTest(flag=flag, value=value), contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(SystemExit) as raised:
                    bench.main([flag, value])
                self.assertEqual(raised.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
