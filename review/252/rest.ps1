param([ValidateRange(1,2147483647)][int]$Pairs=6)
$ErrorActionPreference='Stop'
$out=$PSScriptRoot; $root=(Get-Item "$out\..\..\..").FullName
$main="$out\..\ime252v2\base\build\release\gallery.exe"
$exe=@{B="$root\build\release\gallery.exe"}
$csv="$out\rest.csv"
function Expected-Phases($show,$route) {
  switch ("$show/$route") {
    '1/noedit' { 'normal' }
    '1/focus' { 'focused' }
    {$_ -in '2/noedit','7/noedit'} { 'minimized','restored' }
    default { throw "Unknown show/route $_" }
  }
}
$done=@{}
$accepted=@()
if(Test-Path $csv){
  $groups=Import-Csv $csv | Group-Object -Property { "$($_.pair)/$($_.show)/$($_.backend)/$($_.route)/$($_.side)" }
  foreach($group in $groups){
    $r=$group.Group[0]
    if($r.pair -notmatch '^[1-9][0-9]*$' -or $r.backend -notin 'D3D11','CPU' -or $r.side -notin 'A','B'){throw "Invalid saved launch $($group.Name)"}
    $expected=(Expected-Phases $r.show $r.route) -join ','
    $actual=$group.Group.phase -join ','
    # Older observers appended each phase separately; a lone iconic snapshot needs a fresh pair of snapshots.
    if($actual -eq 'minimized' -and $expected -eq 'minimized,restored'){continue}
    if($actual -ne $expected){throw "Invalid saved phases for $($group.Name): $actual (expected $expected)"}
    $done[$group.Name]=$true
    $accepted+=$group.Group
  }
}
foreach($i in 1..$Pairs) {
  foreach($cfg in '1/noedit','2/noedit','7/noedit','1/focus') {
    $show,$route=$cfg.Split('/')
    $exe.A=if($show -eq '1'){$main}else{"$out\before.exe"}
    foreach($backend in 'D3D11','CPU') {
      $order=if($i%2){'A','B'}else{'B','A'}
      foreach($b in $order) {
        $key="$i/$show/$backend/$route/$b"; if($done.ContainsKey($key)){continue}
        for($try=1;;$try++) {
          $mutex=[Threading.Mutex]::new($false,'Local\inkwell-test-occlusion')
          try {
            try {$null=$mutex.WaitOne()} catch [Threading.AbandonedMutexException] {}
            try {$rows=& "$out\rest.exe" $exe[$b] $show $backend $route} finally {$mutex.ReleaseMutex()}
          } finally {$mutex.Dispose()}
          if(!$LASTEXITCODE){break}
          Write-Host "Rejected $key attempt $try status $LASTEXITCODE"
          if($try -ge 5 -or $LASTEXITCODE -notin 7,8,9){throw "No verified gallery: $key"}
        }
        $launch=@(foreach($row in $rows) {
          $phase,$mask,$gpu,$private,$pws,$ws=$row.Split(',')
          if($row -notmatch '^[a-z]+,(?:[0-9]|1[0-5]),[01],[0-9]+,[0-9]+,[0-9]+$'){throw "Malformed observation for $key"}
          if(($backend -eq 'CPU' -and $gpu -ne '0') -or ($phase -ne 'minimized' -and $backend -eq 'D3D11' -and $gpu -ne '1')){throw "Wrong backend $key"}
          [pscustomobject]@{pair=$i;show=$show;backend=$backend;route=$route;side=$b;phase=$phase;mask=$mask;
            private=$private;privateWS=$pws;WS=$ws;attempt=$try}
        })
        if(($launch.phase -join ',') -ne ((Expected-Phases $show $route) -join ',')){throw "Missing or unexpected observer phase for $key"}
        # Publish one whole launch or none, even if the script is stopped during the CSV write.
        $accepted+=$launch
        $accepted | Export-Csv "$csv.new" -NoTypeInformation
        if([IO.File]::Exists($csv)){[IO.File]::Replace("$csv.new",$csv,[NullString]::Value)}
        else{[IO.File]::Move("$csv.new",$csv)}
      }
    }
  }
}
