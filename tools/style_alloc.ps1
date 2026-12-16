# Run against each pinned tests.exe. Memo regressions exist only on the candidate.
param([string]$Tests = ".\build\release\tests.exe", [switch]$Memo)
$ErrorActionPreference = 'Stop'
$cases = @(
  'ui_perf_list_pointer_miss_and_burst'
  'ui_perf_budget_gallery_hover'
  'ui_perf_budget_gallery_steady_frames'
  'ui_perf_budget_list_work_is_independent_of_rows'
  'ui_list_offscreen_row_follows_theme'
  'ui_perf_budget_list_theme_rule_matches'
  'ui_perf_budget_list_row_text_layout'
  'ui_perf_budget_memory'
  'ui_style_memory_budget'
  'ui_style_theme_reuses_matching_across_rows'
)
if ($Memo) {
  $cases += @(
    'ui_style_memo_and_theme_share_keep_distinct_lifetimes'
    'ui_style_memo_alternating_classes'
    'ui_style_memo_bulk_restyles_share_row_matches'
    'ui_style_memo_partial_root_restyle_preserves_other_document'
    'ui_style_memo_collision_preserves_traversal_and_styles'
  )
}
$output = & $Tests @cases -v
$code = $LASTEXITCODE
$output
if ($code -ne 0) { throw "Style controls exited $code" }
$passed = @($output | ForEach-Object { if ($_ -match '^ok\s+[\d.]+ ms\s+(\S+)$') { $Matches[1] } })
$difference = Compare-Object $cases $passed
if ($difference) { throw "Unexpected style control selection: $($difference | Out-String)" }
