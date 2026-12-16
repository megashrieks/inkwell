# Waits for a configuration's build lock for build.bat (Open-BuildLock in tools\build_jobs_lib.ps1): returns
# once -Path is free, printing that it waits while another build holds it; exits 1, naming the path, when
# it cannot be opened for another reason (a directory there, no access).
#   powershell -File tools\build_lock.ps1 -Path build\debug\build.lock
param([Parameter(Mandatory)][string]$Path)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'build_jobs_lib.ps1')
try { (Open-BuildLock $Path "waiting for another build in $(Split-Path -Parent $Path)").Dispose() }
catch { Write-Host "error: $($_.Exception.Message)"; exit 1 }
exit 0
