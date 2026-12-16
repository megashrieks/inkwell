@echo off
setlocal
rem fxc /Fh includes disassembly alongside the bytecode. Check the actual shipped shader.
set "temps="
for /f "tokens=2" %%n in ('findstr /r /x /c:"dcl_temps [0-9][0-9]*" "%~1"') do set "temps=%%n"
if not defined temps (
  echo error: missing dcl_temps declaration in %~1
  exit /b 1
)
if %temps% GTR %2 (
  echo error: %~1 declares %temps% temporary registers, budget %2
  exit /b 1
)
exit /b 0
