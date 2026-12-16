import contextlib
import io
import json
import runpy
import shutil
import subprocess
import sys
import unittest
import uuid
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import psutil


class EndOfBenches(Exception):
    pass


def report(app, ms):
    metric = {k: {'median': ms, 'min': ms} for k in ('gpu_ms', 'total_ms')}
    j = {k: metric for k in ('theme_dark', 'theme_light', 'list_scroll', 'popover_open', 'popover_close',
                              'popover_follow', 'rects_full', 'rects_hover', 'text_full')}
    j.update(idle=True, idle_after={'quiet_frames': 0}, gpu_first_frame={'total_ms': ms, 'submit_ms': ms},
             startup_ms={'process_to_gpu_frame': ms}, window={'width': 1920, 'height': 1230 if app=='gallery' else 1200,
             'scale': 1.5}, backend={'device': 'Iris'}, gpu={'device': 'Iris'})
    return j


class ResumeTest(unittest.TestCase):
    def test_resume_reruns_both_sides_of_interrupted_pair(self):
        scripts = Path(__file__).resolve().parent
        case = scripts.parents[1] / 'build' / ('pair-test-' + uuid.uuid4().hex)
        case.mkdir(parents=True)
        self.addCleanup(shutil.rmtree, case)
        for name in ('resume_ab.py', 'resume_summary.py'):
            shutil.copyfile(scripts / name, case / name)
        out = case / 'resume-c6b8db9-fd7286d-10'
        out.mkdir()
        calls = []

        def run(cmd, **kwargs):
            exe, flag, path = cmd
            self.assertEqual(flag, '--bench')
            calls.append(path.stem)
            ms = 999999 if path.stem == '1-fix-gallery' and calls.count(path.stem) == 1 else 2
            if path.stem == '1-main-gallery' and calls.count(path.stem) == 1:
                raise EndOfBenches  # first side finished, second never produced a sample
            path.write_text(json.dumps(report(exe.stem, ms)))
            return SimpleNamespace(returncode=0)

        def execute():
            with (patch.object(subprocess, 'check_output', side_effect=lambda *a, cwd: b'c6b8db9' if 'c6b8db9' in cwd.parts else b'fd7286d'),
                  patch.object(subprocess, 'run', side_effect=run),
                  patch.object(subprocess, 'Popen', side_effect=EndOfBenches),  # stop at interactive idle
                  patch.object(psutil, 'cpu_percent', return_value=10.),
                  patch.object(psutil, 'process_iter', return_value=[]),
                  patch.object(psutil, 'sensors_battery', return_value=SimpleNamespace(power_plugged=True)),
                  patch.object(sys, 'argv', [str(case / 'resume_ab.py')]),
                  contextlib.redirect_stdout(io.StringIO()), self.assertRaises(EndOfBenches)):
                runpy.run_path(str(case / 'resume_ab.py'), run_name='__main__')

        execute()
        prefix = len(calls)
        execute()
        summary = io.StringIO()
        with contextlib.redirect_stdout(summary):
            runpy.run_path(str(case / 'resume_summary.py'), run_name='__main__')
        self.assertNotIn('999999', summary.getvalue())
        self.assertEqual(calls[prefix:prefix+2], ['1-fix-gallery', '1-main-gallery'])
        self.assertEqual(calls.count('0-main-gallery'), 1)  # committed warmup was not repeated
        (out / '1-gallery-pair.json').unlink()
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(FileNotFoundError):
            runpy.run_path(str(case / 'resume_summary.py'), run_name='__main__')


if __name__ == '__main__':
    unittest.main()
