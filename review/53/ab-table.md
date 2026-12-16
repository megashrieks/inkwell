# #53 files details view on VirtualTable: interleaved A/B

before = 695c17a (app's own windowed details view), after = 95616c5 (VirtualTable). Release builds, Windows, 5 rounds,
order alternating per round. Folder: synthetic 100k files from `tools\mkfiles.ps1` (%TEMP%\iw-fs-bench\files-100000,
99,502 rows). Times in ms.

Reproduce:

```
git worktree add ..\files-base 695c17a; cd ..\files-base; build.bat release   # copy build\release\files.exe, tests.exe to build\artifacts\base
cd <this tree>; build.bat release                                           # copy to build\artifacts\new
copy review\53\ab.ps1 build\artifacts\; powershell -File build\artifacts\ab.ps1 -Rounds 5
```

Each round runs `files.exe --fresh --bench <json> --bench-folder <folder>` and `tests.exe files_bench_model_100k -v`
for both builds. Raw output is in `ab\`. `shot.ps1` takes the window captures (PrintWindow, synthetic folder only).
| measure (median of 5, interleaved) | before 695c17a | after | 
|---|---:|---:|
| startup process_to_shown | 47.30 | 41.44 |
| first rows of 100k folder | 63.57 | 60.63 |
| all rows of 100k folder | 86.79 | 84.57 |
| scroll frame median | 2.31 | 2.31 |
| scroll frame p90 | 7.98 | 8.22 |
| scroll frame max | 12.93 | 13.93 |
| filter keystroke median | 5.16 | 5.39 |
| filter keystroke p90 | 9.88 | 9.86 |
| filter keystroke max | 11.70 | 13.26 |
| private MB at end | 69.82 | 69.30 |
| peak working set MB | 74.77 | 75.14 |
| document elements | 574.00 | 588.00 |
| components | 78.00 | 61.00 |
| model: sort by size | 19.99 | 18.56 |
| model: sort by type | 32.52 | 34.24 |
| model: sort by name | 19.18 | 15.95 |
| model: select all | 0.33 | 0.40 |
| model: filter "r" (grows) | 5.38 | 5.66 |
| model: filter "re" (grows) | 2.14 | 1.66 |
| model: filter "rep" (grows) | 0.90 | 0.85 |
| model: filter "repo" (grows) | 0.36 | 0.39 |
| model: filter "repor" (grows) | 0.14 | 0.16 |
| model: filter "repo" (shrinks) | 5.41 | 4.71 |
| model: filter "rep" (shrinks) | 4.44 | 5.31 |
| model: filter "re" (shrinks) | 4.10 | 5.28 |
| model: filter "r" (shrinks) | 1.98 | 2.17 |
| model: filter "" (shrinks) | 0.44 | 0.81 |
| model: filter "zzqx" (no match) | 4.45 | 4.63 |
| model: filter "zzq" (no fuzzy) | 2.12 | 2.24 |
| model: cursor End | 0.06 | 0.07 |
