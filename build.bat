@echo off
rem Native inkwell build: unity builds with clang-cl, no CMake, no third-party code.
rem   build.bat            debug: asserts, ASan + UBSan, console subsystem
rem   build.bat release    optimized, static CRT, windows subsystem
rem   build.bat debug path\to\main.cpp   just this app, as build\debug\consumer.exe (release also works)
rem   build.bat layer-probe  standalone D3D11 layer diagnostic (tools\d3d11_layer_probe.ps1)
rem   build.bat fuzz       libFuzzer targets fuzz\*_fuzz.cpp (ASan + UBSan) into build\fuzz, run by tools\fuzz.ps1
rem   build.bat bench      the benchmark executables bench\bench_*.cpp and bench\tax_*.cpp (one per file) and tools\flame.cpp,
rem                        release flags, compiled in parallel into build\release\bench; run by tools\perf.ps1
rem   build.bat docs       the documentation site (tools\docsite) into build\site: compiles the pages' C++ fences with the
rem                        debug and the release flags (build\docs), renders the images of their preview= and shots=
rem                        words in light and dark (build\site\img), writes the site, then checks its links, its search
rem                        index and each image's key
rem   build.bat docs noimages   the same without rendering the images; the check skips them
rem   build.bat [release] tests [filter...] [-v]
rem                      only tests.exe (shaders only when out of date, tests.exe only when its sources
rem                      changed), then only the tests whose names contain a filter word, all without one:
rem                      build.bat release tests ui_anim_accordion
rem Builds build\<config>\spike.exe, gallery.exe, files.exe, editor.exe, playground.exe, platform_demo.exe, consumer_check.exe,
rem launch.exe and tests.exe (release: also caption_compare.exe), then runs the tests. The library (src\inkwell.cpp)
rem compiles once into inkwell.obj, which the apps link. Every compile and link is a job of
rem tools\build_jobs.ps1, run in parallel: at most %IW_JOBS% at a time (default: the processor count, and at
rem most one per 1.5 GB of free memory), logs in build\<config>\jobs.
rem Release and benchmarks require an x86-64-v2 CPU (including SSE4.2 and POPCNT).
rem Debug and fuzz keep the default x64 target for sanitizer coverage on older machines.
rem clang-cl lookup, the first of version 23 or newer: %IW_LLVM% (an LLVM bin folder), PATH,
rem %LOCALAPPDATA%\Programs\clang+llvm-*, Visual Studio's LLVM component. Older ones are skipped: vcvars64.bat
rem can put Visual Studio's own clang-cl 19 first on PATH. MSVC provides the Windows SDK and CRT (vcvars64.bat).
rem Never name a variable LINK or CL here: link.exe, lld-link and clang-cl read those as extra options.
rem The app's path is captured before delayed expansion, which would drop its literal "!" characters.
setlocal disabledelayedexpansion
set "APP_SOURCE="
if /i "%~1"=="debug" if not "%~2"=="" if /i not "%~2"=="tests" set "APP_SOURCE=%~f2"
if /i "%~1"=="release" if not "%~2"=="" if /i not "%~2"=="tests" set "APP_SOURCE=%~f2"
cd /d "%~dp0"
setlocal enabledelayedexpansion

set CONFIG=debug
if /i "%~1"=="release" set CONFIG=release
set "LAYER_PROBE="
if /i "%~1"=="layer-probe" (
  set CONFIG=release
  set LAYER_PROBE=1
)
if /i "%~1"=="fuzz" set CONFIG=fuzz
if /i "%~1"=="bench" set CONFIG=bench
if /i "%~1"=="docs" set CONFIG=docs
set "DOCS_IMAGES="
if "%CONFIG%"=="docs" (
  set DOCS_IMAGES=1
  if /i "%~2"=="noimages" (
    set "DOCS_IMAGES="
  ) else if not "%~2"=="" (
    echo error: build.bat docs takes nothing after it, or noimages: build.bat docs noimages
    exit /b 1
  )
)
rem Internal: one benchmark executable (%2), started in the background by the bench configuration.
if /i "%~1"=="bench-one" set CONFIG=bench-one
set TESTS_ONLY=
set TEST_ARGS=
if /i "%~1"=="tests" set TESTS_ONLY=1
if /i "%~2"=="tests" if /i "%~1"=="release" set TESTS_ONLY=1
if /i "%~2"=="tests" if /i "%~1"=="debug" set TESTS_ONLY=1
if defined TESTS_ONLY call :test_args %*
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"

if not defined VCToolsInstallDir (
  set VSDIR=
  for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
  rem A machine with only a preview Visual Studio installed needs -prerelease.
  if not defined VSDIR for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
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

rem bench-one compiles with the clang-cl its bench build chose (CC, LLVM_BIN), like every other benchmark.
if "%CONFIG%"=="bench-one" if defined CC goto :llvm_done
set LLVM_BIN=
set LLVM_SKIPPED=
set LLVM_SEEN=0
if defined IW_LLVM (set "LLVM_TRY=!IW_LLVM!" & call :llvm_candidate)
if not defined LLVM_BIN for /f "delims=" %%i in ('where clang-cl 2^>nul') do if not defined LLVM_BIN (set "LLVM_TRY=%%~dpi" & call :llvm_candidate)
if not defined LLVM_BIN for /d %%d in ("%LOCALAPPDATA%\Programs\clang+llvm-*") do (set "LLVM_TRY=%%d\bin" & call :llvm_candidate)
if not defined LLVM_BIN (
  for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath`) do (
    set "LLVM_TRY=%%i\VC\Tools\Llvm\x64\bin"
    call :llvm_candidate
  )
)
if not defined LLVM_BIN (
  if defined LLVM_SKIPPED echo error: clang-cl 23 or newer not found ^(skipped !LLVM_SKIPPED:~2!^).
  if not defined LLVM_SKIPPED echo error: clang-cl not found.
  echo Set IW_LLVM to the bin folder of LLVM 23.1.7, for example %%LOCALAPPDATA%%\Programs\clang+llvm-23.1.7-x86_64-pc-windows-msvc\bin
  exit /b 1
)
set "CC=%LLVM_BIN%\clang-cl.exe"
:llvm_done

set OUT=build\%CONFIG%
rem Benchmarks share the release configuration's generated headers (the HLSL bytecode).
if "%CONFIG%"=="bench" set OUT=build\release
if "%CONFIG%"=="bench-one" set OUT=build\release
if not exist %OUT%\gen mkdir %OUT%\gen
rem One build per output directory at a time, from its first write there (the shaders, the objects, the
rem ASan runtime) through the last run of what it built (tests.exe, the gallery's, Files' and the editor's command line checks): the
rem rest of this script runs in :locked with %OUT%\build.lock open for writing, which no other build can
rem open meanwhile. Windows closes it with the process, so a build that was killed leaves no lock behind.
rem The benchmarks' background compiles (bench-one) run under the lock of the build that started them.
rem When the lock cannot be opened, tools\build_lock.ps1 waits while another build holds it (a sharing
rem violation) and fails, naming it, on any other error (for example a directory at its path).
if "%CONFIG%"=="bench-one" goto :locked
:lock_wait
2>nul (type nul >>"%OUT%\build.lock") || (
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_lock.ps1 -Path "%OUT%\build.lock" || exit /b 1
)
rem Another build can take the lock between the check above and this open; then this one waits again.
rem tools\build_jobs.ps1 takes the same lock when run directly; -LockHeld tells the runs started here that
rem this build holds it.
set LOCK_HELD=
9>"%OUT%\build.lock" (
  set LOCK_HELD=1
  call :locked
)
set RC=!errorlevel!
if not defined LOCK_HELD goto :lock_wait
exit /b %RC%

:locked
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
rem Docs compile the pages' C++ fences with the debug flags, which also link their programs, and again
rem with the release flags (DOCS_RELEASE_FLAGS).
set DEBUG_FLAGS=
if "%CONFIG%"=="debug" set DEBUG_FLAGS=1
if "%CONFIG%"=="docs" (
  set DEBUG_FLAGS=1
  set DOCS_RELEASE_FLAGS=%FLAGS% /O2 /MT /DIW_DEBUG=0 /Gw /Gy /clang:-march=x86-64-v2
)
if defined DEBUG_FLAGS (
  set FLAGS=%FLAGS% /Od /MD /DIW_DEBUG=1 -fsanitize=address,undefined -fsanitize-address-use-after-return=always -fno-sanitize-recover=all
  set RTFLAGS=/nologo -fuse-ld=lld /MD -fsanitize=address,undefined
  set WMAINFLAGS=%LFLAGS%
  set GUI=/SUBSYSTEM:CONSOLE
) else if "%CONFIG%"=="fuzz" (
  rem libFuzzer's runtime is built against the static CRT.
  set FLAGS=%FLAGS% /O2 /MT /DIW_DEBUG=1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all
  set GUI=/SUBSYSTEM:CONSOLE
) else (
  set FLAGS=%FLAGS% /O2 /MT /DIW_DEBUG=0 /Gw /Gy /clang:-march=x86-64-v2
  set RTFLAGS=/nologo -fuse-ld=lld /MT
  if not "%CONFIG%"=="release" set FLAGS=!FLAGS! /DIW_COMMIT=!COMMIT! /DIW_DIRTY=!DIRTY!
  rem Release only: /OPT:ICF turns on lld's string tail merging, which puts short ASan-padded
  rem literals inside the redzones of longer ones, and ASan reports reads of them as overflows.
  rem Both subsystems use main except launch.exe, which consumes wide arguments in wmain.
  set LFLAGS=%LFLAGS% /OPT:REF /OPT:ICF /ENTRY:iw_entry %OUT%\x86_64_v2.obj
  set WMAINFLAGS=!LFLAGS! /alternatename:iw_crt_start=wmainCRTStartup
  set LFLAGS=!LFLAGS! /alternatename:iw_crt_start=mainCRTStartup
  set GUI=/SUBSYSTEM:WINDOWS
)

if "%CONFIG%"=="bench-one" (
  "%CC%" %FLAGS% %~2 /Fo%OUT%\bench\obj\ /Fe%OUT%\bench\%~n2.exe %LFLAGS% /SUBSYSTEM:CONSOLE /STACK:8388608 user32.lib gdi32.lib >%OUT%\bench\log\%~n2.log 2>&1 || echo.>%OUT%\bench\log\%~n2.fail
  del %OUT%\bench\log\%~n2.run
  exit /b 0
)

rem The PE entry runs before the CRT initializes its security cookie. /GS- is local to this object.
rem Release builds compile it in a job (x86_64_v2), which every link naming it waits for; benchmarks here.
set X86JOB="%CC%" /nologo /c /O2 /MT /GS- /Z7 /W4 /WX /clang:-march=x86-64 src\platform\x86_64_v2.cpp /Fo%OUT%\x86_64_v2.obj
if "%CONFIG%"=="bench" (
  "%CC%" /nologo /c /O2 /MT /GS- /Z7 /W4 /WX /clang:-march=x86-64 src\platform\x86_64_v2.cpp /Fo%OUT%\x86_64_v2.obj || exit /b 1
)

if defined TESTS_ONLY (
  python tests\test_consumer_reference.py --gallery-only || exit /b 1
  goto :names_done
)
rem Debug and release check names and the docs theme table among the parallel jobs below.
if "%CONFIG%"=="debug" goto :names_done
if "%CONFIG%"=="release" goto :names_done
if "%CONFIG%"=="docs" goto :names_done
"%CC%" /nologo /std:c++20 /O2 /MT /W4 /WX /utf-8 /Isrc /D_CRT_SECURE_NO_WARNINGS tools\check_names.cpp /Fo%OUT%\check_names.obj /Fe%OUT%\check_names.exe || exit /b 1
%OUT%\check_names.exe || exit /b 1
"%CC%" /nologo /std:c++20 /O2 /MT /W4 /WX /utf-8 /Isrc /D_CRT_SECURE_NO_WARNINGS tools\theme_table.cpp /Fo%OUT%\theme_table.obj /Fe%OUT%\theme_table.exe || exit /b 1
%OUT%\theme_table.exe --check tools\docsite\themes.js || exit /b 1
:names_done

rem The ASan runtime DLL goes next to the executables first, so a debug build is runnable even
rem when a later step fails. The docs run docshot.exe, a debug build.
if "%CONFIG%"=="debug" set SANITIZED=1
if "%CONFIG%"=="fuzz" set SANITIZED=1
if "%CONFIG%"=="docs" set SANITIZED=1
if defined SANITIZED (
  for /d %%v in ("%LLVM_BIN%\..\lib\clang\*") do (
    if exist "%%v\lib\windows\clang_rt.asan_dynamic-x86_64.dll" copy /y "%%v\lib\windows\clang_rt.asan_dynamic-x86_64.dll" %OUT% >nul
  )
)

rem Fuzz targets are unity builds like the tests; nothing else is built in this configuration.
if "%CONFIG%"=="fuzz" (
  "%CC%" --version | findstr /b "clang"
  for %%f in (fuzz\*_fuzz.cpp) do (
    "%CC%" %FLAGS% %%f /Fo%OUT%\ /Fe%OUT%\%%~nf.exe %LFLAGS% /SUBSYSTEM:CONSOLE user32.lib || exit /b 1
    echo %OUT%\%%~nf.exe
  )
  exit /b 0
)

rem HLSL is compiled to bytecode headers here (Windows SDK fxc), so no shader compiler runs at startup.
set "FXC=fxc"
where fxc >nul 2>nul || set "FXC=%WindowsSdkVerBinPath%x64\fxc.exe"
set FXCFLAGS=/nologo /WX /O3 /Qstrip_reflect /Qstrip_debug
rem The tests target, a single app and the docs skip them while %OUT%\gen\shaders holds copies of the current
rem shader sources (xcopy /d lists the sources newer than their copy or without one).
set INCREMENTAL=%TESTS_ONLY%
if defined APP_SOURCE set INCREMENTAL=1
if "%CONFIG%"=="docs" set INCREMENTAL=1
if defined INCREMENTAL (
  set STALE=0
  for /f %%n in ('xcopy /d /l /y src\gpu\shaders\* %OUT%\gen\shaders\ ^| find /c "src\gpu\shaders"') do set STALE=%%n
  if "!STALE!"=="0" goto :shaders_done
)
"%FXC%" %FXCFLAGS% /T vs_4_0 /E vs_main /Vn kQuadVS /Fh %OUT%\gen\quad_vs.h src\gpu\shaders\quad.hlsl >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T vs_4_0 /E vs_plain /Vn kQuadVSPlain /Fh %OUT%\gen\quad_vs_plain.h src\gpu\shaders\quad.hlsl >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_main /Vn kQuadPS /Fh %OUT%\gen\quad_ps.h src\gpu\shaders\quad.hlsl >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_side_border /Vn kQuadPSSideBorder /Fh %OUT%\gen\quad_ps_side_border.h src\gpu\shaders\quad.hlsl >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_effects /Vn kQuadPSEffects /Fh %OUT%\gen\quad_ps_effects.h src\gpu\shaders\quad.hlsl >nul || exit /b 1
"%FXC%" %FXCFLAGS% /T ps_4_0 /E ps_plain /Vn kQuadPSPlain /Fh %OUT%\gen\quad_ps_plain.h src\gpu\shaders\quad.hlsl >nul || exit /b 1
call tools\check_quad_temps.bat %OUT%\gen\quad_ps_effects.h 11 || exit /b 1
call tools\check_quad_temps.bat %OUT%\gen\quad_ps.h 14 || exit /b 1
xcopy /d /y /q src\gpu\shaders\* %OUT%\gen\shaders\ >nul || exit /b 1
:shaders_done
"%CC%" --version | findstr /b "clang"
if "%CONFIG%"=="bench" goto :bench
if "%CONFIG%"=="docs" goto :docs
if defined LAYER_PROBE (
  %X86JOB% || exit /b 1
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\d3d11_layer_probe.ps1 -Generate || exit /b 1
  "%CC%" %FLAGS% tools\d3d11_layer_probe.cpp /Fo%OUT%\ /Fe%OUT%\d3d11_layer_probe.exe %LFLAGS% /SUBSYSTEM:CONSOLE user32.lib gdi32.lib || exit /b 1
  exit /b 0
)
call :job_list || exit /b 1
rem Compiles: "%CC%" %FLAGS% /c ... /Fo<obj>; links: "%CC%" %RTFLAGS% <objs> /Fe<exe> %LFLAGS% (the link
rem drops the compile-only flags, which clang-cl rejects unused under /WX).
set COMPILE="%CC%" %FLAGS% /c
set LINKAPP="%CC%" %RTFLAGS%
if defined TESTS_ONLY (
  type nul > %JOBLIST%
  if "%CONFIG%"=="release" >>%JOBLIST% echo x86_64_v2^|^|!X86JOB!
  >>%JOBLIST% echo launch^|^|!COMPILE! tools\launch.cpp /Fo%OUT%\launch.obj
  >>%JOBLIST% echo launch-link^|launch^|!LINKAPP! %OUT%\launch.obj /Fe%OUT%\launch.exe %WMAINFLAGS% /SUBSYSTEM:CONSOLE user32.lib gdi32.lib dwmapi.lib psapi.lib winmm.lib d3d11.lib dxgi.lib
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_jobs.ps1 -LockHeld -Out %OUT% -Tests -Jobs %JOBLIST% || (rd /s /q "%JOBDIR%" & exit /b 1)
  rd /s /q "%JOBDIR%"
  %OUT%\tests.exe!TEST_ARGS! || exit /b 1
  exit /b 0
)
rem One app (build.bat debug|release path\to\main.cpp): the library and the app compile only when out of
rem date, then link into consumer.exe.
if defined APP_SOURCE (
  > %JOBLIST% echo inkwell^|^|!COMPILE! src\inkwell.cpp /Fo%OUT%\inkwell.obj
  >>%JOBLIST% echo app^|^|!COMPILE! "!APP_SOURCE!" /Fo%OUT%\consumer-main.obj
  if "%CONFIG%"=="release" >>%JOBLIST% echo x86_64_v2^|^|!X86JOB!
  >>%JOBLIST% echo app-link^|inkwell,app^|!LINKAPP! %OUT%\consumer-main.obj %OUT%\inkwell.obj /Fe%OUT%\consumer.exe %LFLAGS% %GUI%
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_jobs.ps1 -LockHeld -Out %OUT% -Jobs %JOBLIST% || (rd /s /q "%JOBDIR%" & exit /b 1)
  rd /s /q "%JOBDIR%"
  exit /b 0
)
rem The full build: every job below plus the tests' units and link, rebuilt from scratch. A job line is
rem name|after|command|check: after lists the jobs it waits for, check runs once it succeeds.
> %JOBLIST% echo names^|^|"%CC%" /nologo /std:c++20 /O2 /MT /W4 /WX /utf-8 /Isrc /D_CRT_SECURE_NO_WARNINGS tools\check_names.cpp /Fo%OUT%\check_names.obj /Fe%OUT%\check_names.exe^|%OUT%\check_names.exe
>>%JOBLIST% echo theme_table^|^|"%CC%" /nologo /std:c++20 /O2 /MT /W4 /WX /utf-8 /Isrc /D_CRT_SECURE_NO_WARNINGS tools\theme_table.cpp /Fo%OUT%\theme_table.obj /Fe%OUT%\theme_table.exe^|%OUT%\theme_table.exe --check tools\docsite\themes.js
>>%JOBLIST% echo array_push_codegen^|^|python tests\test_array_push_codegen.py --compiler "%CC%"
>>%JOBLIST% echo consumer_reference^|^|python tests\test_consumer_reference.py --compiler "%CC%"
>>%JOBLIST% echo memo_props^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\memo_props.cpp
>>%JOBLIST% echo map_count^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\map_count.cpp
>>%JOBLIST% echo fn_captures^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\fn_captures.cpp
>>%JOBLIST% echo class_literals^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\class_literals.cpp
>>%JOBLIST% echo once_and_memo^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\once_and_memo.cpp
>>%JOBLIST% echo editor_init^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\editor_init.cpp
>>%JOBLIST% echo call_form^|^|"%CC%" %FLAGS% /Zs -Xclang -verify -Xclang -verify-ignore-unexpected=note tests\compile_fail\call_form.cpp
if "%CONFIG%"=="release" >>%JOBLIST% echo x86_64_v2^|^|!X86JOB!
rem The library, linked by the gallery, the files app, the editor, the playground and the consumer check.
>>%JOBLIST% echo inkwell^|^|!COMPILE! src\inkwell.cpp /Fo%OUT%\inkwell.obj
>>%JOBLIST% echo spike^|^|"%CC%" %FLAGS% apps\spike\spike.cpp /Fo%OUT%\ /Fe%OUT%\spike.exe %LFLAGS% %GUI% user32.lib gdi32.lib dwmapi.lib
rem The inkwell ui component gallery (apps\gallery) and playground (apps\playground) on the UI library.
>>%JOBLIST% echo gallery^|^|!COMPILE! apps\gallery\gallery.cpp /Fo%OUT%\gallery.obj
>>%JOBLIST% echo gallery-link^|inkwell,gallery^|!LINKAPP! %OUT%\gallery.obj %OUT%\inkwell.obj /Fe%OUT%\gallery.exe %LFLAGS% %GUI% user32.lib gdi32.lib dwmapi.lib
>>%JOBLIST% echo playground^|^|!COMPILE! apps\playground\playground.cpp /Fo%OUT%\playground.obj
>>%JOBLIST% echo playground-link^|inkwell,playground^|!LINKAPP! %OUT%\playground.obj %OUT%\inkwell.obj /Fe%OUT%\playground.exe %LFLAGS% %GUI% user32.lib gdi32.lib dwmapi.lib
rem The file manager on the UI library (apps\files).
>>%JOBLIST% echo files^|^|!COMPILE! apps\files\files.cpp /Fo%OUT%\files.obj
>>%JOBLIST% echo files-link^|inkwell,files^|!LINKAPP! %OUT%\files.obj %OUT%\inkwell.obj /Fe%OUT%\files.exe %LFLAGS% %GUI% user32.lib gdi32.lib dwmapi.lib
rem The rich text editor on the UI library and the model's plugins (apps\editor).
>>%JOBLIST% echo editor^|^|!COMPILE! apps\editor\editor.cpp /Fo%OUT%\editor.obj
>>%JOBLIST% echo editor-link^|inkwell,editor^|!LINKAPP! %OUT%\editor.obj %OUT%\inkwell.obj /Fe%OUT%\editor.exe %LFLAGS% %GUI% user32.lib gdi32.lib dwmapi.lib
rem Manual checks of clipboard, input methods, drag and drop and file dialogs (apps\platform_demo).
>>%JOBLIST% echo platform_demo^|^|"%CC%" %FLAGS% apps\platform_demo\platform_demo.cpp /Fo%OUT%\ /Fe%OUT%\platform_demo.exe %LFLAGS% %GUI%
rem A minimal app on the library's public headers (tests\consumer.cpp, docs\dev\building-apps.md), run. Not
rem consumer.exe, which is the custom app's (build.bat debug path\to\main.cpp).
>>%JOBLIST% echo consumer_check^|^|!COMPILE! tests\consumer.cpp /Fo%OUT%\consumer_check.obj
>>%JOBLIST% echo consumer_check-link^|inkwell,consumer_check^|!LINKAPP! %OUT%\consumer_check.obj %OUT%\inkwell.obj /Fe%OUT%\consumer_check.exe %LFLAGS% /SUBSYSTEM:CONSOLE^|%OUT%\consumer_check.exe
rem External startup measurement (tools\startup.ps1), also exercised by perf tests.
>>%JOBLIST% echo launch^|^|!COMPILE! tools\launch.cpp /Fo%OUT%\launch.obj
>>%JOBLIST% echo launch-link^|launch^|!LINKAPP! %OUT%\launch.obj /Fe%OUT%\launch.exe %WMAINFLAGS% /SUBSYSTEM:CONSOLE user32.lib gdi32.lib dwmapi.lib psapi.lib winmm.lib d3d11.lib dxgi.lib
rem Release only: the title bar's buttons against the system's (tools\caption_compare.cpp).
if "%CONFIG%"=="release" (
  >>%JOBLIST% echo caption_compare^|^|"%CC%" %FLAGS% tools\caption_compare.cpp /Fo%OUT%\ /Fe%OUT%\caption_compare.exe %LFLAGS% /SUBSYSTEM:CONSOLE user32.lib gdi32.lib dwmapi.lib
)
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_jobs.ps1 -LockHeld -Out %OUT% -All -Tests -Jobs %JOBLIST% || (rd /s /q "%JOBDIR%" & exit /b 1)
rd /s /q "%JOBDIR%"
rem The executable capture tests start only the gallery, files, editor and playground images just linked:
rem their SHA-256 digests go to them in this environment (not a file), read while this build holds
rem build.lock. PowerShell builds the paths from OUT and its own current directory, so no checkout
rem path is spliced into its command. Each check below runs even when an earlier one failed.
set "TESTS_FAILED="
set "IW_JUST_LINKED_GALLERY_SHA256="
set "IW_JUST_LINKED_FILES_SHA256="
set "IW_JUST_LINKED_EDITOR_SHA256="
set "IW_JUST_LINKED_PLAYGROUND_SHA256="
for /f "tokens=1,2" %%A in ('powershell -NoProfile -Command "$ErrorActionPreference='Stop'; $h = [Security.Cryptography.SHA256]::Create(); foreach ($a in 'GALLERY','FILES','EDITOR','PLAYGROUND') { $a + ' ' + [BitConverter]::ToString($h.ComputeHash([IO.File]::ReadAllBytes([IO.Path]::GetFullPath([IO.Path]::Combine($env:OUT, $a.ToLowerInvariant() + '.exe'))))).Replace('-','') }"') do set "IW_JUST_LINKED_%%A_SHA256=%%B"
for %%A in (GALLERY FILES EDITOR PLAYGROUND) do if not defined IW_JUST_LINKED_%%A_SHA256 (echo error: cannot hash the %%A executable in %OUT% & set "TESTS_FAILED=1")

%OUT%\tests.exe || set "TESTS_FAILED=1"
powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_gallery_cli.ps1 -Config %CONFIG% || set "TESTS_FAILED=1"
powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_files_cli.ps1 -Config %CONFIG% || set "TESTS_FAILED=1"
powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_editor_cli.ps1 -Config %CONFIG% || set "TESTS_FAILED=1"
powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_playground_cli.ps1 -Config %CONFIG% || set "TESTS_FAILED=1"
if defined TESTS_FAILED (echo error: tests failed; see the failures above & exit /b 1)
for %%f in (%OUT%\spike.exe) do echo %OUT%\spike.exe: %%~zf bytes
exit /b 0

rem Benchmarks: every bench\bench_*.cpp and bench\tax_*.cpp (the abstraction tax suite) is one executable (a unity build of the harness and the modules
rem it measures), compiled with the release flags, at most %IW_JOBS% (default: the processor count, up
rem to 8) at a time, each by "build.bat bench-one <file>" in the background. Logs in build\release\bench\log.
:bench
if not exist %OUT%\bench\obj mkdir %OUT%\bench\obj
if not exist %OUT%\bench\log mkdir %OUT%\bench\log
del /q %OUT%\bench\log\* 2>nul
set JOBS=%IW_JOBS%
if not defined JOBS set JOBS=%NUMBER_OF_PROCESSORS%
if %JOBS% GTR 8 set JOBS=8
set COUNT=0
for %%f in (bench\bench_*.cpp bench\tax_*.cpp tools\flame.cpp) do (
  call :bench_slot
  echo.>%OUT%\bench\log\%%~nf.run
  start "" /b cmd /c call "%~f0" bench-one %%f
  set /a COUNT+=1
)
call :bench_wait
set FAILED=0
for %%f in (%OUT%\bench\log\*.fail) do (
  echo error: %%~nf
  type %OUT%\bench\log\%%~nf.log
  set FAILED=1
)
if "%FAILED%"=="1" exit /b 1
echo %COUNT% executables in %OUT%\bench (commit %COMMIT%, dirty %DIRTY%)
exit /b 0

rem The documentation site (#392): tools\docsite\docsite.exe writes build\site from docs\nav.md, the pages it
rem lists and consumer-api.json, with search-index.js, what the site's search reads. Then it reads the site
rem back and checks every link and anchor and each entry of the search index. Its links to repository files
rem name the commit built (a local change shows up as the commit's file).
rem docsite removes from build\site each file the site no longer has, so it writes only into a folder it
rem stamped (build\site\.docsite): a build\site with other files and no stamp stops the build; delete it.
rem First, docsite plan writes the C++ of the pages' fences into %OUT%\gen and their jobs into %OUT%\jobs.txt:
rem each page's fences compile with the debug and the release flags, each file= fence also links into a
rem program, and the mistake= fences compile into %OUT%\mistakes.txt, the errors the pages show. The plan
rem writes only the files whose text changed, so the jobs skip what is up to date.
rem The pages' units with preview= or shots= fences link into %OUT%\docshot.exe (tools\docsite\docshot.cpp),
rem whose job renders their images into build\site\img, in light and dark. build\site\img\keys.txt keeps each
rem image's key, from its fence and the files it compiles from, so an image is rendered again only when one
rem of them changed. The check (--docs) computes each key again from the files the jobs list in %OUT%\jobs,
rem so an image rendered from other files fails it, and so does a PNG no page shows.
rem With noimages, docshot.exe is built but not run, and the check skips the images.
rem docsite.exe reads the disk through Win32, so it takes the defines of the library's own builds.
:docs
"%CC%" /nologo /std:c++20 /O2 /MT /W4 /WX /GR- /EHs-c- /utf-8 /Isrc -fuse-ld=lld -Wno-missing-field-initializers /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS tools\docsite\docsite.cpp /Fo%OUT%\docsite.obj /Fe%OUT%\docsite.exe || exit /b 1
set COMMIT=
for /f %%i in ('git rev-parse HEAD 2^>nul') do set COMMIT=%%i
if not defined COMMIT (
  echo error: build.bat docs runs in a git checkout: the pages link to the files of the commit built
  exit /b 1
)
if exist %OUT%\mistakes.txt del %OUT%\mistakes.txt
set "DOCS_PLAN="
set "DOCS_CHECK=--noimages"
if defined DOCS_IMAGES (
  set "DOCS_PLAN=--site build\site"
  set "DOCS_CHECK=--docs %OUT%"
)
%OUT%\docsite.exe plan %OUT% %DOCS_PLAN% || exit /b 1
call :job_list || exit /b 1
rem The guide's copies of the gallery's sources are checked with the fences.
> %JOBLIST% echo consumer_reference^|^|python tests\test_consumer_reference.py --compiler "%CC%"
rem docsite.exe is checked on the real disk too: a junction in the site's folder stops the pages and the plan.
>> %JOBLIST% echo docsite_folder^|^|powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_docsite_folder.ps1 -Docsite %OUT%\docsite.exe
rem The API pages' notes (docs\api-notes) are read by gen_api_reference.py and by docsite.exe: both read one
rem synthetic header's notes and must place each note under the same declaration or example.
>> %JOBLIST% echo api_reference^|^|powershell -NoProfile -ExecutionPolicy Bypass -File tests\test_api_reference.ps1 -Docsite %OUT%\docsite.exe
type %OUT%\jobs.txt >> %JOBLIST%
powershell -NoProfile -ExecutionPolicy Bypass -File tools\build_jobs.ps1 -LockHeld -Out %OUT% -Jobs %JOBLIST% || (rd /s /q "%JOBDIR%" & exit /b 1)
rd /s /q "%JOBDIR%"
%OUT%\docsite.exe pages build\site --commit %COMMIT% --errors %OUT%\mistakes.txt || exit /b 1
%OUT%\docsite.exe check build\site %DOCS_CHECK% || exit /b 1
exit /b 0

rem A new directory for this build's job list (JOBDIR, the list JOBLIST). Builds of one configuration run
rem one at a time (build.lock, which tools\build_jobs.ps1 also takes when run directly).
:job_list
if not exist %OUT%\jobs mkdir %OUT%\jobs
set TRIES=0
:job_list_next
set JOBDIR=%OUT%\jobs\list-%RANDOM%%RANDOM%
mkdir "%JOBDIR%" 2>nul && (set "JOBLIST=%JOBDIR%\jobs.txt" & exit /b 0)
set /a TRIES+=1
if %TRIES% LSS 100 goto :job_list_next
echo error: cannot create a job list directory in %OUT%\jobs
exit /b 1

rem The words after "tests" (filters and runner options such as -v) into TEST_ARGS.
:test_args
if "%~1"=="" exit /b 0
if /i "%~1"=="tests" goto :test_args_next
shift
goto :test_args
:test_args_next
shift
if "%~1"=="" exit /b 0
set TEST_ARGS=!TEST_ARGS! %1
goto :test_args_next

:bench_slot
set RUNNING=0
for %%r in (%OUT%\bench\log\*.run) do set /a RUNNING+=1
if %RUNNING% GEQ %JOBS% (
  ping -n 2 127.0.0.1 >nul
  goto :bench_slot
)
exit /b 0

:bench_wait
set RUNNING=0
for %%r in (%OUT%\bench\log\*.run) do set /a RUNNING+=1
if %RUNNING% GTR 0 (
  ping -n 2 127.0.0.1 >nul
  goto :bench_wait
)
exit /b 0

rem LLVM_BIN := folder LLVM_TRY when its clang-cl reports clang 23 or newer (the sources need 23.1.7,
rem which tools\format.ps1 pins). The caller sets LLVM_TRY: call would expand the % in an argument again.
rem Each folder is probed once (LLVM_SEEN_1 to LLVM_SEEN_<LLVM_SEEN>, whole names). The rejected ones go to
rem LLVM_SKIPPED for the error message, for example
rem "clang 19.1.5 in C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Tools\Llvm\x64\bin".
rem Toolchain folders with "!" in their names are not supported. Delayed expansion drops the "!" from
rem for and percent variables, so C:\SDK!23\bin is looked up as C:\SDK23\bin, and that folder's clang-cl
rem still has to pass the version check.
:llvm_candidate
rem CC is made from %LLVM_BIN% below, which drops a "!" (!IW_LLVM! kept it), so test the folder under the
rem name CC will use: otherwise IW_LLVM=C:\SDK!23\bin passes with clang 23 and CC runs C:\SDK23\bin\clang-cl.exe.
set "LLVM_TRY=%LLVM_TRY%"
if not defined LLVM_TRY exit /b 0
rem Drop one trailing \, but not from a drive root: C: alone means the current folder of drive C.
if "!LLVM_TRY:~-1!"=="\" if not "!LLVM_TRY:~-2!"==":\" set "LLVM_TRY=!LLVM_TRY:~0,-1!"
if "!LLVM_TRY:~-1!"=="\" (set "LLVM_EXE=!LLVM_TRY!clang-cl.exe") else set "LLVM_EXE=!LLVM_TRY!\clang-cl.exe"
if not exist "!LLVM_EXE!" exit /b 0
for /l %%n in (1,1,%LLVM_SEEN%) do if /i "!LLVM_SEEN_%%n!"=="!LLVM_TRY!" exit /b 0
set /a LLVM_SEEN+=1
set "LLVM_SEEN_%LLVM_SEEN%=!LLVM_TRY!"
set LLVM_VERSION=
set LLVM_FAILED=
rem clang-cl runs in this script's own process, by its full path. Under for /f it would run in a new
rem cmd /c, where an AutoRun command can print lines first or change the folder. Its output goes to a new
rem folder under build: another build in this worktree can probe at the same time, and mkdir fails when
rem the folder already exists.
set LLVM_DIR=
for /l %%n in (1,1,50) do if not defined LLVM_DIR (
  set "LLVM_NEXT=build\clang-probe-!RANDOM!"
  mkdir "!LLVM_NEXT!" 2>nul && set "LLVM_DIR=!LLVM_NEXT!"
)
if not defined LLVM_DIR (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, no folder under build to probe !LLVM_TRY!"
  exit /b 0
)
rem || sees any nonzero exit code, a negative one from a crash included ("if errorlevel 1" misses those),
rem however the output ends.
"!LLVM_EXE!" --version >"!LLVM_DIR!\version.txt" 2>nul <nul || set LLVM_FAILED=1
rem The first line with "clang version " in it: a wrapper can print other lines first.
if not defined LLVM_FAILED for /f "usebackq delims=" %%l in ("!LLVM_DIR!\version.txt") do (
  set "LLVM_LINE=%%l"
  if not defined LLVM_VERSION if not "!LLVM_LINE:clang version =!"=="!LLVM_LINE!" set "LLVM_VERSION=!LLVM_LINE:*clang version =!"
)
rmdir /s /q "!LLVM_DIR!" 2>nul
set LLVM_MAJOR=
if defined LLVM_VERSION for /f "tokens=1" %%v in ("!LLVM_VERSION!") do set "LLVM_VERSION=%%v"
if defined LLVM_VERSION for /f "delims=." %%m in ("!LLVM_VERSION!") do set "LLVM_MAJOR=%%m"
rem for /f skips leading delimiters, so ".23.1" would give the major 23.
if defined LLVM_MAJOR if "!LLVM_VERSION:~0,1!"=="." set LLVM_MAJOR=
rem The major has to read back as the same number: set /a would make "19+4" 23.
set LLVM_NUM=
if defined LLVM_MAJOR set /a "LLVM_NUM=!LLVM_MAJOR!" 2>nul
if not "!LLVM_NUM!"=="!LLVM_MAJOR!" set LLVM_NUM=
if defined LLVM_FAILED (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, clang-cl --version failed in !LLVM_TRY!"
) else if not defined LLVM_NUM (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, no clang version from clang-cl in !LLVM_TRY!"
) else if !LLVM_NUM! GEQ 23 (
  set "LLVM_BIN=!LLVM_TRY!"
) else (
  set "LLVM_SKIPPED=!LLVM_SKIPPED!, clang !LLVM_VERSION! in !LLVM_TRY!"
)
exit /b 0
