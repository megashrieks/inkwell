# Offline checkpoint/resume regression. No gallery, observer executable or desktop lock.
$ErrorActionPreference='Stop'
$dir=(New-Item -ItemType Directory -Force (Join-Path $PSScriptRoot ("..\..\build\artifacts\ime252-synthetic-"+[guid]::NewGuid()))).FullName
try {
  $script=Get-Content "$PSScriptRoot\rest.ps1" -Raw
  $script.Replace('rest.exe','synthetic.ps1').Replace('Local\inkwell-test-occlusion',('Local\ime252-synthetic-'+[guid]::NewGuid())) | Set-Content "$dir\rest.ps1"
  @'
param($exe,$show,$backend,$route)
$gpu=[int]($backend -eq 'D3D11')
if($show -in '2','7'){
  "minimized,0,$gpu,1,1,1"
  if(!(Test-Path "$PSScriptRoot\omit-restored")){"restored,15,$gpu,2,2,2"}
}else{
  $phase=if($route -eq 'focus'){'focused'}else{'normal'}
  "$phase,0,$gpu,3,3,3"
}
exit 0
'@ | Set-Content "$dir\synthetic.ps1"
  $csv="$dir\rest.csv"
  & "$dir\rest.ps1" -Pairs 1
  # Interrupt an old-format file halfway through one minimized launch.
  $partial=@(Import-Csv $csv | Where-Object { !($_.show -eq '2' -and $_.side -eq 'A' -and $_.backend -eq 'CPU' -and $_.phase -eq 'restored') })
  if($partial.Count -ne 23){throw 'Expected one missing restored snapshot'}
  $partial | Export-Csv $csv -NoTypeInformation
  $hash=(Get-FileHash $csv).Hash
  New-Item "$dir\omit-restored" -ItemType File | Out-Null
  try { & "$dir\rest.ps1" -Pairs 1; throw 'Incomplete observation accepted' }
  catch { if($_ -notmatch 'Missing or unexpected observer phase'){throw} }
  if((Get-FileHash $csv).Hash -ne $hash){throw 'Incomplete retry changed the saved evidence'}
  Remove-Item "$dir\omit-restored"
  & "$dir\rest.ps1" -Pairs 6
  $all=@(Import-Csv $csv)
  $launches=@($all | Group-Object pair,show,backend,route,side)
  $duplicates=@($all | Group-Object pair,show,backend,route,side,phase | Where-Object Count -ne 1)
  if($all.Count -ne 144 -or $launches.Count -ne 96 -or $duplicates.Count){throw 'Invalid resumed matrix'}
  $hash=(Get-FileHash $csv).Hash
  & "$dir\rest.ps1" -Pairs 6
  if((Get-FileHash $csv).Hash -ne $hash){throw 'Completed study changed on resume'}
  'Offline resume checks passed (synthetic rows only).'
} finally { Remove-Item -LiteralPath $dir -Recurse -Force }
