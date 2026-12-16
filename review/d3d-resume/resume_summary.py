from pathlib import Path
import statistics as st, json
root = Path(__file__).parent / 'resume-c6b8db9-fd7286d-10'
pairs = {app: [json.loads((root / f'{i}-{app}-pair.json').read_bytes()) for i in range(1,11)]
         for app in ('gallery', 'spike')}
def reports(app):
    return {s: [pair[s]['report'] for pair in pairs[app]] for s in ('main', 'fix')}
g, p = reports('gallery'), reports('spike')
rows=[]
def row(label, source, key):
    data = {s: [key(r) for r in source[s]] for s in g}
    vals = [f'{st.median(a):.3f} [{min(a):.3f}..{max(a):.3f}]' for a in data.values()]
    pair = [b-a for a,b in zip(data['main'],data['fix'])]
    rows.append(f'| {label} | {vals[0]} | {vals[1]} | {st.median(pair):+.3f} |')
row('First D3D frame, CPU wall', g, lambda r:r['gpu_first_frame']['total_ms'])
row('First submit, CPU wall', g, lambda r:r['gpu_first_frame']['submit_ms'])
row('Process to first completed GPU frame, wall', g, lambda r:r['startup_ms']['process_to_gpu_frame'])
for sec,title in [('theme_dark','Dark repaint'),('theme_light','Light repaint'),('list_scroll','List scroll')]:
    row(title + ', GPU',g,lambda r:r[sec]['gpu_ms']['median'])
for sec,title in [('popover_open','Popover open'),('popover_close','Popover close'),('popover_follow','Popover follow')]:
    row(title + ', CPU wall',g,lambda r:r[sec]['total_ms']['median'])
row('Spike 100k rects, GPU',p,lambda r:r['rects_full']['gpu_ms']['median'])
row('Spike hover, GPU',p,lambda r:r['rects_hover']['gpu_ms']['median'])
row('Spike text, GPU',p,lambda r:r['text_full']['gpu_ms']['median'])
print('\n'.join(rows))
for s in g:
    cpus=[pair[s]['cpu'] for series in pairs.values() for pair in series]
    print(s, 'cpu range',min(cpus),max(cpus),'quiet frames',[r['idle_after']['quiet_frames'] for r in g[s]], 'idle', [r['idle'] for r in g[s]])
    for sec in ['theme_dark','theme_light']:
        a=[r[sec]['gpu_ms']['median'] for r in g[s]]
        print(s,sec,'medians',a,'within-run minima',[r[sec]['gpu_ms']['min'] for r in g[s]])
if (root/'idle.csv').exists(): print((root/'idle.csv').read_text())
