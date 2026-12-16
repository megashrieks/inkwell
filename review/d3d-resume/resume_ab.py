import argparse
import ctypes as c
import csv
import json
import pathlib
import subprocess as sp
import time
from ctypes import wintypes as w
import psutil

parser = argparse.ArgumentParser()
parser.add_argument('--idle-only', action='store_true')
parser.add_argument('--settle', type=int, default=8, help='seconds between first foreground window and idle sample')
args = parser.parse_args()
assert args.settle >= 0

out = pathlib.Path(__file__).resolve().parent / 'resume-c6b8db9-fd7286d-10'
out.mkdir(exist_ok=True)
base = out.parent
sides = {'fix': base.parent / 'release', 'main': base / 'c6b8db9' / 'build' / 'release'}
for side, revision in [('fix', 'fd7286d'), ('main', 'c6b8db9')]:
    assert sp.check_output(['git', 'rev-parse', '--short', 'HEAD'], cwd=sides[side]).decode().strip() == revision
def gate():
    for _ in range(7200):
        cpu = psutil.cpu_percent(interval=1)
        if cpu < 30 and not any(p.info['name'] in ('gallery.exe', 'spike.exe', 'launch.exe') for p in psutil.process_iter(['name'])):
            assert psutil.sensors_battery().power_plugged
            return cpu
    raise RuntimeError('machine never became quiet')

def bench(i, side, app):
    target = out / f'{i}-{side}-{app}.json'
    meta = target.with_suffix('.cpu')
    cpu = gate()
    exe = sides[side] / (app + '.exe')
    target.unlink(missing_ok=True)  # a failed process must not supply a previous attempt's JSON
    code = sp.run([exe, '--bench', target], cwd=exe.parent, timeout=240, stdout=sp.DEVNULL).returncode
    j = json.loads(target.read_bytes())
    if code and not (app == 'gallery' and code == 1 and (not j['idle'] or j['idle_after']['quiet_frames'])):
        raise RuntimeError(f'{exe} exited {code}')
    assert j['window']['width'] == 1920 and j['window']['height'] == (1230 if app == 'gallery' else 1200) and j['window']['scale'] == 1.5
    assert 'Iris' in j['backend' if app == 'gallery' else 'gpu']['device']
    meta.write_text(str(cpu))
    print(i, side, app, cpu, j['gpu_first_frame']['total_ms'] if app == 'gallery' else j['rects_full']['gpu_ms']['median'], flush=True)
    return {'cpu': cpu, 'report': j}

for app in (() if args.idle_only else ('gallery','spike')):
    for i in range(11):
        pair = out / f'{i}-{app}-pair.json'
        if pair.exists():
            saved = json.loads(pair.read_bytes())
            if all('report' in saved.get(s, {}) and 'cpu' in saved[s] for s in sides):
                continue
        order = ('main', 'fix') if i % 2 == 0 else ('fix', 'main')
        samples = {side: bench(i, side, app) for side in order}
        pending = pair.with_suffix('.pending')
        pending.write_text(json.dumps(samples), encoding='utf-8')
        pending.replace(pair)  # publish both validated sides or neither, including after a restart

k = c.WinDLL('kernel32', use_last_error=True)
k.QueryProcessCycleTime.argtypes = [w.HANDLE, c.POINTER(c.c_ulonglong)]
def cycles(p):
    value = c.c_ulonglong()
    if not k.QueryProcessCycleTime(int(p._handle), c.byref(value)):
        raise c.WinError(c.get_last_error())
    return value.value

u = c.WinDLL('user32', use_last_error=True)
u.GetForegroundWindow.restype = w.HWND
u.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
u.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
exe = sides['fix']/'gallery.exe'
prefix = f'idle-{args.settle}s' if args.idle_only else 'idle'
with (out / (prefix + '.csv')).open('w',newline='') as f:
    writer = csv.writer(f)
    writer.writerow(['round','side','cpu','seconds','cycles','possible_frames','startup_frames','last_frame_s'])
    for i in range(3):
        cpu = gate()
        trace = out / f'{prefix}-{i}.json'
        launched = time.perf_counter()
        with sp.Popen([exe,'--trace',trace,'--trace-frames','1000000'],cwd=exe.parent) as p:
            try:
                # The interactive gallery starts tracing before showing its window. Its trace
                # origin lies between launch and observing that window in the foreground.
                while True:
                    hwnd = u.GetForegroundWindow()
                    pid = w.DWORD()
                    u.GetWindowThreadProcessId(hwnd,c.byref(pid))
                    if pid.value == p.pid: break
                    if time.perf_counter()-launched > 20 or p.poll() is not None:
                        raise RuntimeError('gallery did not become the foreground window')
                    time.sleep(.025)
                visible = time.perf_counter()
                time.sleep(args.settle)
                start = time.perf_counter()
                a = cycles(p)
                time.sleep(10)
                b = cycles(p)
                end = time.perf_counter()
                assert p.poll() is None and u.PostMessageW(hwnd,0x10,0,0)
                assert p.wait(30) == 0
                events = json.loads(trace.read_bytes())['traceEvents']
                frames = [e['ts']*1e-6 for e in events if e['ph']=='B' and e['name']=='frame']
                assert frames and len(frames) < 1000000
                possible = sum(start-visible <= t <= end-launched for t in frames)
                row = [i,'fix',cpu,end-start,b-a,possible,len(frames),max(frames)]
                writer.writerow(row)
                print('idle', *row, flush=True)
                f.flush()
            finally:
                if p.poll() is None:
                    p.terminate()
                    p.wait(30)
