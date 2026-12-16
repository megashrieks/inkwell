# Clipboard interop check on Windows: the platform layer against other implementations of the same
# formats (Windows PowerShell's Set-Clipboard -AsHtml and -Path, .NET WinForms images and custom
# formats). Runs build\<config>\platform_demo.exe --copy / --paste and compares. Overwrites the
# clipboard; the text on it is restored at the end.
#
#   tools\clipboard_interop.ps1                 debug build
#   tools\clipboard_interop.ps1 -Config release
param([string]$Config = 'debug')
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$demo = Join-Path $root "build\$Config\platform_demo.exe"
if (-not (Test-Path $demo)) { throw "$demo not found (build first)" }
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8  # the demo prints UTF-8

# Windows PowerShell (STA, WinForms) plays the other app. Scripts go in encoded (no quoting
# trouble) and results come back as base64 UTF-8 (no console code page trouble).
function Other([string]$script) {
  $full = "Add-Type -AssemblyName System.Windows.Forms, System.Drawing`n" +
          "`$r = & { $script }`n" +
          "[Convert]::ToBase64String([System.Text.Encoding]::UTF8.GetBytes([string](`$r -join [char]10)))"
  $enc = [Convert]::ToBase64String([System.Text.Encoding]::Unicode.GetBytes($full))
  $out = & powershell.exe -NoProfile -STA -EncodedCommand $enc
  if ($LASTEXITCODE) { throw "powershell failed: $out" }
  return [System.Text.Encoding]::UTF8.GetString([Convert]::FromBase64String(($out -join '').Trim()))
}
function Demo([string[]]$demoArgs) {
  $out = & $demo @demoArgs 2>&1
  if ($LASTEXITCODE) { throw "platform_demo $demoArgs failed: $out" }
  return ($out | Out-String)
}
$failures = 0
function Check([string]$name, [bool]$ok, [string]$detail = '') {
  if ($ok) { Write-Host "ok    $name" } else { Write-Host "FAIL  $name`n$detail"; $script:failures++ }
}
$e = [char]0xE9
$nihon = "$([char]0x65E5)$([char]0x672C)"
$smile = [char]::ConvertFromUtf32(0x1F600)

$saved = Other 'Get-Clipboard -Raw'
try {
  # 1. HTML written by Set-Clipboard -AsHtml (its own CF_HTML envelope), read by the demo. ASCII
  # only: Windows PowerShell writes it in the ANSI code page, not UTF-8 (its bug, not ours).
  Other 'Set-Clipboard -AsHtml -Value "<p>caf&eacute; <b>bold</b></p>"' | Out-Null
  $out = Demo '--paste'
  Check 'html written by Set-Clipboard -AsHtml' ($out.Contains('html: <p>caf&eacute; <b>bold</b></p>')) $out

  # 2. The demo's copy read by .NET: text with CRLF, CF_HTML with byte offsets, the custom format.
  Demo '--copy' | Out-Null
  $text = Other '[System.Windows.Forms.Clipboard]::GetText()'
  Check 'text read by .NET (CRLF)' ($text -ceq "inkwell platform demo: caf$e $nihon $smile`r`nsecond line") $text
  # The raw bytes: .NET Framework decodes "HTML Format" with the ANSI code page.
  $frag = Other @'
Add-Type -TypeDefinition "
using System; using System.Runtime.InteropServices;
public static class RawClip {
  [DllImport(`"user32.dll`")] static extern bool OpenClipboard(IntPtr h);
  [DllImport(`"user32.dll`")] static extern bool CloseClipboard();
  [DllImport(`"user32.dll`")] static extern IntPtr GetClipboardData(uint f);
  [DllImport(`"user32.dll`", CharSet = CharSet.Unicode)] static extern uint RegisterClipboardFormat(string n);
  [DllImport(`"kernel32.dll`")] static extern IntPtr GlobalLock(IntPtr h);
  [DllImport(`"kernel32.dll`")] static extern bool GlobalUnlock(IntPtr h);
  [DllImport(`"kernel32.dll`")] static extern UIntPtr GlobalSize(IntPtr h);
  public static byte[] Get(string format) {
    if (!OpenClipboard(IntPtr.Zero)) return null;
    try {
      IntPtr h = GetClipboardData(RegisterClipboardFormat(format));
      if (h == IntPtr.Zero) return null;
      IntPtr p = GlobalLock(h);
      byte[] b = new byte[(int)GlobalSize(h)];
      Marshal.Copy(p, b, 0, b.Length);
      GlobalUnlock(h);
      return b;
    } finally { CloseClipboard(); }
  }
}"
$bytes = [RawClip]::Get('HTML Format')
$s = [System.Text.Encoding]::UTF8.GetString($bytes)
$sf = [int]([regex]::Match($s, 'StartFragment:(\d+)').Groups[1].Value)
$ef = [int]([regex]::Match($s, 'EndFragment:(\d+)').Groups[1].Value)
[System.Text.Encoding]::UTF8.GetString($bytes, $sf, $ef - $sf)
'@
  Check 'CF_HTML byte offsets read by .NET' ($frag -ceq "<p><b>inkwell</b> platform demo: <i>caf$e</i> $nihon $smile</p><ul><li>second line</li></ul>") $frag
  $custom = Other '$m = [System.Windows.Forms.Clipboard]::GetData("application/x-inkwell-demo"); [System.Text.Encoding]::UTF8.GetString($m.ToArray())'
  Check 'custom format read by .NET' ($custom -ceq '{"demo": "custom data"}') $custom

  # 3. The demo's PNG read by .NET as "PNG"; a .NET bitmap (DIB, no PNG) read by the demo as PNG.
  Demo '--copy-image' | Out-Null
  $png = Other '$m = [System.Windows.Forms.Clipboard]::GetData("PNG"); $img = [System.Drawing.Image]::FromStream($m); "{0}x{1}" -f $img.Width, $img.Height'
  Check 'PNG read by .NET' ($png -eq '64x48') $png
  Other '$b = New-Object System.Drawing.Bitmap 33, 21; $b.SetPixel(0, 0, [System.Drawing.Color]::Red); [System.Windows.Forms.Clipboard]::SetImage($b)' | Out-Null
  $out = Demo '--paste'
  Check 'bitmap from .NET (DIB) read as PNG' ($out -match 'png: \d+ bytes, 33 x 21') $out

  # 4. Files from Set-Clipboard -Path (CF_HDROP).
  $qRoot = $root.Replace("'", "''")
  Other "Set-Clipboard -Path '$qRoot\build.bat', '$qRoot\build.sh', '$qRoot\tools'" | Out-Null
  $out = Demo '--paste'
  Check 'files written by Set-Clipboard -Path' ($out.Contains("file: $root\build.bat") -and $out.Contains("file: $root\tools")) $out
} finally {
  if ($saved) {
    $b64 = [Convert]::ToBase64String([System.Text.Encoding]::UTF8.GetBytes($saved))
    Other "Set-Clipboard -Value ([System.Text.Encoding]::UTF8.GetString([Convert]::FromBase64String('$b64')))" | Out-Null
  }
}
if ($failures) { throw "$failures clipboard interop check(s) failed" }
'clipboard interop: all checks passed'
