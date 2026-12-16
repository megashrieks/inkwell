#pragma once
// Internal helpers for tools/launch.cpp (command formatting, duplication lifecycle, idle rates).
#include <windows.h>

#include <stdlib.h>
#include <wchar.h>

namespace launch_detail {

template<typename D> inline void dup_close(D* d) {
  if (d->staging) {
    d->staging->Release();
    d->staging = nullptr;
  }
  free(d->rows);
  d->rows = nullptr;
  d->rows_w = 0;
  if (d->dup) {
    d->dup->Release();
    d->dup = nullptr;
  }
  if (d->out) {
    d->out->Release();
    d->out = nullptr;
  }
  if (d->ctx) {
    d->ctx->Release();
    d->ctx = nullptr;
  }
  if (d->dev) {
    d->dev->Release();
    d->dev = nullptr;
  }
}

template<typename D> inline bool dup_reacquire(D* d) {
  if (d->dup) {
    d->dup->Release();
    d->dup = nullptr;
  }
  if (!d->out || !d->dev || FAILED(d->out->DuplicateOutput(d->dev, &d->dup))) {
    d->dup = nullptr;
    return false;
  }
  return true;
}

inline bool format_launch_cmd(wchar_t* out, size_t cap, const wchar_t* exe, const wchar_t* extra) {
  if (!out || cap == 0) return false;
  int cmd_len = swprintf(out, cap, L"\"%ls\" %ls", exe, extra);
  return cmd_len >= 0 && (size_t)cmd_len < cap;
}

struct IdleRates {
  double mcycles_per_s = 0.0;
  double cpu_ms_per_s = 0.0;
};

inline IdleRates compute_idle_rates(ULONG64 c0, ULONG64 c1, FILETIME k0, FILETIME u0, FILETIME k1, FILETIME u1, double i0_ms,
                                    double i1_ms) {
  auto ft = [](FILETIME f) { return (double)(((ULONG64)f.dwHighDateTime << 32) | f.dwLowDateTime) * 1e-4; };
  double secs = (i1_ms - i0_ms) * 1e-3;
  IdleRates r;
  r.mcycles_per_s = secs > 0 ? (double)(c1 - c0) / secs * 1e-6 : 0.0;
  r.cpu_ms_per_s = secs > 0 ? (ft(k1) + ft(u1) - ft(k0) - ft(u0)) / secs : 0.0;
  return r;
}

}  // namespace launch_detail
