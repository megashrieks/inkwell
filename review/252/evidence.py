import csv, hashlib, re, statistics
from pathlib import Path

d = Path(__file__).parent
root = d.parents[2]
rows = list(csv.DictReader((d/'rest.csv').open()))
def read(name):
    b = (d/name).read_bytes()
    return b.decode('utf-16' if b.startswith(b'\xff\xfe') else 'utf-8-sig')
def suite(name):
    log = read('final-'+name+'.log')
    assert 'Gallery executable:' in log and 'passed.' in log
    return re.search(r'\d+ passed, 0 failed, \d+ skipped',log)[0]
red = read('red.log')
assert '0 passed, 6 failed' in red
gold = read('final-targeted.log')
assert '7 passed, 0 failed' in gold
def samples(xs, key):
    a,b=[{int(x['pair']):int(x[key])/(1<<20) for x in xs if x['side']==side} for side in 'AB']
    assert a.keys()==b.keys()==set(range(1,7))
    diff=[b[i]-a[i] for i in a]
    return f'{statistics.median(diff):+.3f} [{min(diff):+.3f}, {max(diff):+.3f}]'
def mask(xs,side):
    nums=[int(x['mask']) for x in xs if x['side']==side]
    assert len(nums)==6
    return ', '.join(f'{v.bit_count()}/4 ({nums.count(v)}/6)' for v in sorted(set(nums)))
text=['''### Review fixes: `ee3ee7e`

All five review findings addressed. **Negative control:** compiling the six regression cases against unchanged production code at `676544d` gave **0 passed, 6 failed**. The identical cases and the real-HIMC test pass on the fix. No rendering, layout or event-pump frame is inserted between a focus change and the key/composition. The tests count window frames to guard that boundary.

| Finding | What failed on 676544d | Fix and regression |
|---|---|---|
| Programmatic focus | First queued key found IMM still detached (0 instead of IACE_DEFAULT); the input received no preedit or result. | Publish the desired state on document focus changes, not just during a frame. A posted process key is read immediately after `ui.focus`; the focused field gets kana preedit and its converted result. Native association remains deferred until the existing idle/key-read paths. |
| Composing dialog removed | No CPS_CANCEL. The queued old result appended a character to the underlying field. | Cancel while the dying field still owns the preedit. Win32 discards results from that cancelled sequence until the next composition start. The test removes the dialog by reconciliation only, restores focus, sends the stale result, verifies an unchanged value, then commits a fresh composition. |
| Minimized first show | Both SW_SHOWMINIMIZED and SW_SHOWMINNOACTIVE left the context attached; restore changed the four-DLL mask from 0 to 15. | AppWindow publishes its actual initial editing state even without a render. Apply a pending disable before a minimized show. Two fresh desktop-child tests count the loaded DLLs after real restores. |
| IMM refuses a restore | Win32 recorded success, let the key through and did not retry. | Only a successful native return updates the confirmed association. A failed switch stays dirty without an idle timer. The transient-failure test holds the first read, checks there is no idle retry, then restores on the next read. Repeated failure does not spin on an unread key: ordinary keyboard input can continue in the last confirmed state and subsequent key reads still retry. The native test now requires a non-null original HIMC. |
| Candidate/query geometry | Tab moved document focus but the immediate candidate rectangle/query did not identify the new field. | Publish the new field's logical caret when focus/selection changes; continue correcting for layout/scroll in the frame. Click one field, press Tab to another below it, immediately send WM_IME_STARTCOMPOSITION and IMR_QUERYCHARPOSITION; check device/client and screen coordinates without a frame. |

#### Stock release gallery, fresh processes

Windows 11 Enterprise 26200, i7-1365U, AC, en-US. Same clang-cl 23.1.7 x86-64-v2 release flags and entry point. Six alternating launch pairs **per backend, show mode and route**. For normal launch and the focused route, A is the original matched main `8b5e98c`; for minimized modes A is the reviewed `676544d`. B is `ee3ee7e` throughout. The executable is uninstrumented on every side.

Four targets: **CoreMessaging.dll, CoreUIComponents.dll, wintypes.dll, CRYPTBASE.dll**. 4/4 means all four named modules, not just the same count of different DLLs. Minimized rows are sampled at 4 s while iconic. Restored rows are from the same PID 4 s after SW_RESTORE (verified not iconic). Normal and restored samples require observed foreground activation; focused textarea samples also require the OS caret in that HWND. No system-wide input injection. Deltas are paired B minus A in MiB, median [min, max]; private bytes are commit, private WS is resident, total WS includes shared pages.

| Show / route / phase | Backend | A DLLs (runs) | B DLLs (runs) | Private bytes delta | Private WS delta | Total WS delta |
|---|---|---|---|---:|---:|---:|''']
for show,route,phase,label in [('1','noedit','normal','Normal / overview'),('2','noedit','minimized','Show minimized / iconic'),
    ('2','noedit','restored','Show minimized / restored'),('7','noedit','minimized','Show minimized noactivate / iconic'),
    ('7','noedit','restored','Show minimized noactivate / restored'),('1','focus','focused','Normal / textarea focused')]:
    for backend in ['D3D11','CPU']:
        xs=[x for x in rows if (x['show'],x['route'],x['phase'],x['backend'])==(show,route,phase,backend)]
        text.append('| '+' | '.join([label,backend,mask(xs,'A'),mask(xs,'B'),*[samples(xs,k) for k in ('private','privateWS','WS')]])+' |')
assert len(rows)==144
attempts=sum(int(x['attempt'])-1 for x in rows if x['phase']!='minimized')
text.extend(['',f'96 accepted launches, 144 resting snapshots; {attempts} rejected launch attempts (foreground/caret preconditions), excluded from the pairs.', '',
    f'**Windows verification:** release {suite("release")}; debug (ASan + UBSan) {suite("debug")}. Both gallery CLI checks passed. Seven targeted native cases also passed. No live CJK service installed; the composition data is simulated on real HWNDs. Real IMM association, process memory, module loading and OS caret ownership are not simulated.',
    '', '**Linux/macOS:** not run. Shared document/text-input changes publish IME enable/caret at focus time and cancel preedit at field teardown. Verify programmatic focus, click/Tab candidate position and removing a composing field with XIM and Cocoa text input. The minimized-show branch, IMM retry and late-result filter are Win32-only. No change or new claim about #259 (cold-restore latency).',
    '', '<details><summary>Exact reproduction commands and stock-process observer</summary>', '',
    'In three separate disposable checkouts of `8b5e98c`, `676544d` and `ee3ee7e`, run `cmd /c "call build.bat release"`. In the final worktree use the existing study layout shown below: the A main release gallery lives under `build\\artifacts\\ime252v2\\base\\build\\release`, and the reviewed release gallery is copied to `build\\artifacts\\ime252-review\\before.exe`. Put the two files below in the latter study directory. From a Windows x64 developer prompt:',
    '', '```powershell','Set-Location build\\artifacts\\ime252-review',
    'clang-cl /nologo /std:c++20 /O2 /MT /W4 /WX /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN rest.cpp /Ferest.exe /link /SUBSYSTEM:CONSOLE user32.lib',
    'powershell -NoProfile -ExecutionPolicy Bypass -File .\\rest.ps1 -Pairs 6','```','',
    'From the final repository root, run `build\\release\\tests.exe platform_win32_ime_context_at_first_show platform_win32_ime_minimized platform_win32_ime_first_field platform_win32_ime_removed_dialog platform_win32_ime_refused_restore platform_win32_ime_tab_places -v`. To reproduce the red control, use a disposable `676544d` tree, replace **only** `tests\\test_platform_win32.cpp` with the final version, rebuild it, and select the same tests except the pre-existing real-context case.',
    '', 'SHA-256 of B gallery.exe: `'+hashlib.sha256((root/'build/release/gallery.exe').read_bytes()).hexdigest()+'`'])
for filename,language in [('rest.cpp','cpp'),('rest.ps1','powershell')]:
    text.extend(['',f'`{filename}`','','```'+language,(d/filename).read_text().rstrip(),'```'])
text.extend(['','</details>',''])
(d/'review-evidence.md').write_text('\n'.join(text),encoding='utf-8')
