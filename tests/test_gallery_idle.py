"""Offline accounting checks: no desktop, child process, or real counters."""

import json
import shutil
import sys
import unittest
import uuid
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

if sys.platform == "win32":
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
    import gallery_idle as idle


@unittest.skipUnless(sys.platform == "win32", "Windows probe")
class GalleryIdle(unittest.TestCase):
    def test_exit_and_reused_tid_between_snapshots(self):
        # A long-lived thread gains 3 cycles, exits, then another lifetime with
        # the same numeric TID gains 10 cycles and exits before the end read.
        child = idle.Child(SimpleNamespace(pid=12, _handle=99), True)
        events = iter([(2, 20), (4, 20), (2, 21), (4, 21)])

        def deliver(event, ms):
            kind, handle = next(events)
            e = event._obj
            e.kind, e.pid, e.tid, e.data.thread.thread = kind, 12, 42, handle
            return True

        with (patch.object(idle, "debug_wait", deliver), patch.object(idle, "resume", return_value=True),
              patch.object(idle, "open_thread", side_effect=[20, 21]),
              patch.object(idle, "thread_owner", return_value=12), patch.object(idle, "thread_info", return_value=-1),
              patch.object(idle, "cycles", side_effect=[1000, 100, 1001, 1014, 103, 10, 1015])):
            child.pump(0)
            start = child.snapshot()
            for _ in range(3):
                child.pump(0)
            end = child.snapshot()

        self.assertEqual(child.live, {})
        self.assertEqual([t["tid"] for t in child.threads], [42, 42])
        self.assertTrue(all(t["exited"] is not None for t in child.threads))
        self.assertEqual(idle.reconcile(start, end), ([3, 10], [0, 2]))

    def test_unreconciled_cycles_are_not_assigned_to_a_worker(self):
        start = (0, 500, [70], 500, 0)
        end = (10, 700, [70], 700, 10)
        self.assertEqual(idle.reconcile(start, end), ([0], [200, 200]))


@unittest.skipUnless(sys.platform == "win32", "Windows probe")
class GalleryIdleReport(unittest.TestCase):
    def setUp(self):
        self.root = Path(__file__).resolve().parents[1] / "build" / ("idle-調査-" + uuid.uuid4().hex)
        self.exe = self.root / "build" / "release" / "gallery.exe"
        self.exe.parent.mkdir(parents=True)
        self.addCleanup(shutil.rmtree, self.root)
        self.exe.write_bytes(b"synthetic release")
        self.out = self.root / "build" / "調査"
        self.events = []
        self.start_patch(idle, "__file__", str(self.root / "tools" / "gallery_idle.py"))
        self.start_patch(idle.platform, "machine", return_value="AMD64")
        self.start_patch(idle.platform, "version", return_value="synthetic")
        self.start_patch(idle.subprocess, "Popen", side_effect=AssertionError("unexpected child"))
        self.start_patch(idle.subprocess, "check_output", side_effect=self.event("head", "abc"))
        self.start_patch(idle.hashlib, "file_digest",
                         side_effect=self.event("hash", SimpleNamespace(hexdigest=lambda: "123")))
        self.start_patch(idle, "mutex", return_value=7)
        self.lock = self.start_patch(idle, "wait", side_effect=self.event("lock", 0))
        self.start_patch(idle, "release", side_effect=self.event("release", True))
        self.start_patch(idle, "close", return_value=True)

    def start_patch(self, *args, **kwargs):
        ctx = patch.object(*args, **kwargs)
        self.addCleanup(ctx.stop)
        return ctx.start()

    def event(self, name, value):
        def f(*args, **kwargs):
            self.events.append(name)
            return value
        return f

    def invoke(self, mode, observations):
        def sample(exe, trace, settle, debug, row):
            self.events.append("sample")
            observation = next(observations)
            if isinstance(observation, BaseException):
                raise observation
            cycles, frames = observation
            row.update(process_cycles=cycles, possible_interval_frames=frames, startup_frames=1)

        observations = iter(observations)
        with patch.object(idle, "sample", sample):
            return self.run_mode(mode)

    def run_mode(self, mode):
        with patch.object(sys, "argv", ["probe", mode, "--settle", "8", "--private-quiet", "--out", str(self.out)]):
            code = idle.main()
        return code, json.loads((self.out / "samples.json").read_bytes())

    def test_gate_requires_three_zero_rows(self):
        for obs, verdicts in [([(0, 0)] * 3, ["pass"] * 3),
                              ([(200, 0)] * 3, ["fail"] * 3),
                              ([(0, 0), (0, 1), (0, 0)], ["pass", "fail", "pass"])]:
            with self.subTest(obs=obs):
                self.out = self.out.with_name(uuid.uuid4().hex)
                code, report = self.invoke("gate", obs)
                failed = "fail" in verdicts
                self.assertEqual(code, int(failed))
                self.assertEqual(report["verdict"], "fail" if failed else "pass")
                self.assertEqual([r["verdict"] for r in report["rounds"]], verdicts)

    def test_invalid_is_not_a_valid_failure_or_an_excuse_to_drop_rows(self):
        code, report = self.invoke("gate", [(200, 0), RuntimeError("lost foreground")])
        self.assertEqual(code, 2)
        self.assertEqual(report["verdict"], "invalid")
        self.assertEqual([r["verdict"] for r in report["rounds"]], ["fail", "invalid", "invalid"])
        self.assertIn("lost foreground", report["rounds"][1]["error"])
        self.assertIn("not attempted", report["rounds"][2]["error"])

    def test_provenance_and_diagnose_observation_inside_lock(self):
        code, report = self.invoke("diagnose", [(200, 1)])
        self.assertEqual(self.events, ["lock", "head", "hash", "sample", "release"])
        self.assertEqual(code, 0)
        self.assertNotIn("verdict", report)
        self.assertNotIn("verdict", report["rounds"][0])

    def test_busy_slot_does_not_read_provenance(self):
        self.lock.side_effect = self.event("busy", 258)
        with self.assertRaisesRegex(RuntimeError, "HeavyBuild"):
            self.invoke("gate", [])
        self.assertEqual(self.events, ["busy"])

    def test_move_denied_retains_nonempty_trace_and_reports_recovery_path(self):
        staged = []
        def collect(exe, local, settle, debug, result):
            staged.append(local)
            local.write_bytes(b"complete synthetic trace")

        with (patch.object(idle, "collect", collect), patch.object(idle, "check_quiet", return_value=0),
              patch.object(idle.shutil, "move", side_effect=PermissionError("destination denied"))):
            code, report = self.run_mode("gate")
        self.assertEqual(code, 2)
        self.assertEqual(report["verdict"], "invalid")
        self.assertEqual(len(staged), 1)
        self.assertTrue(staged[0].is_file(), "only copy of trace lost")
        self.assertEqual(staged[0].read_bytes(), b"complete synthetic trace")
        self.assertIn(str(staged[0].resolve()), report["rounds"][0]["error"])
        self.assertIn("destination denied", report["rounds"][0]["error"])

    def test_missing_exe_persists_three_invalid_rows_before_unlock(self):
        path = self.out / "samples.json"
        initial, at_unlock = [], []
        real_open = Path.open
        def open_file(p, *args, **kwargs):
            if p == self.exe:
                initial.append(json.loads(path.read_bytes()) if path.exists() else None)
                raise FileNotFoundError("synthetic missing release")
            return real_open(p, *args, **kwargs)
        def unlock(handle):
            at_unlock.append(json.loads(path.read_bytes()) if path.exists() else None)
            return True

        with patch.object(Path, "open", open_file), patch.object(idle, "release", unlock):
            code, report = self.invoke("gate", [])
        self.assertEqual(code, 2)
        self.assertEqual(initial[0]["verdict"], "invalid")
        self.assertEqual(at_unlock, [report])
        self.assertIn("synthetic missing release", report["error"])
        self.assertEqual(report["verdict"], "invalid")
        self.assertEqual([r["verdict"] for r in report["rounds"]], ["invalid"] * 3)
        self.assertEqual([r["error"] for r in report["rounds"]], ["not attempted"] * 3)
        self.assertNotIn("sample", self.events)

    def test_sampling_interrupt_returns_two_after_recording_the_invalid_round(self):
        try:
            code, report = self.invoke("gate", [KeyboardInterrupt()])
        except KeyboardInterrupt:
            self.fail("interrupt escaped instead of returning 2")
        self.assertEqual(code, 2)
        self.assertEqual(report["verdict"], "invalid")
        self.assertEqual([r["error"] for r in report["rounds"]],
                         ["KeyboardInterrupt", "not attempted", "not attempted"])
        self.assertEqual(self.events, ["lock", "head", "hash", "sample", "release"])

    def test_ascii_argv_unicode_artifact_and_cleanup_on_error(self):
        self.out.mkdir()
        seen = set()
        def launch(argv, *, cwd, creationflags):
            self.assertEqual(cwd, self.exe.parent)
            name = str(argv[argv.index("--trace") + 1])
            self.assertTrue(name.isascii() and name == Path(name).name)
            self.assertNotIn(name, seen)
            seen.add(name)
            if len(seen) == 1:
                (cwd / name).write_bytes(b"partial trace")
            raise RuntimeError("synthetic abort")
        with (patch.object(idle, "check_quiet", return_value=0),
              patch.object(idle.subprocess, "Popen", launch)):
            for i in range(2):
                dest = self.out / f"記録-{i}.json"
                with self.assertRaisesRegex(RuntimeError, "synthetic abort"):
                    idle.sample(self.exe, dest, 8, False, {})
                if i == 0:
                    self.assertEqual(dest.read_bytes(), b"partial trace")
                else:
                    self.assertFalse(dest.exists())
                self.assertEqual(list(self.exe.parent.iterdir()), [self.exe])


if __name__ == "__main__":
    unittest.main()
