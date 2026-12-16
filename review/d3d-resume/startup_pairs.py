"""Reproduce the Windows #185 startup gate. Requires Python and psutil."""
import argparse
import ctypes
import csv
import hashlib
import json
import queue
import subprocess
import threading
import time
from pathlib import Path
from ctypes import wintypes

import psutil


def inventory():
    names = {p.pid: (p.info['name'] or '').lower() for p in psutil.process_iter(['name'])}
    compilers = sum(n in ('clang-cl.exe', 'clang.exe', 'lld-link.exe', 'link.exe', 'cl.exe') for n in names.values())
    other_ui = {i for i, n in names.items() if n in ('gallery.exe', 'spike.exe', 'launch.exe', 'tests.exe')}
    return compilers, other_ui


def ac():
    return psutil.sensors_battery().power_plugged


def gate():
    start = time.monotonic()
    while time.monotonic() - start < 7200:
        pre = psutil.cpu_percent(interval=1)
        if pre < 30:
            compilers, ui = inventory()
            if not ui and ac():
                return pre, compilers, round(time.monotonic() - start, 1)
    raise RuntimeError('No quiet AC-powered launch slot in two hours')


def identity(root):
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip()
    exe = root / 'build' / 'release' / 'gallery.exe'
    return exe, head, hashlib.sha256(exe.read_bytes()).hexdigest()


def system_ticks():
    idle, kernel, user = (wintypes.FILETIME() for _ in range(3))
    if not ctypes.windll.kernel32.GetSystemTimes(ctypes.byref(idle), ctypes.byref(kernel), ctypes.byref(user)):
        raise ctypes.WinError()
    def ticks(ft):
        return (ft.dwHighDateTime << 32) | ft.dwLowDateTime
    return ticks(kernel) + ticks(user), ticks(idle)


def child_start(p):
    line = queue.Queue(maxsize=1)
    threading.Thread(target=lambda: line.put(p.stdout.readline()), daemon=True).start()
    try:
        record = line.get(timeout=30).decode('ascii').strip()
    except queue.Empty:
        raise RuntimeError('No load anchor within 30 s of starting the launcher') from None
    fields = dict(field.split('=', 1) for field in record.split('\t') if '=' in field)
    if not {'child', 'system_s', 'launcher_s', 'anchor_s', 'total_ticks', 'idle_ticks', 'launcher_ticks'} <= fields.keys():
        raise RuntimeError('Missing child load anchor: use --launcher built from the reviewed tools/launch.cpp')
    return fields


def timed_read(read):
    return time.perf_counter(), read()


def measure(kind, key, exe, launcher, out, position):
    result = out / (key + '.json')
    cmd = [launcher, exe, '--load-anchor', '1']
    if kind == 'internal':
        cmd += ['--direct', '1', '--show', '-1', '--args', subprocess.list2cmdline(['--bench', str(result)])]
    else:
        cmd += ['--observe', '2500', '--idle', '2000', '--show', '1']
    if position:
        cmd += ['--at', position]
    pre, build_pre, wait = gate()
    p = subprocess.Popen(cmd, cwd=exe.parent, stdout=subprocess.PIPE)
    try:
        anchor = child_start(p)
        start = float(anchor['anchor_s'])  # QueryPerformanceCounter, same clock as perf_counter on Windows
        start_system, start_launcher = float(anchor['system_s']), float(anchor['launcher_s'])
        owned = [psutil.Process(p.pid), psutil.Process(int(anchor['child']))]
        time.sleep(max(0, start + .5 - time.perf_counter()))
        # Bracket both process reads; only the trailing system counters enclose all owned work.
        probe, (probe_total, probe_idle) = timed_read(system_ticks)
        (launcher_s, launcher_cpu), (gallery_s, gallery_cpu) = (timed_read(proc.cpu_times) for proc in owned)
        tail, (total, idle) = timed_read(system_ticks)
        end = time.perf_counter()
        elapsed = end - start
        base_total, base_idle = int(anchor['total_ticks']), int(anchor['idle_ticks'])
        capacity, idle_delta = total - base_total, idle - base_idle
        if (not start_system <= start_launcher <= start <= probe or capacity == 0
                or not 0 <= probe_idle - base_idle <= probe_total - base_total
                or not 0 <= idle - probe_idle <= total - probe_total):
            raise RuntimeError('Invalid GetSystemTimes interval at child creation')
        busy = 100 * (capacity - idle_delta) / capacity
        own_delta = sum(round((t.user + t.system) * 1e7) for t in (launcher_cpu, gallery_cpu)) - int(anchor['launcher_ticks'])
        own_pct = 100 * own_delta / capacity
        background = max(0, busy - own_pct)
        build_post, ui = inventory()
        other_ui = len(ui - {proc.pid for proc in owned})
        plugged = ac()
        stdout, _ = p.communicate(timeout=240)
    except BaseException:
        if p.poll() is None:
            for child in psutil.Process(p.pid).children(recursive=True):
                try: child.kill()
                except psutil.NoSuchProcess: pass
        p.kill()
        p.wait()
        raise
    row = dict(pre_pct=pre, busy_pct=busy, owned_pct=round(own_pct, 3), other_pct=round(background, 3), sample_s=round(elapsed, 4),
               start_system_s=start_system, start_launcher_s=start_launcher, child_anchor_s=start,
               probe_system_s=probe, end_launcher_s=launcher_s, end_gallery_s=gallery_s, end_system_s=tail, snapshot_done_s=end,
               compilers_pre=build_pre, compilers_post=build_post, other_ui=other_ui, ac=int(plugged),
               gate_wait_s=wait, rc=p.returncode)
    reasons = []
    if max(start - start_system, end - probe) > .020: reasons.append('snapshot-skew')
    if elapsed > .55: reasons.append('late-window')
    if background >= 30: reasons.append('load')
    if other_ui: reasons.append('other-ui')
    if not plugged: reasons.append('power')
    if kind == 'internal':
        j = json.loads(result.read_bytes())
        assert p.returncode == 0 or (p.returncode == 1 and (not j['idle'] or j['idle_after']['quiet_frames']))
        assert 'Iris' in j['backend']['device'] and j['window'] == dict(width=1920, height=1230, scale=1.5)
        row.update(j['startup_ms'], first_total=j['gpu_first_frame']['total_ms'],
                   first_submit=j['gpu_first_frame']['submit_ms'], quads=j['gpu_first_frame']['quads'],
                   theme_dark=j['theme_dark']['gpu_ms']['median'], theme_light=j['theme_light']['gpu_ms']['median'])
    else:
        assert not p.returncode
        fields = dict(v.split('=', 1) for v in stdout.decode().strip().split('\t') if '=' in v)
        row.update({name: float(fields[name]) for name in ('created', 'vis', 'first', 'content', 'settle')})
        if fields['client'] != '1920x1230' or row['content'] < 0 or int(fields['lost']):
            reasons.append('capture')
    return row, ','.join(reasons)


def schedule(kind, exes, launcher, out, position):
    with (out / (kind + '.csv')).open('x', newline='') as f:
        writer = None
        pair = 0
        for attempt in range(1, 81):
            sides = ('A', 'B') if pair % 2 == 0 else ('B', 'A')
            pending = []
            for side in sides:
                row, why = measure(kind, f'{kind}-{attempt}-{side}', exes[side], launcher, out, position)
                pending.append(dict(attempt=attempt, pair=pair, side=side, reason=why, **row))
            reject = any(r['reason'] for r in pending)
            for r in pending:
                r['status'] = 'warmup' if pair == 0 else 'rejected' if reject else 'accepted'
                if writer is None:
                    writer = csv.DictWriter(f, fieldnames=r.keys(), lineterminator='\n')
                    writer.writeheader()
                writer.writerow(r)
            f.flush()
            metric = 'process_to_gpu_frame' if kind == 'internal' else 'content'
            print(kind, attempt, pair, pending[0]['status'],
                  [(r['side'], r[metric], r['other_pct'], r['reason']) for r in pending], flush=True)
            if pair == 0 or not reject: pair += 1
            if pair == 11: return
        raise RuntimeError('80 attempts exhausted; do not report an incomplete series as ten pairs')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for opt in ('A', 'B', 'out'): parser.add_argument('--' + opt, type=Path, required=True)
    parser.add_argument('--modes', nargs='+', choices=('internal', 'external'), default=['internal', 'external'])
    parser.add_argument('--launcher', type=Path, required=True, help='shared harness built with --load-anchor support')
    parser.add_argument('--at', help='physical desktop X,Y on the 150%% monitor')
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=False)
    exes, manifest = {}, {}
    for side, root in [('A', args.A.resolve()), ('B', args.B.resolve())]:
        exes[side], commit, sha = identity(root)
        manifest[side] = dict(commit=commit, gallery_sha256=sha)
    launcher = args.launcher.resolve()
    if args.at: manifest['position'] = args.at
    manifest['launcher_sha256'] = hashlib.sha256(launcher.read_bytes()).hexdigest()
    (out / 'identity.json').write_text(json.dumps(manifest, indent=2))
    for kind in args.modes:
        schedule(kind, exes, launcher, out, args.at)
