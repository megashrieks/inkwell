@echo off
rem Native inkwell build: unity builds with clang-cl, no CMake, no third-party code.
rem   build.bat            debug: asserts, ASan + UBSan, console subsystem
rem   build.bat release    optimized, static CRT, windows subsystem
rem   build.bat fuzz       libFuzzer targets fuzz\*_fuzz.cpp (ASan + UBSan) into build\fuzz, run by tools\fuzz.ps1
rem   build.bat bench      the benchmark executables bench\bench_*.cpp and bench\tax_*.cpp (one per file) and tools\flame.cpp,
rem                        release flags, compiled in parallel into build\release\bench; run by tools\perf.ps1
rem Builds build\<config>\spike.exe, gallery.exe, platform_demo.exe and tests.exe (release: also launch.exe and caption_compare.exe), then
rem runs the tests.
rem Release and benchmarks require an x86-64-v2 CPU (including SSE4.2 and POPCNT).
rem Debug and fuzz keep the default x64 target for sanitizer coverage on older machines.
rem clang-cl lookup: %IW_LLVM% (an LLVM bin folder), PATH, %LOCALAPPDATA%\Programs\clang+llvm-*,
rem Visual Studio's LLVM component. MSVC provides the Windows SDK and CRT (vcvars64.bat).
rem Never name a variable LINK or CL here: link.exe, lld-link and clang-cl read those as extra options.
setlocal enabledelayedexpansion
cd /d "%~dp0\..\..\.."

set CONFIG=debug
if /i "%~1"=="release" set CONFIG=release
if /i "%~1"=="fuzz" set CONFIG=fuzz
if /i "%~1"=="bench" set CONFIG=bench
rem Internal: one benchmark executable (%2), started in the background by the bench configuration.
if /i "%~1"=="bench-one" set CONFIG=bench-one
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

if not defined VCToolsInstallDir (
  set VSDIR=
  for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
  if not defined VSDIR (
    echo error: Visual Studio C++ build tools not found
    exit /b 1
  )
  rem vcvars64.bat can leave a nonzero errorlevel after succeeding, so check what it sets instead.
  call "!VSDIR!\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
  if not defined VCToolsInstallDir (
    echo error: vcvars64.bat failed
    exit /b 1
  )
)

set LLVM_BIN=
if defined IW_LLVM if exist "%IW_LLVM%\clang-cl.exe" set "LLVM_BIN=%IW_LLVM%"
if not defined LLVM_BIN for /f "delims=" %%i in ('where clang-cl 2^>nul') do if not defined LLVM_BIN set "LLVM_BIN=%%~dpi"
if not defined LLVM_BIN for /d %%d in ("%LOCALAPPDATA%\Programs\clang+llvm-*") do if exist "%%d\bin\clang-cl.exe" set "LLVM_BIN=%%d\bin"
if not defined LLVM_BIN (
  for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath`) do (
    if exist "%%i\VC\Tools\Llvm\x64\bin\clang-cl.exe" set "LLVM_BIN=%%i\VC\Tools\Llvm\x64\bin"
  )
)
if not defined LLVM_BIN (
  echo error: clang-cl not found. Set IW_LLVM to an LLVM bin folder or install the VS "C++ Clang tools" component.
  exit /b 1
)
if "%LLVM_BIN:~-1%"=="\" set "LLVM_BIN=%LLVM_BIN:~0,-1%"
set "CC=%LLVM_BIN%\clang-cl.exe"

set OUT=build\%CONFIG%
rem Benchmarks share the release configuration's generated headers (the HLSL bytecode).
if "%CONFIG%"=="bench" set OUT=build\release
if "%CONFIG%"=="bench-one" set OUT=build\release
if not exist %OUT%\gen mkdir %OUT%\gen
if "%CONFIG%"=="bench" (
  rem The commit measured goes into the executables' reports (a bare token, stringified by the harness).
  set COMMIT=unknown
  for /f %%i in ('git rev-parse --short HEAD 2^>nul') do set COMMIT=%%i
  set DIRTY=0
  for /f %%i in ('git status --porcelain 2^>nul ^| findstr /v /c:"bench/history.jsonl"') do set DIRTY=1
rem tools\perf.ps1 -Against builds another commit's tree outside its repository: its label comes from here.
if defined IW_COMMIT_OVERRIDE (set COMMIT=%IW_COMMIT_OVERRIDE%& set DIRTY=0)
)

set FLAGS=/nologo /std:c++20 /W4 /WX /GR- /EHs-c- /utf-8 /Z7 /I src /I %OUT%\gen -fuse-ld=lld
rem Designated initializers that leave fields zeroed are the house style for option structs.
set FLAGS=%FLAGS% -Wno-missing-field-initializers
set FLAGS=%FLAGS% /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS
rem The main thread (the UI's) gets an 8 MB stack, as on Linux and macOS: debug builds spend up to
rem about 21 KB per tree level in layout, and trees render down to ui::kMaxElementDepth levels.
set LFLAGS=/link /DEBUG /INCREMENTAL:NO /STACK:8388608
if "%CONFIG%"=="debug" (
  set FLAGS=%FLAGS% /Od /MD /DIW_DEBUG=1 -fsanitize=address,undefined -fno-sanitize-recover=all
  set GUI=/SUBSYSTEM:CONSOLE
) else if "%CONFIG%"=="fuzz" (
  rem libFuzzer's runtime is built against the static CRT.
  set FLAGS=%FLAGS% /O2 /MT /DIW_DEBUG=1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all
  set GUI=/SUBSYSTEM:CONSOLE
) else (
  set FLAGS=%FLAGS% /O2 /MT /DIW_DEBUG=0 /Gw /Gy /clang:-march=x86-64-v2
  if not "%CONFIG%"=="release" set FLAGS=!FLAGS! /DIW_COMMIT=!COMMIT! /DIW_DIRTY=!DIRTY!
  rem Release only: /OPT:ICF turns on lld's string tail merging, which puts short ASan-padded
  rem literals inside the redzones of longer ones, and ASan reports reads of them as overflows.
  rem Both subsystems use main except launch.exe, which consumes wide arguments in wmain.
  set LFLAGS=%LFLAGS% /OPT:REF /OPT:ICF /ENTRY:iw_entry %OUT%\x86_64_v2.obj
  set WMAINFLAGS=!LFLAGS! /alternatename:iw_crt_start=wmainCRTStartup
  set LFLAGS=!LFLAGS! /alternatename:iw_crt_start=mainCRTStartup
  set GUI=/SUBSYSTEM:WINDOWS
)

"%CC%" /nologo /std:c++20 /O2 /MT /W4 /WX /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN build\artifacts\ime252-review\rest.cpp /Fobuild\artifacts\ime252-review\rest.obj /Febuild\artifacts\ime252-review\rest.exe /link /SUBSYSTEM:CONSOLE user32.lib