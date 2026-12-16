#pragma once
#include <dwmapi.h>

namespace iw::test {
// A service or a disconnected desktop can advertise DWM but not capture a presented window.
// Check with a known GDI client, independently of the swap chain and caption being tested.
inline bool compositor_ready() {
  BOOL enabled = FALSE;
  USEROBJECTFLAGS station{};
  if (FAILED(DwmIsCompositionEnabled(&enabled)) || !enabled ||
      !GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &station, sizeof station, nullptr) ||
      !(station.dwFlags & WSF_VISIBLE)) return false;
  HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
  if (!desktop) return false;
  wchar_t input[256], current[256];
  bool on_input = GetUserObjectInformationW(desktop, UOI_NAME, input, sizeof input, nullptr) &&
                  GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, current, sizeof current, nullptr) &&
                  !_wcsicmp(input, current);
  CloseDesktop(desktop);
  if (!on_input) return false;
  WNDCLASSW wc{};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.hbrBackground = (HBRUSH)GetStockObject(WHITE_BRUSH);
  wc.lpszClassName = L"InkwellTestCaptureProbe";
  if (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  HWND w = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"", WS_POPUP,
                           0, 0, 8, 8, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!w) return false;
  ShowWindow(w, SW_SHOWNOACTIVATE);
  UpdateWindow(w);
  HDC screen = GetDC(w);
  HDC dc = CreateCompatibleDC(screen);
  HBITMAP image = CreateCompatibleBitmap(screen, 8, 8);
  HGDIOBJ old = dc && image ? SelectObject(dc, image) : nullptr;
  bool ok = old && PatBlt(dc, 0, 0, 8, 8, BLACKNESS) && SUCCEEDED(DwmFlush()) &&
            PrintWindow(w, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT) && GetPixel(dc, 4, 4) == RGB(255, 255, 255);
  if (old) SelectObject(dc, old);
  if (image) DeleteObject(image);
  if (dc) DeleteDC(dc);
  if (screen) ReleaseDC(w, screen);
  DestroyWindow(w);
  return ok;
}
}
