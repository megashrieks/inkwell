Add-Type -AssemblyName System.Drawing, System.Windows.Forms
Add-Type @"
using System; using System.Runtime.InteropServices;
public class W { [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
[DllImport("user32.dll")] public static extern bool SetProcessDPIAware(); [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
public struct RECT { public int L, T, R, B; } }
"@
[W]::SetProcessDPIAware() | Out-Null
function Shot($exe, $folder, $png, $keys) {
  $p = Start-Process $exe -ArgumentList @('--fresh', $folder) -PassThru
  for ($i = 0; $i -lt 50 -and $p.MainWindowHandle -eq 0; $i++) { Start-Sleep -Milliseconds 200; $p.Refresh() }
  Start-Sleep -Milliseconds 1500
  $h = $p.MainWindowHandle
  [W]::SetForegroundWindow($h) | Out-Null
  Start-Sleep -Milliseconds 300
  foreach ($k in $keys) { [System.Windows.Forms.SendKeys]::SendWait($k); Start-Sleep -Milliseconds 150 }
  Start-Sleep -Milliseconds 800
  $r = New-Object W+RECT; [W]::GetWindowRect($h, [ref]$r) | Out-Null
  $bmp = New-Object System.Drawing.Bitmap ($r.R - $r.L), ($r.B - $r.T)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $dc = $g.GetHdc(); [W]::PrintWindow($h, $dc, 2) | Out-Null; $g.ReleaseHdc($dc)
  $bmp.Save($png); $g.Dispose(); $bmp.Dispose()
  Stop-Process -Id $p.Id
  "$png $($r.R - $r.L)x$($r.B - $r.T)"
}
$a = '.\build\artifacts'
Shot "$a\new\files.exe" "$env:TEMP\iw-files-shot" "$a\files-table-after.png" @('{DOWN}', '{DOWN}', '+{DOWN}', '+{DOWN}', '+{DOWN}')
Shot "$a\base\files.exe" "$env:TEMP\iw-files-shot" "$a\files-table-before.png" @('{DOWN}', '{DOWN}', '+{DOWN}', '+{DOWN}', '+{DOWN}')
Shot "$a\new\files.exe" "$env:TEMP\iw-fs-bench\files-100000" "$a\files-table-100k-after.png" @('{END}')


