import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock, patch

import startup_pairs as runner


class StartupLoadTest(unittest.TestCase):
    def sample(self, launcher_cpu, gallery_cpu, idle_cpu, *, read_delay=0., start_width=0.):
        clock = SimpleNamespace(now=0.)
        child = Mock(pid=2)
        parent = Mock(pid=1)
        def parent_times():
            clock.now += read_delay  # Descheduled after GetSystemTimes, before process accounting.
            return SimpleNamespace(user=.4 + launcher_cpu(clock.now - .6), system=0.)
        parent.cpu_times.side_effect = parent_times
        child.cpu_times.side_effect = lambda: SimpleNamespace(user=gallery_cpu(clock.now - .6), system=0.)

        def spawn_record():
            clock.now = .6
            return (f'child=2\tsystem_s={.6-start_width}\tlauncher_s=0.6\tanchor_s=0.6\t'
                    'total_ticks=24000000\tidle_ticks=20000000\tlauncher_ticks=4000000\n').encode()

        proc = Mock(pid=1, returncode=0)
        proc.stdout.readline.side_effect = spawn_record
        proc.communicate.return_value = (b'created=1\tvis=2\tfirst=3\tcontent=4\tsettle=5\tclient=1920x1230\tlost=0', None)
        def system_ticks():
            t = max(0., clock.now - .6)
            return round((2.4 + 4*t)*1e7), round((2.0 + idle_cpu(t))*1e7)

        with (patch.object(runner, 'gate', return_value=(5., 0, 1.)),
              patch.object(runner.subprocess, 'Popen', return_value=proc),
              patch.object(runner.time, 'monotonic', side_effect=lambda: clock.now),
              patch.object(runner.time, 'perf_counter', side_effect=lambda: clock.now),
              patch.object(runner.time, 'sleep', side_effect=lambda s: setattr(clock, 'now', clock.now+s)),
              patch.object(runner.psutil, 'Process', side_effect=lambda pid: {1: parent, 2: child}[pid]),
              patch.object(runner.psutil, 'cpu_percent', return_value=17.),
              patch.object(runner.psutil, 'cpu_count', return_value=4),
              patch.object(runner, 'system_ticks', create=True, side_effect=system_ticks),
              patch.object(runner, 'inventory', return_value=(0, {1, 2})), patch.object(runner, 'ac', return_value=True)):
            return runner.measure('external', 'probe', Path('gallery.exe'), Path('launch.exe'), Path('.'), None)

    def test_setup_cpu_is_not_deducted_from_child_startup(self):
        # Four CPUs. Before spawn the launcher burns 0.4 CPU-s setting up capture.
        # After spawn: over 500 ms, 1.4 CPU-s busy, 0.4 owned, hence 50% unrelated.
        row, reason = self.sample(lambda t: .2*t, lambda t: .6*t, lambda t: 1.2*t)
        self.assertIn('load', reason)
        self.assertAlmostEqual(row['busy_pct'], 70.)
        self.assertAlmostEqual(row['other_pct'], 50.)
        self.assertAlmostEqual(row['sample_s'], .5)

    def test_descheduled_endpoint_cannot_discount_later_owned_work(self):
        def sample(delay):
            return self.sample(lambda t: .5*t, lambda t: t + max(0., t-.5),
                               lambda t: 1.2*min(t, .5) + 1.5*max(0., t-.5), read_delay=delay)

        # At 500 ms: (1.40 busy - .75 owned) / 2.00 capacity = 32.5%.
        row, reason = sample(0.)
        self.assertAlmostEqual(row['other_pct'], 32.5)
        self.assertIn('load', reason)
        # At 540 ms: another .10 CPU-s owned. The old mixed snapshot accepted at 27.5%.
        row, reason = sample(.040)
        self.assertIn('snapshot-skew', reason, row)
        self.assertAlmostEqual(row['sample_s'], .540)
        # Within the bound, the trailing system read must include the extra work too.
        row, reason = sample(.010)
        self.assertEqual(reason, 'load')
        self.assertAlmostEqual(row['other_pct'], round(100*.65/2.04, 3))

    def test_clean_load_requires_timely_start_snapshot(self):
        for width, expected in ((.010, ''), (.040, 'snapshot-skew')):
            with self.subTest(width=width):
                _, reason = self.sample(lambda t: .2*t, lambda t: .6*t, lambda t: 3*t, start_width=width)
                self.assertEqual(reason, expected)


if __name__ == '__main__':
    unittest.main()
