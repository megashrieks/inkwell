# Allocation controls for paired layout/paint measurements. Run this same script
# against each pinned checkout; only the candidate implements CSS table layout.
param(
  [Parameter(Mandatory)][string]$Root,
  [switch]$Table,
  [ValidateSet('release', 'debug')][string]$Config = 'release'
)
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path $Root).Path
$filters = @('ui_perf_budget_list_work_is_independent_of_rows', 'ui_perf_budget_gallery_steady_frames', 'ui_perf_budget_memory')
$expected = $filters
if ($Table) {
  $filters = @('ui_layout_table_', 'ui_paint_table_')
  $sources = 'test_ui_layout.cpp', 'test_ui_paint.cpp' | ForEach-Object { Join-Path "$Root\tests" $_ }
  $expected = @(Select-String -Path $sources -Pattern '^TEST\((ui_(?:layout|paint)_table_\w+)\)' |
    ForEach-Object { $_.Matches[0].Groups[1].Value })
  if (!$expected.Count) { throw 'No table controls declared in this checkout' }
}
$output = & "$Root\build\$Config\tests.exe" @filters -v
$status = $LASTEXITCODE
$output
if ($status -ne 0) { throw "Controls exited $status" }
# The runner includes every unselected test in its skipped count. Check that
# each requested case actually passed, not that every registered case ran.
$passed = @($output | ForEach-Object { if ($_ -match '^ok\s+[\d.]+ ms\s+(\w+)\s*$') { $Matches[1] } })
if (!$passed.Count -or (Compare-Object $expected $passed)) {
  throw "Expected $($expected.Count) named passes; got: $($passed -join ', ')"
}
