r"""Windows x64, Python 3.11+ and psutil: measure only a fresh local release gallery.

From its worktree, with a known fresh release build and no concurrent jobs:
  python tools\gallery_idle.py gate --settle 20 --private-quiet --out build\idle20
  python tools\gallery_idle.py diagnose --settle 20 --private-quiet --out build\threads20
Repeat gate with --settle 8 and a new output directory. Gate runs three fresh
ten-second intervals. Gate exits 0 for pass, 1 for fail, 2 for invalid.
Diagnose runs one instrumented interval, not a gate.
The debugger receives lifetime notifications for this child only. A thread's
start module is a lead, not proof of what ran, especially for pool callbacks.
"""

import argparse
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import time
import uuid

import psutil


def api(lib, name, result, *args):
    func = getattr(lib, name)
    func.argtypes, func.restype = args, result
    return func


k = c.WinDLL("kernel32", use_last_error=True)
u = c.WinDLL("user32", use_last_error=True)
H, D, P = w.HANDLE, w.DWORD, c.c_void_p
clock = time.perf_counter
qpc = api(k, "QueryProcessCycleTime", w.BOOL, H, c.POINTER(c.c_ulonglong))
qtc = api(k, "QueryThreadCycleTime", w.BOOL, H, c.POINTER(c.c_ulonglong))
open_thread = api(k, "OpenThread", H, D, w.BOOL, D)
thread_owner = api(k, "GetProcessIdOfThread", D, H)
close = api(k, "CloseHandle", w.BOOL, H)
mapped = api(c.WinDLL("psapi"), "GetMappedFileNameW", D, H, P, w.LPWSTR, D)
thread_info = api(c.WinDLL("ntdll"), "NtQueryInformationThread", w.LONG, H, D, P, D, P)
foreground = api(u, "GetForegroundWindow", H)
window_owner = api(u, "GetWindowThreadProcessId", D, H, c.POINTER(D))
post = api(u, "PostMessageW", w.BOOL, H, w.UINT, w.WPARAM, w.LPARAM)
mutex = api(k, "CreateMutexW", H, P, w.BOOL, w.LPCWSTR)
wait = api(k, "WaitForSingleObject", D, H, D)
release = api(k, "ReleaseMutex", w.BOOL, H)
power_status = api(k, "GetSystemPowerStatus", w.BOOL, P)


def checked(value):
    if not value:
        raise c.WinError(c.get_last_error())
    return value


def cycles(func, handle):
    count = c.c_ulonglong()
    checked(func(handle, c.byref(count)))
    return count.value


class CreateProcess(c.Structure):
    _fields_ = [("file", H), ("process", H), ("thread", H), ("base", P),
                ("offset", D), ("size", D), ("tls", P), ("entry", P)]


class CreateThread(c.Structure):
    _fields_ = [("thread", H), ("tls", P), ("entry", P)]


class Payload(c.Union):
    _fields_ = [("process", CreateProcess), ("thread", CreateThread), ("file", H),
                ("exception_code", D), ("storage", c.c_byte * 160)]


class Event(c.Structure):
    _fields_ = [("kind", D), ("pid", D), ("tid", D), ("data", Payload)]


debug_wait = api(k, "WaitForDebugEvent", w.BOOL, c.POINTER(Event), D)
resume = api(k, "ContinueDebugEvent", w.BOOL, D, D, D)
detach = api(k, "DebugActiveProcessStop", w.BOOL, D)


class Child:
    def __init__(self, process, debug):
        self.proc, self.debug = process, debug
        self.threads = []
        self.live = {}
        self.initial_break = True
        self.exited = False

    def birth(self, tid, entry):
        if tid in self.live or len(self.threads) >= 4096:
            raise RuntimeError("unexpected thread lifetime or lifetime limit exceeded")
        # Open while the create event holds the child stopped. Retain the query
        # handle across exit; never reopen a sampled (possibly recycled) TID.
        h = checked(open_thread(0x40, False, tid))  # THREAD_QUERY_INFORMATION
        if thread_owner(h) != self.proc.pid:
            close(h)
            raise RuntimeError("thread does not belong to the launched gallery")
        record = dict(tid=tid, handle=h, born=clock(), exited=None)
        self.live[tid] = record
        self.threads.append(record)
        addr = P()
        if thread_info(h, 9, c.byref(addr), c.sizeof(addr), None) == 0 and addr.value:
            entry = addr.value
        path = c.create_unicode_buffer(32768)
        n = mapped(self.proc._handle, entry, path, len(path)) if entry else 0
        record["start_module"] = Path(path.value).name if 0 < n < len(path) else None
        record["entry"] = hex(entry or 0)

    def pump(self, ms):
        if not self.debug or self.exited:
            time.sleep(ms / 1000)
            return
        ev = Event()
        if not debug_wait(c.byref(ev), ms):
            if c.get_last_error() in (121, 1460):  # ERROR_SEM_TIMEOUT / ERROR_TIMEOUT
                return
            raise c.WinError(c.get_last_error())
        status = 0x00010002  # DBG_CONTINUE
        try:
            if ev.pid != self.proc.pid:
                raise RuntimeError("unexpected debug event outside launched process")
            if ev.kind == 3:  # CREATE_PROCESS_DEBUG_EVENT
                info = ev.data.process
                if info.file:
                    close(info.file)
                self.birth(ev.tid, info.entry)
            elif ev.kind == 2:
                self.birth(ev.tid, ev.data.thread.entry)
            elif ev.kind == 4:
                self.live.pop(ev.tid)["exited"] = clock()
            elif ev.kind == 5:
                self.exited = True
            elif ev.kind == 6 and ev.data.file:  # LOAD_DLL_DEBUG_EVENT
                close(ev.data.file)
            elif ev.kind == 1:
                if self.initial_break and ev.data.exception_code == 0x80000003:
                    self.initial_break = False
                else:
                    status = 0x80010001  # DBG_EXCEPTION_NOT_HANDLED
        finally:
            checked(resume(ev.pid, ev.tid, status))

    def snapshot(self):
        h = self.proc._handle
        return (clock(), cycles(qpc, h), [cycles(qtc, t["handle"]) for t in self.threads],
                cycles(qpc, h), clock())

    def shutdown(self):
        try:
            if self.proc.poll() is None:
                self.proc.kill()
            if self.debug and not self.exited:
                detach(self.proc.pid)
            self.proc.wait(timeout=5)
        finally:
            for t in self.threads:
                close(t["handle"])


def reconcile(start, end):
    a, b = start[2], end[2]
    deltas = [v - (a[i] if i < len(a) else 0) for i, v in enumerate(b)]
    return deltas, [end[1] - start[3] - sum(deltas), end[3] - start[1] - sum(deltas)]


def check_quiet():
    # Aggregate CPU only. Do not enumerate processes or sample other sessions.
    power = (c.c_byte * 12)()
    checked(power_status(power))
    cpu = psutil.cpu_percent(interval=1)
    if power[0] != 1 or cpu >= 30:
        raise RuntimeError(f"requires positive AC and aggregate CPU <30%; AC={power[0]}, CPU={cpu}")
    return cpu


def owned_foreground(pid):
    hwnd, owner = foreground(), D()
    if hwnd and window_owner(hwnd, c.byref(owner)) and owner.value == pid:
        return hwnd
    return None


def sample(exe, trace, settle, debug, result):
    result["gate_cpu_pct"] = check_quiet()
    # The gallery receives narrow argv. Keep its argument ASCII even when the
    # executable directory or the requested artifact directory is not.
    local = exe.parent / f"idle-trace-{uuid.uuid4().hex}.json"
    local.touch(exist_ok=False)
    try:
        collect(exe, local, settle, debug, result)
    finally:
        if local.stat().st_size:
            try:
                shutil.move(local, trace)
            except (Exception, KeyboardInterrupt) as e:
                raise RuntimeError(f"could not move trace: {e}; recovery path: {local.absolute()}") from e
        else:
            local.unlink()


def collect(exe, trace, settle, debug, result):
    launch = clock()
    proc = subprocess.Popen([exe, "--trace", trace.name, "--trace-frames", "1000000"],
                            cwd=exe.parent, creationflags=2 if debug else 0)  # DEBUG_ONLY_THIS_PROCESS
    child = Child(proc, debug)
    result["pid"] = proc.pid
    try:
        while not (hwnd := owned_foreground(proc.pid)):
            if clock() - launch >= 20 or proc.poll() is not None:
                raise RuntimeError("no owned foreground window")
            child.pump(25)
        visible = clock()
        owner = D()
        result["window_tid"] = window_owner(hwnd, c.byref(owner))
        if owner.value != proc.pid:
            raise RuntimeError("gallery window changed")

        def until(deadline):
            while True:
                if proc.poll() is not None or owned_foreground(proc.pid) != hwnd:
                    raise RuntimeError("gallery exited or lost foreground")
                remaining = deadline - clock()
                if remaining <= 0:
                    return
                child.pump(min(250, max(1, int(remaining * 1000))))

        until(visible + settle)
        start = child.snapshot()
        until(start[4] + 10)
        end = child.snapshot()
        result.update(seconds=end[4] - start[0], process_cycles=end[1] - start[3],
                      process_start=[start[1], start[3]], process_end=[end[1], end[3]],
                      start_bounds_s=[start[0]-launch, start[4]-launch],
                      end_bounds_s=[end[0]-launch, end[4]-launch])
        if debug:
            deltas, residual = reconcile(start, end)
            result.update(residual_bounds=residual, threads=[
                dict(lifetime=i, tid=t["tid"], start_module=t["start_module"], entry=t["entry"],
                     observed_birth_s=t["born"]-launch,
                     observed_exit_s=None if t["exited"] is None else t["exited"]-launch,
                     start_cycles=start[2][i] if i < len(start[2]) else 0,
                     end_cycles=end[2][i], cycles=deltas[i]) for i, t in enumerate(child.threads)])
        if owned_foreground(proc.pid) != hwnd:
            raise RuntimeError("gallery lost foreground before close")
        checked(post(hwnd, 0x10, 0, 0))  # WM_CLOSE flushes this child's trace
        deadline = clock() + 10
        while proc.poll() is None:
            if clock() >= deadline:
                raise RuntimeError("gallery did not exit after close")
            child.pump(25)
        if proc.returncode:
            raise RuntimeError(f"gallery exited {proc.returncode}")
        events = json.loads(trace.read_bytes())["traceEvents"]
        frames = [e["ts"] * 1e-6 for e in events if e["ph"] == "B" and e["name"] == "frame"]
        # Trace origin is between launch and observing the shown gallery. Use
        # the widest possible interval; never count a boundary frame as idle.
        result["startup_frames"] = sum(t < start[0] - visible for t in frames)
        result["possible_interval_frames"] = sum(start[0]-visible <= t <= end[4]-launch for t in frames)
        if not result["startup_frames"] or len(frames) >= 1000000:
            raise RuntimeError("missing startup positive control or exhausted trace")
    finally:
        child.shutdown()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("mode", choices=["gate", "diagnose"])
    p.add_argument("--settle", choices=[8, 20], type=int, required=True)
    p.add_argument("--out", type=Path, required=True, help="new directory for every attempt")
    p.add_argument("--private-quiet", action="store_true", required=True,
                   help="operator confirms reserved private interactive desktop, no other builds or timings")
    args = p.parse_args()
    if c.sizeof(P) != 8 or c.sizeof(Event) != 176 or platform.machine().lower() not in ("amd64", "x86_64"):
        p.error("requires x64 Windows and x64 Python")
    root = Path(__file__).resolve().parents[1]
    exe = root / "build" / "release" / "gallery.exe"
    out = args.out.resolve()
    if not out.is_relative_to((root / "build").resolve()):
        p.error("--out must be a new directory under the issue worktree's build directory")
    mutex_handle = checked(mutex(None, False, r"Local\InkwellHeavyBuild"))
    try:
        status = wait(mutex_handle, 0)
        if status not in (0, 0x80):
            raise RuntimeError("HeavyBuild unavailable; no launch")
        try:
            if status == 0x80:
                raise RuntimeError("abandoned HeavyBuild slot; recheck reservation")
            out.mkdir(parents=True, exist_ok=False)
            gate = args.mode == "gate"
            count = 3 if gate else 1
            rows = [dict(round=i+1, error="not attempted") for i in range(count)]
            if gate:
                for row in rows:
                    row["verdict"] = "invalid"
            report = dict(mode=args.mode, settle_s=args.settle, planned=count, duration_s=10, rounds=rows)
            if gate:
                report["verdict"] = "invalid"

            def save_report():
                (out / "samples.json").write_text(json.dumps(report, indent=2), encoding="utf-8")

            save_report()
            try:
                report["windows"] = platform.version()
                report["worktree_head"] = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=root, text=True).strip()
                with exe.open("rb") as f:
                    report["exe_sha256"] = hashlib.file_digest(f, "sha256").hexdigest()
            except (Exception, KeyboardInterrupt) as e:
                report["error"] = f"provenance: {str(e) or type(e).__name__}"
                save_report()
                print(report["error"], file=sys.stderr)
                return 2
            for row in rows:
                del row["error"]
                try:
                    sample(exe, out / f"trace-{row['round']}.json", args.settle, not gate, row)
                    if gate:
                        cycles, frames = row["process_cycles"], row["possible_interval_frames"]
                        if cycles < 0 or frames < 0 or row["startup_frames"] <= 0:
                            raise ValueError("invalid counters or missing startup frame control")
                        row["verdict"] = "fail" if cycles or frames else "pass"
                except BaseException as e:
                    row["error"] = str(e) or type(e).__name__
                    if not isinstance(e, (Exception, KeyboardInterrupt)):
                        raise
                finally:
                    if gate:
                        verdicts = [r["verdict"] for r in rows]
                        report["verdict"] = next(v for v in ("invalid", "fail", "pass") if v in verdicts)
                    save_report()
                if "error" in row:
                    # The reservation may no longer be valid. Do not retry or
                    # launch more children; the unattempted rows stay visible.
                    break
            if gate:
                print("gate:", report["verdict"])
                return {"pass": 0, "fail": 1, "invalid": 2}[report["verdict"]]
            return 2 if "error" in rows[0] else 0
        finally:
            checked(release(mutex_handle))
    finally:
        close(mutex_handle)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.SubprocessError) as e:
        print(f"invalid collection: {e}", file=sys.stderr)
        sys.exit(2)
