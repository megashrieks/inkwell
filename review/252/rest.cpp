#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <wchar.h>

struct App { PROCESS_INFORMATION p{}; HWND h{}; };
static BOOL CALLBACK find(HWND h, LPARAM ctx) {
  auto a = (App*)ctx;
  DWORD pid; GetWindowThreadProcessId(h, &pid);
  if (pid != a->p.dwProcessId || GetWindow(h, GW_OWNER) || !IsWindowVisible(h)) return TRUE;
  wchar_t title[96]{};
  GetWindowTextW(h, title, 96);
  if (wcscmp(title, L"inkwell gallery")) return TRUE;
  a->h = h; return FALSE;
}
static bool sample(const App& a, const char* phase) {
  HMODULE list[512]; DWORD n; HANDLE p=a.p.hProcess;
  if (!K32EnumProcessModules(p,list,sizeof list,&n) || n>sizeof list) return false;
  const wchar_t* names[]={L"CoreMessaging.dll", L"CoreUIComponents.dll", L"wintypes.dll", L"CRYPTBASE.dll"};
  unsigned mask=0; bool d3d=false;
  for (DWORD i=0;i<n/sizeof *list;++i) {
    wchar_t m[MAX_PATH];
    if (!K32GetModuleBaseNameW(p,list[i],m,MAX_PATH)) return false;
    for(unsigned j=0;j<4;++j) if(!_wcsicmp(m,names[j])) mask|=1u<<j;
    if(!_wcsicmp(m,L"d3d11.dll")) d3d=true;
  }
  PROCESS_MEMORY_COUNTERS_EX2 c{}; c.cb=sizeof c;
  if(!K32GetProcessMemoryInfo(p,(PROCESS_MEMORY_COUNTERS*)&c,sizeof c)) return false;
  printf("%s,%u,%d,%llu,%llu,%llu\n",phase,mask,d3d,(unsigned long long)c.PrivateUsage,
         (unsigned long long)c.PrivateWorkingSetSize,(unsigned long long)c.WorkingSetSize);
  return true;
}
static int observe(App& a, int show, bool focus) {
  for(int i=0; i<200 && !a.h; ++i) { EnumWindows(find,(LPARAM)&a); if(!a.h) Sleep(50); }
  if (!a.h) return 2;
  if(show!=SW_SHOWNORMAL) {
    if(!IsIconic(a.h)) return 3;
    Sleep(4000);
    if(!sample(a,"minimized")) return 4;
    ShowWindowAsync(a.h,SW_RESTORE);
    for(int i=0; i<100 && IsIconic(a.h); ++i) Sleep(30);
    if(IsIconic(a.h)) return 5;
  }
  SetForegroundWindow(a.h);
  if(focus) {
    Sleep(1000);
    RECT r{}; GetClientRect(a.h,&r);
    GUITHREADINFO g{}; g.cbSize=sizeof g;
    DWORD tid=GetWindowThreadProcessId(a.h,nullptr);
    for(int y=r.bottom/6;y<r.bottom*4/5;y+=16) {
      LPARAM pos=MAKELPARAM(r.right*2/3,y);
      DWORD_PTR result;
      if(!SendMessageTimeoutW(a.h,WM_LBUTTONDOWN,MK_LBUTTON,pos,SMTO_ABORTIFHUNG,2000,&result) ||
         !SendMessageTimeoutW(a.h,WM_LBUTTONUP,0,pos,SMTO_ABORTIFHUNG,2000,&result)) return 6;
      Sleep(30); if(GetGUIThreadInfo(tid,&g) && g.hwndCaret==a.h) break;
    }
    if(g.hwndCaret!=a.h) return 7;
  }
  // The modules stay mapped if another application subsequently takes the foreground.
  // Count only launches where we actually observed our restored/normal gallery in front.
  bool activated=false;
  for(ULONGLONG until=GetTickCount64()+4000;GetTickCount64()<until;Sleep(25))
    activated |= GetForegroundWindow()==a.h;
  if(focus) {
    GUITHREADINFO g{}; g.cbSize=sizeof g;
    if(!GetGUIThreadInfo(GetWindowThreadProcessId(a.h,nullptr),&g) || g.hwndCaret!=a.h) return 8;
  }
  if(!activated) return 9;
  return sample(a,focus?"focused":show==SW_SHOWNORMAL?"normal":"restored")?0:10;
}
int wmain(int argc, wchar_t** argv) {
  if(argc!=5) return 11;
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  STARTUPINFOW si{}; si.cb=sizeof si; si.dwFlags=STARTF_USESHOWWINDOW; si.wShowWindow=(WORD)_wtoi(argv[2]);
  App a{}; wchar_t cmd[32768];
  bool focus=!wcscmp(argv[4],L"focus");
  swprintf_s(cmd,L"\"%s\" --route %s %s",argv[1],focus?L"/textarea":L"/",!wcscmp(argv[3],L"CPU")?L"--cpu":L"");
  if(!CreateProcessW(argv[1],cmd,nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&a.p)) return 12;
  int code=observe(a,si.wShowWindow,focus);
  if(a.h) PostMessageW(a.h,WM_CLOSE,0,0);
  if(WaitForSingleObject(a.p.hProcess,3500)!=WAIT_OBJECT_0) TerminateProcess(a.p.hProcess,1);
  CloseHandle(a.p.hThread); CloseHandle(a.p.hProcess);
  return code;
}
