$ErrorActionPreference='Stop'
$out=$PSScriptRoot; $root=(Get-Item "$out\..\..\..").FullName
$exe=@{A="$out\base\build\release\gallery.exe";B="$root\build\release\gallery.exe"}
$done=@()
if(Test-Path "$out\composed-matched.csv") {$done=@(Import-Csv "$out\composed-matched.csv" | ForEach-Object {"$($_.pair)/$($_.side)"})}
foreach($i in 0..8) {
  $order=if($i%2){'A','B'}else{'B','A'}
  foreach($b in $order) {
    if($done -contains "$i/$b"){continue}
    for($attempt=1;;$attempt++) {
      $line=& "$root\build\release\launch.exe" $exe[$b] --observe 4000 --idle 0 --show 1
      if($LASTEXITCODE){throw "DXGI launch failed $LASTEXITCODE"}
      if($line -notmatch '(?:^|\s)first=(-?[\d.]+)'){throw 'Missing compositor field'}
      $first=[double]$Matches[1]; if($first -ge 0){break}
      if($attempt -ge 3){throw 'Desktop has no first-frame sample'}
    }
    [pscustomobject]@{pair=$i;side=$b;first=$first;attempt=$attempt} | Export-Csv "$out\composed-matched.csv" -NoTypeInformation -Append
  }
}
