param([Parameter(Mandatory)][string]$Base, [Parameter(Mandatory)][string]$Fix,
      [int]$Pairs=8, [switch]$NoBuild)
$ErrorActionPreference='Stop'
$out=$PSScriptRoot
$roots=@{A=(Resolve-Path $Base).Path; B=(Resolve-Path $Fix).Path}
$probe=@'
namespace ime_study {
using namespace iw;
namespace pf = iw::platform;
ui::AppWindow* app;
ui::Element* field;
u64 start, painted, enter, ready;
BOOL associated;
decltype(&ImmAssociateContextEx) original;
BOOL WINAPI associate(HWND h,HIMC c,DWORD flags) {
  enter=time_ns();
  BOOL ok=original(h,c,flags);
  ready=time_ns(); associated=ok; return ok;
}
struct FrameObserver final : pf::App {
  void on_event(pf::Window* w,const pf::Event& e) override { app->on_event(w,e); }
  void on_frame(pf::Window* w) override {
    app->on_frame(w);
    if(start && !painted && app->rt.doc.focus==field) painted=time_ns();
  }
} observer;
u32 controls(ui::Element* e) {
  u32 n=e->tag==ui::Tag::TextArea || e->tag==ui::Tag::Input;
  for(auto c=e->first;c;c=c->next) n+=controls(c);
  return n;
}
void CALLBACK sample(HWND,UINT,UINT_PTR timer,DWORD) {
  auto w=app->window;
  if(field && !start) {
    if(w->ime_enabled || w->ime_associated || GetFocus()!=w->hwnd || !pf::g.imm.AssociateContextEx) ExitProcess(3);
    original=pf::g.imm.AssociateContextEx; pf::g.imm.AssociateContextEx=associate;
    auto b=ui::element_box(field,&app->rt.doc).border;
    LPARAM pt=MAKELPARAM(lroundf((b.x0+b.x1)*0.5f*w->scale),lroundf((b.y0+b.y1)*0.5f*w->scale));
    start=time_ns(); SendMessageW(w->hwnd,WM_LBUTTONDOWN,MK_LBUTTON,pt); SendMessageW(w->hwnd,WM_LBUTTONUP,0,pt);
    if(app->rt.doc.focus!=field) ExitProcess(4);
    return;
  }
  KillTimer(nullptr,timer);
  if(field && (!painted || !ready || !associated || app->rt.doc.focus!=field)) ExitProcess(5);
  if(!field && (controls(app->rt.doc.root) || w->ime_enabled || w->ime_associated)) ExitProcess(6);
  auto m=pf::memory_usage();
  HMODULE mods[512]; DWORD bytes;
  if(!K32EnumProcessModules(GetCurrentProcess(),mods,sizeof mods,&bytes) || bytes>sizeof mods) ExitProcess(7);
  HIMC himc=pf::g.imm.GetContext(w->hwnd);
  if(himc) pf::g.imm.ReleaseContext(w->hwnd,himc);
  FILE* f=fopen("sample.txt","wb"); if(!f) ExitProcess(8);
  fprintf(f,"%llu,%llu,%llu,%.6f,%.6f,%.6f,%d,", (unsigned long long)m.private_bytes,
    (unsigned long long)m.private_working_set,(unsigned long long)m.working_set,
    double(painted-start)/1e6,double(ready-start)/1e6,double(ready-enter)/1e6,himc!=nullptr);
  for(DWORD i=0;i<bytes/sizeof(HMODULE);++i) {
    char name[MAX_PATH]; if(!K32GetModuleBaseNameA(GetCurrentProcess(),mods[i],name,MAX_PATH)) ExitProcess(9);
    fprintf(f,"%s%s",i?";":"",name);
  }
  fclose(f);
  if(field) pf::g.imm.AssociateContextEx=original;
  w->app=app; app->close();
}
}
void ime_study_start(iw::ui::AppWindow* a, bool text) {
  using namespace ime_study;
  app=a;
  if(text && !(field=ui::events_detail::find_id(app->rt.doc.root,"gallery-textarea"))) ExitProcess(2);
  a->window->app=&observer;
  if(!SetTimer(nullptr,0,4000,sample)) ExitProcess(10);
}
'@
if(!$NoBuild) {
  foreach($side in 'A','B') {
    $env:IW_PROBE_ROOT=$roots[$side]
    $env:IW_PROBE_CPP="$out\gallery-$side.cpp"
    $env:IW_PROBE_EXE="$out\probe-$side"
    $code=[IO.File]::ReadAllText("$env:IW_PROBE_ROOT\apps\gallery\gallery.cpp")
    $call='code = pf::run();'
    if(!$code.Contains($call)){throw 'Unknown gallery loop'}
    $code=$code.Replace($call,'extern void ime_study_start(iw::ui::AppWindow*,bool); ime_study_start(app, initial_route == Str("/textarea")); '+$call)
    [IO.File]::WriteAllText($env:IW_PROBE_CPP,$code+"`n"+$probe)
    $bat=[IO.File]::ReadAllText("$env:IW_PROBE_ROOT\build.bat")
    $bat=$bat.Substring(0,$bat.IndexOf('if "%CONFIG%"=="bench-one" (')).Replace('cd /d "%~dp0"','cd /d "%IW_PROBE_ROOT%"')
    $bat+='"%CC%" %FLAGS% /I apps\gallery "%IW_PROBE_CPP%" /Fo"%IW_PROBE_EXE%.obj" /Fe"%IW_PROBE_EXE%.exe" %LFLAGS% %GUI% user32.lib gdi32.lib dwmapi.lib'
    [IO.File]::WriteAllText("$out\probe-build.bat",$bat)
    & $env:ComSpec /c "call `"$out\probe-build.bat`" release 2>&1"
    if($LASTEXITCODE){throw "Compile failed for $side"}
  }
}
$csv="$out\focus.csv"
$done=@()
if(Test-Path $csv){$done=@(Import-Csv $csv | ForEach-Object {"$($_.pair)/$($_.route)/$($_.side)"})}
foreach($i in 0..$Pairs) {
  foreach($route in '/','/textarea') {
    $order=if($i%2){'A','B'}else{'B','A'}
    foreach($side in $order) {
      if($done -contains "$i/$route/$side"){continue}
      $file="$out\sample.txt"; if(Test-Path $file){Remove-Item -LiteralPath $file}
      for($attempt=1;;$attempt++) {
        $p=Start-Process -FilePath "$out\probe-$side.exe" -ArgumentList "--route $route" -WorkingDirectory $out -WindowStyle Normal -PassThru
        try {
          if(!$p.WaitForExit(30000)){Stop-Process -Id $p.Id; throw "Timeout $($p.Id)"}
          if($p.ExitCode -eq 3 -and $attempt -lt 5){continue}
          if($p.ExitCode -or !(Test-Path $file)){throw "No $route sample from $side ($($p.ExitCode))"}
          break
        } finally {$p.Dispose()}
      }
      $parts=(Get-Content $file -Raw).Split(',')
      [pscustomobject]@{pair=$i;route=$route;side=$side;private=$parts[0];privateWS=$parts[1];ws=$parts[2];
        paintMs=$parts[3];readyMs=$parts[4];associateMs=$parts[5];himc=$parts[6];attempt=$attempt;modules=$parts[7]} | Export-Csv $csv -NoTypeInformation -Append
    }
  }
}
