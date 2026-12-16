import sys,re
for f in sys.argv[1:]:
    t=open(f,encoding='utf-8').read()
    print("=====",f)
    # print non-code prose and declaration blocks; skip example blocks
    parts=re.split(r'(```cpp\n.*?```)',t,flags=re.S)
    for p in parts:
        if p.startswith('```cpp'):
            body=p[7:-3]
            if body.lstrip().startswith('#include'): continue
            if body.lstrip().startswith('// ') and 'member' in body.split('\n')[0]: continue
            print(body.rstrip())
        else:
            s=p.strip().replace('Example:','').strip()
            if s: print('>>',s)
