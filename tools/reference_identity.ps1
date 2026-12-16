# Only an exact match can extend the historical comparison series. Other binaries
# get content-addressed series ids even if the executable is renamed or copied.
function Get-ReferenceIdentity([string]$Path) {
  $file = Get-Item -LiteralPath $Path -ErrorAction Stop
  $hash = (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
  $id = if ($hash -eq '13399b761f37157df0cb4f16ae55c89a69e47d96cb491e57e819432e134382b8') {
    'reference file manager'
  } else { "reference-$hash" }
  $version = [string]$file.VersionInfo.FileVersion
  if (!$version) { $version = 'unversioned' }
  [ordered]@{ id = $id; sha256 = $hash; file_version = $version }
}
