// launch.cpp: measures any GUI exe's startup from the outside, the same way for every app.
// Built by build.bat (build\<config>\launch.exe); driven by tools\startup.ps1.
//
// usage: launch.exe <exe> [--args "a b"] [--observe ms] [--idle ms] [--show n]
//   --at X,Y: put the child and capture on that monitor (physical desktop coordinates).
//   --direct 1 --show -1: just start the child and return its exit code, without observing it.
//   --load-anchor 1: flush one counter-baseline line at child creation for startup_pairs.py.
//
// A solid backdrop window covers the work area, then the exe is launched. DXGI desktop duplication hands
// over every composed desktop frame with its present time (QPC), so screen times are exact to the frame.
// For each frame, 40 evenly spaced rows of the app's client rect are copied back and classified:
//   B backdrop only, b blank (fewer than 8 distinct colors, e.g. an unpainted white window), C content.
// Times are ms since just before CreateProcess:
//   vis      first top-level window of the pid that is visible, uncloaked and at least 200x100
//   first    first composed frame where the client rect is not the backdrop
//   content  first composed frame with content
//   settle   last composed frame that changed the sampled rows (within --observe ms)
//   idle     WaitForInputIdle signalled
//   changes  every changed frame: time, state, and how much it changed from the previous changed
//            frame (largest channel difference / changed pixels among the samples): 120.6C(1/532)
//            is rounding noise, 120.6C(255/90000) a different picture
// Then memory, modules and idle CPU over --idle ms, then WM_CLOSE (TerminateProcess after 3 s).
// Output: one line of tab separated key=value pairs on stdout.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _CRT_SECURE_NO_WARNINGS
#define _CRT_SECURE_NO_WARNINGS
#endif
#include <windows.h>
#include <timeapi.h>
#include <dwmapi.h>
#include <psapi.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "launch_internal.h"

static const COLORREF kBackdrop = RGB(17, 34, 51);
static const DWORD kBackdropPx = 0x112233;  // the same color as a BGRA pixel without alpha
static const int kRows = 40;

static LARGE_INTEGER g_freq, g_t0;
static double qpc_ms(LONGLONG t) { return (double)(t - g_t0.QuadPart) * 1000.0 / (double)g_freq.QuadPart; }
static double now_ms() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return qpc_ms(t.QuadPart);
}

static char g_out[65536];
static size_t g_len = 0;
static void put(const char* fmt, ...) {
  va_list a;
  va_start(a, fmt);
  int n = vsnprintf(g_out + g_len, sizeof g_out - g_len, fmt, a);
  va_end(a);
  if (n > 0) g_len += (size_t)n < sizeof g_out - g_len ? (size_t)n : sizeof g_out - g_len - 1;
}

struct Find {
  DWORD pid;
  HWND best;
  LONG area;
};
static BOOL CALLBACK find_window(HWND h, LPARAM lp) {
  Find* f = (Find*)lp;
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  if (pid != f->pid || !IsWindowVisible(h)) return TRUE;
  DWORD cloaked = 0;
  if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return TRUE;
  RECT r;
  if (!GetWindowRect(h, &r)) return TRUE;
  LONG w = r.right - r.left, ht = r.bottom - r.top;
  if (w < 200 || ht < 100) return TRUE;
  if (w * ht > f->area) {
    f->area = w * ht;
    f->best = h;
  }
  return TRUE;
}
static HWND find_app(DWORD pid) {
  Find f = {pid, nullptr, 0};
  EnumWindows(find_window, (LPARAM)&f);
  return f.best;
}

static LRESULT CALLBACK backdrop_proc(HWND h, UINT m, WPARAM w, LPARAM l) {
  if (m == WM_ERASEBKGND) {
    RECT r;
    GetClientRect(h, &r);
    HBRUSH b = CreateSolidBrush(kBackdrop);
    FillRect((HDC)w, &r, b);
    DeleteObject(b);
    return 1;
  }
  return DefWindowProcW(h, m, w, l);
}

static void pump() {
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
}

struct Dup {
  ID3D11Device* dev = nullptr;
  ID3D11DeviceContext* ctx = nullptr;
  IDXGIOutput1* out = nullptr;
  IDXGIOutputDuplication* dup = nullptr;
  ID3D11Texture2D* staging = nullptr;
  RECT desk = {};  // the duplicated output in desktop coordinates
  int staging_w = 0;
  DWORD* rows = nullptr;  // the sampled rows of the last changed frame, kRows x rows_w
  int rows_w = 0;
};

static void dup_close(Dup* d) { launch_detail::dup_close(d); }

// Duplication must run on the adapter that scans out the monitor (the iGPU on hybrid laptops).
static bool dup_open(Dup* d, POINT pt) {
  IDXGIFactory1* f = nullptr;
  if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f))) return false;
  IDXGIAdapter1* ad = nullptr;
  for (UINT a = 0; !d->dev && f->EnumAdapters1(a, &ad) != DXGI_ERROR_NOT_FOUND; a++) {
    IDXGIOutput* o = nullptr;
    for (UINT i = 0; !d->dev && ad->EnumOutputs(i, &o) != DXGI_ERROR_NOT_FOUND; i++) {
      DXGI_OUTPUT_DESC od;
      o->GetDesc(&od);
      if (PtInRect(&od.DesktopCoordinates, pt) && SUCCEEDED(o->QueryInterface(__uuidof(IDXGIOutput1), (void**)&d->out))) {
        d->desk = od.DesktopCoordinates;
        if (FAILED(D3D11CreateDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d->dev, nullptr,
                                     &d->ctx))) {
          d->out->Release();
          d->out = nullptr;
        }
      }
      o->Release();
    }
    ad->Release();
  }
  f->Release();
  if (!launch_detail::dup_reacquire(d)) {
    dup_close(d);
    return false;
  }
  return true;
}

static bool dup_staging(Dup* d, int w) {
  if (d->staging && d->staging_w >= w) return true;
  if (d->staging) d->staging->Release();
  d->staging = nullptr;
  D3D11_TEXTURE2D_DESC td = {};
  td.Width = (UINT)w;
  td.Height = kRows;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_STAGING;
  td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  if (FAILED(d->dev->CreateTexture2D(&td, nullptr, &d->staging))) return false;
  d->staging_w = w;
  return true;
}

// r is in output coordinates. Returns B / b / C, or '?' when nothing could be sampled. On a change
// (new hash), *max_diff and *diff_px compare the samples with the previous changed frame's.
static char sample(Dup* d, ID3D11Texture2D* frame, RECT r, unsigned long long* hash, int* max_diff, int* diff_px) {
  int w = r.right - r.left, h = r.bottom - r.top;
  if (w <= 0 || h <= 0 || !dup_staging(d, w)) return '?';
  for (int i = 0; i < kRows; i++) {
    UINT y = (UINT)(r.top + (int)((i + 0.5) * h / kRows));
    D3D11_BOX b = {(UINT)r.left, y, 0, (UINT)r.right, y + 1, 1};
    d->ctx->CopySubresourceRegion(d->staging, 0, 0, (UINT)i, 0, frame, 0, &b);
  }
  D3D11_MAPPED_SUBRESOURCE m;
  if (FAILED(d->ctx->Map(d->staging, 0, D3D11_MAP_READ, 0, &m))) return '?';
  unsigned long long hsh = 1469598103934665603ull;
  DWORD seen[16];
  int distinct = 0;
  long long backdrop = 0, samples = 0;
  for (int i = 0; i < kRows; i++) {
    const DWORD* row = (const DWORD*)((const char*)m.pData + (size_t)i * m.RowPitch);
    for (int x = 0; x < w; x++) {
      DWORD v = row[x] & 0xFFFFFF;
      hsh = (hsh ^ v) * 1099511628211ull;
      samples++;
      backdrop += v == kBackdropPx;
      if (distinct < 16) {
        bool found = false;
        for (int k = 0; k < distinct; k++) found |= seen[k] == v;
        if (!found) seen[distinct++] = v;
      }
    }
  }
  // Difference to the previous changed frame (same width only: a resize is a different picture).
  *max_diff = -1;
  *diff_px = 0;
  if (hsh != *hash) {
    bool comparable = d->rows && d->rows_w == w;
    if (!d->rows || d->rows_w < w) {
      free(d->rows);
      d->rows = (DWORD*)malloc((size_t)w * kRows * sizeof(DWORD));
      if (!d->rows) d->rows_w = 0;
    }
    if (d->rows) {
      int worst = 0, n = 0;
      for (int i = 0; i < kRows; i++) {
        const DWORD* row = (const DWORD*)((const char*)m.pData + (size_t)i * m.RowPitch);
        DWORD* keep = d->rows + (size_t)i * w;
        for (int x = 0; x < w; x++) {
          DWORD v = row[x] & 0xFFFFFF;
          if (comparable && keep[x] != v) {
            n++;
            for (int s = 0; s < 24; s += 8) {
              int c = abs((int)((v >> s) & 255) - (int)((keep[x] >> s) & 255));
              if (c > worst) worst = c;
            }
          }
          keep[x] = v;
        }
      }
      d->rows_w = w;
      if (comparable) {
        *max_diff = worst;
        *diff_px = n;
      }
    }
  }
  d->ctx->Unmap(d->staging, 0);
  *hash = hsh;
  if (backdrop * 50 >= samples * 49) return 'B';
  return distinct >= 8 ? 'C' : 'b';
}

static unsigned long long file_ticks(FILETIME t) { return ((unsigned long long)t.dwHighDateTime << 32) | t.dwLowDateTime; }

static bool start_measured_child(const wchar_t* exe, wchar_t* cmd, STARTUPINFOW& si, PROCESS_INFORMATION& pi, bool load_anchor,
                                 double* created) {
  FILETIME idle = {}, kernel = {}, user = {}, ct, et, lk = {}, lu = {};
  LARGE_INTEGER hz, mark, system_mark, launcher_mark;
  if (load_anchor) {
    QueryPerformanceFrequency(&hz);
    // The system interval must start before either owned process interval.
    QueryPerformanceCounter(&system_mark);
    if (!GetSystemTimes(&idle, &kernel, &user)) return false;
    QueryPerformanceCounter(&launcher_mark);
    if (!GetProcessTimes(GetCurrentProcess(), &ct, &et, &lk, &lu)) return false;
  }
  if (load_anchor || created) QueryPerformanceCounter(&mark);
  if (created) g_t0 = mark;
  if (!CreateProcessW(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
  if (created) *created = now_ms();
  if (load_anchor) {
    // Both endpoints use system-wide kernel+user (kernel includes idle), in 100 ns ticks.
    // The launcher already spent CPU preparing capture. Only the child's baseline is zero.
    printf("child=%lu\tsystem_s=%.9f\tlauncher_s=%.9f\tanchor_s=%.9f\ttotal_ticks=%llu\tidle_ticks=%llu\tlauncher_ticks=%llu\n",
           pi.dwProcessId, (double)system_mark.QuadPart / (double)hz.QuadPart,
           (double)launcher_mark.QuadPart / (double)hz.QuadPart, (double)mark.QuadPart / (double)hz.QuadPart,
           file_ticks(kernel) + file_ticks(user), file_ticks(idle), file_ticks(lk) + file_ticks(lu));
    fflush(stdout);
  }
  return true;
}

int wmain(int argc, wchar_t** argv) {
  if (argc < 2) {
    fprintf(
        stderr,
        "usage: launch.exe <exe> [--args \"...\"] [--observe ms] [--idle ms] [--show n] [--at X,Y] [--direct 1] [--load-anchor 1]\n");
    return 2;
  }
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  const wchar_t* exe = argv[1];
  const wchar_t* extra = L"";
  int observe = 1500, idle_ms = 2000, show = SW_SHOWNORMAL;
  POINT at = {};
  bool placed = false, direct = false, load_anchor = false;
  for (int i = 2; i + 1 < argc; i++) {
    if (!wcscmp(argv[i], L"--args")) extra = argv[++i];
    else if (!wcscmp(argv[i], L"--observe")) observe = _wtoi(argv[++i]);
    else if (!wcscmp(argv[i], L"--idle")) idle_ms = _wtoi(argv[++i]);
    else if (!wcscmp(argv[i], L"--show")) show = _wtoi(argv[++i]);
    else if (!wcscmp(argv[i], L"--at")) {
      wchar_t trailing;
      if (swscanf(argv[++i], L"%ld,%ld%c", &at.x, &at.y, &trailing) != 2) return 2;
      placed = true;
    } else if (!wcscmp(argv[i], L"--direct")) direct = _wtoi(argv[++i]) != 0;
    else if (!wcscmp(argv[i], L"--load-anchor")) load_anchor = _wtoi(argv[++i]) != 0;
  }
  RECT work;
  if (placed) {
    MONITORINFO mi = {};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromPoint(at, MONITOR_DEFAULTTONULL), &mi)) {
      fprintf(stderr, "no monitor at %ld,%ld\n", at.x, at.y);
      return 2;
    }
    work = mi.rcWork;
  } else {
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
  }
  wchar_t cmd[4096];
  if (!launch_detail::format_launch_cmd(cmd, sizeof cmd / sizeof cmd[0], exe, extra)) {
    fprintf(stderr, "command line too long\n");
    return 2;
  }
  STARTUPINFOW si = {};
  si.cb = sizeof si;
  if (show >= 0) {
    si.dwFlags = STARTF_USESHOWWINDOW;  // what Explorer passes
    si.wShowWindow = (WORD)show;
  }
  if (placed) {
    si.dwFlags |= STARTF_USEPOSITION;
    si.dwX = (DWORD)at.x;
    si.dwY = (DWORD)at.y;
  }
  PROCESS_INFORMATION pi = {};
  if (direct) {
    if (!start_measured_child(exe, cmd, si, pi, load_anchor, nullptr)) return 2;
    CloseHandle(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 2;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    return (int)code;
  }
  timeBeginPeriod(1);
  QueryPerformanceFrequency(&g_freq);

  // Backdrop over the selected work area, painted and composed before the launch.
  WNDCLASSW wc = {};
  wc.lpfnWndProc = backdrop_proc;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"iw_launch_backdrop";
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  RegisterClassW(&wc);
  HWND backdrop = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, L"backdrop", WS_POPUP, work.left, work.top,
                                  work.right - work.left, work.bottom - work.top, nullptr, nullptr, wc.hInstance, nullptr);
  if (!backdrop) {
    timeEndPeriod(1);
    return 1;
  }
  BOOL off = TRUE;
  DwmSetWindowAttribute(backdrop, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof off);
  ShowWindow(backdrop, SW_SHOW);
  SetForegroundWindow(backdrop);
  UpdateWindow(backdrop);

  Dup dup;
  POINT center = {(work.left + work.right) / 2, (work.top + work.bottom) / 2};
  if (!dup_open(&dup, center)) {
    fprintf(stderr, "desktop duplication unavailable\n");
    DestroyWindow(backdrop);
    timeEndPeriod(1);
    return 1;
  }
  // Drain until the backdrop is on screen and nothing else changes.
  for (int quiet = 0, i = 0; quiet < 3 && i < 200; i++) {
    pump();
    DXGI_OUTDUPL_FRAME_INFO fi;
    IDXGIResource* res = nullptr;
    HRESULT hr = dup.dup->AcquireNextFrame(20, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
      quiet++;
      continue;
    }
    if (FAILED(hr)) break;
    quiet = 0;
    res->Release();
    dup.dup->ReleaseFrame();
  }

  double t_created = 0;
  if (!start_measured_child(exe, cmd, si, pi, load_anchor, &t_created)) {
    fprintf(stderr, "CreateProcess failed: %lu\n", GetLastError());
    dup_close(&dup);
    DestroyWindow(backdrop);
    timeEndPeriod(1);
    return 1;
  }

  double t_vis = -1, t_first = -1, t_content = -1, t_settle = -1, t_idle = -1, sample_total = 0;
  int frames = 0, samples = 0, nchanges = 0, lost = 0;
  unsigned long long last_hash = 0;
  HWND app = nullptr;
  char changes[2048] = {};
  size_t clen = 0;
  bool exited = false;
  for (;;) {
    if (now_ms() > observe) break;
    pump();
    if (WaitForSingleObject(pi.hProcess, 0) == WAIT_OBJECT_0) {
      exited = true;
      break;
    }
    if (t_idle < 0 && WaitForInputIdle(pi.hProcess, 0) == 0) t_idle = now_ms();
    if (!app && (app = find_app(pi.dwProcessId)) != nullptr) t_vis = now_ms();
    DXGI_OUTDUPL_FRAME_INFO fi;
    IDXGIResource* res = nullptr;
    HRESULT hr = dup.dup->AcquireNextFrame(1, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) continue;
    if (hr == DXGI_ERROR_ACCESS_LOST) {
      lost++;
      if (!launch_detail::dup_reacquire(&dup)) break;
      continue;
    }
    if (FAILED(hr)) break;
    if (fi.LastPresentTime.QuadPart) {  // 0 = only the mouse pointer moved
      frames++;
      if (!app && (app = find_app(pi.dwProcessId)) != nullptr) t_vis = now_ms();
      RECT rc;
      POINT o = {0, 0};
      ID3D11Texture2D* tex = nullptr;
      if (app && IsWindow(app) && GetClientRect(app, &rc) && ClientToScreen(app, &o) &&
          SUCCEEDED(res->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex))) {
        LONG dw = dup.desk.right - dup.desk.left, dh = dup.desk.bottom - dup.desk.top;
        RECT r = {o.x - dup.desk.left, o.y - dup.desk.top, o.x + rc.right - dup.desk.left, o.y + rc.bottom - dup.desk.top};
        r.left = r.left < 0 ? 0 : r.left;
        r.top = r.top < 0 ? 0 : r.top;
        r.right = r.right > dw ? dw : r.right;
        r.bottom = r.bottom > dh ? dh : r.bottom;
        double s0 = now_ms();
        unsigned long long hsh = last_hash;
        int max_diff = -1, diff_px = 0;
        char st = sample(&dup, tex, r, &hsh, &max_diff, &diff_px);
        sample_total += now_ms() - s0;
        samples++;
        tex->Release();
        double ft = qpc_ms(fi.LastPresentTime.QuadPart);
        if (st != '?' && hsh != last_hash) {
          last_hash = hsh;
          if (nchanges++ < 40 && clen < sizeof changes - 48) {
            int k = snprintf(changes + clen, sizeof changes - clen, "%s%.1f%c", clen ? "," : "", ft, st);
            if (k > 0) clen += (size_t)k < sizeof changes - clen ? (size_t)k : sizeof changes - clen - 1;
            if (max_diff >= 0 && clen < sizeof changes - 1) {
              k = snprintf(changes + clen, sizeof changes - clen, "(%d/%d)", max_diff, diff_px);
              if (k > 0) clen += (size_t)k < sizeof changes - clen ? (size_t)k : sizeof changes - clen - 1;
            }
          }
          if (st != 'B' && t_first < 0) t_first = ft;
          if (st == 'C' && t_content < 0) t_content = ft;
          t_settle = ft;
        }
      }
    }
    res->Release();
    dup.dup->ReleaseFrame();
  }

  RECT rc = {};
  if (app) GetClientRect(app, &rc);
  put("exe=%ls\tcreated=%.2f\tvis=%.2f\tfirst=%.2f\tcontent=%.2f\tsettle=%.2f\tidle=%.2f", exe, t_created, t_vis, t_first,
      t_content, t_settle, t_idle);
  put("\tframes=%d\tsample_ms=%.3f\tlost=%d\tclient=%ldx%ld\tchanges=%s", frames, samples ? sample_total / samples : 0.0, lost,
      rc.right, rc.bottom, changes);
  if (exited) put("\texited=1");

  if (!exited) {
    PROCESS_MEMORY_COUNTERS_EX2 pmc = {};
    pmc.cb = sizeof pmc;
    if (GetProcessMemoryInfo(pi.hProcess, (PROCESS_MEMORY_COUNTERS*)&pmc, sizeof pmc))
      put("\tprivate_ws_mb=%.2f\tprivate_mb=%.2f\tws_mb=%.2f", (double)pmc.PrivateWorkingSetSize / 1048576.0,
          (double)pmc.PrivateUsage / 1048576.0, (double)pmc.WorkingSetSize / 1048576.0);
    int threads = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te = {};
    te.dwSize = sizeof te;
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
      do threads += te.th32OwnerProcessID == pi.dwProcessId;
      while (Thread32Next(snap, &te));
    }
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    DWORD handles = 0;
    GetProcessHandleCount(pi.hProcess, &handles);
    put("\tthreads=%d\thandles=%lu\tgdi=%lu\tuser=%lu", threads, handles, GetGuiResources(pi.hProcess, GR_GDIOBJECTS),
        GetGuiResources(pi.hProcess, GR_USEROBJECTS));

    HMODULE mods[1024];
    DWORD need = 0;
    put("\tmodules=");
    if (EnumProcessModulesEx(pi.hProcess, mods, sizeof mods, &need, LIST_MODULES_ALL)) {
      DWORD n = need / sizeof(HMODULE);
      for (DWORD i = 0; i < n && i < 1024; i++) {
        wchar_t name[MAX_PATH];
        if (GetModuleBaseNameW(pi.hProcess, mods[i], name, MAX_PATH)) put("%s%ls", i ? "," : "", name);
      }
    }

    // Idle: nothing changes on screen and there is no input, so every cycle here is background work.
    launch_detail::IdleRates rates = {};
    if (idle_ms > 0) {
      ULONG64 c0 = 0, c1 = 0;
      FILETIME ct, et, k0, u0, k1, u1;
      QueryProcessCycleTime(pi.hProcess, &c0);
      GetProcessTimes(pi.hProcess, &ct, &et, &k0, &u0);
      double i0 = now_ms();
      while (now_ms() - i0 < idle_ms) {
        pump();
        Sleep(10);
      }
      double i1 = now_ms();
      QueryProcessCycleTime(pi.hProcess, &c1);
      GetProcessTimes(pi.hProcess, &ct, &et, &k1, &u1);
      rates = launch_detail::compute_idle_rates(c0, c1, k0, u0, k1, u1, i0, i1);
    }
    put("\tidle_mcycles_per_s=%.3f\tidle_cpu_ms_per_s=%.3f", rates.mcycles_per_s, rates.cpu_ms_per_s);

    if (app && IsWindow(app)) PostMessageW(app, WM_CLOSE, 0, 0);
    double w0 = now_ms();
    while (WaitForSingleObject(pi.hProcess, 10) == WAIT_TIMEOUT) {
      pump();
      if (now_ms() - w0 > 3000) {
        TerminateProcess(pi.hProcess, 1);
        put("\tterminated=1");
        break;
      }
    }
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  dup_close(&dup);
  DestroyWindow(backdrop);
  pump();
  timeEndPeriod(1);
  put("\n");
  fwrite(g_out, 1, g_len, stdout);
  return 0;
}
