import ctypes as c, pathlib, time, subprocess as sp, collections, json, psutil
from ctypes import wintypes as w
base = pathlib.Path(__file__).resolve().parent
k = c.WinDLL('kernel32', use_last_error=True)
u = c.WinDLL('user32')
u.GetForegroundWindow.restype = w.HWND
u.GetWindowThreadProcessId.argtypes = [w.HWND,c.POINTER(w.DWORD)]
ps = c.WinDLL('psapi')
nt = c.WinDLL('ntdll')
k.QueryProcessCycleTime.argtypes = k.QueryThreadCycleTime.argtypes = [w.HANDLE,c.POINTER(c.c_ulonglong)]
k.OpenThread.argtypes = [w.DWORD, w.BOOL, w.DWORD]
k.OpenThread.restype = w.HANDLE
k.CloseHandle.argtypes = [w.HANDLE]
ps.GetMappedFileNameW.argtypes=[w.HANDLE,c.c_void_p,w.LPWSTR,w.DWORD]
nt.NtQueryInformationThread.argtypes=[w.HANDLE,c.c_int,c.c_void_p,w.ULONG,c.c_void_p]
def cycles(func, h):
    v=c.c_ulonglong()
    if not func(h,c.byref(v)): raise c.WinError(c.get_last_error())
    return v.value
def gate():
    while psutil.cpu_percent(interval=1)>=30 or any(p.info['name'] in ('gallery.exe','spike.exe','launch.exe') for p in psutil.process_iter(['name'])): pass
    assert psutil.sensors_battery().power_plugged
def run(exe, label, args):
    gate()
    with sp.Popen([exe,*args], cwd=exe.parent) as p:
        h=int(p._handle); sr=psutil.Process(p.pid)
        handles={}
        try:
            time.sleep(8)
            hwnd = u.GetForegroundWindow()
            owner=w.DWORD()
            ui=u.GetWindowThreadProcessId(hwnd,c.byref(owner))
            if owner.value!=p.pid: ui=0
            for t in sr.threads():
                ht=k.OpenThread(0x40,False,t.id)
                if not ht: continue
                address=c.c_void_p()
                mod=c.create_unicode_buffer(1024)
                nt.NtQueryInformationThread(ht,9,c.byref(address),c.sizeof(address),None)
                ps.GetMappedFileNameW(h,address,mod,len(mod))
                handles[t.id]=(ht,('UI:' if t.id == ui else 'worker:')+pathlib.PureWindowsPath(mod.value).name)
            def snapshot():
                v={i:cycles(k.QueryThreadCycleTime,ht) for i,(ht,m) in handles.items()}
                return cycles(k.QueryProcessCycleTime,h),v
            result=[]
            for _ in range(15):
                a,x=snapshot();time.sleep(2);b,y=snapshot()
                delta=collections.Counter()
                for i in x:
                    if y[i]!=x[i]: delta[handles[i][1]]+=y[i]-x[i]
                result.append([b-a,dict(delta)])
            assert p.poll() is None
            print(label,args,result,flush=True)
            return result
        finally:
            for ht,m in handles.values():k.CloseHandle(ht)
            p.terminate();p.wait(30)
res={}
for label,root in [('fix',base.parent/'release'),('main',base/'c6b8db9'/'build'/'release')]:
    res[label]=run(root/'gallery.exe',label,[])
    if any(v for v,d in res[label]):
        res[label+'-single']=run(root/'gallery.exe',label,['--no-driver-threads'])
(base/'idle-workers-8s-38s.json').write_text(json.dumps(res))
