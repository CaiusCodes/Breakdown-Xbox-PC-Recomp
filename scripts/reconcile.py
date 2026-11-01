#!/usr/bin/env python3
"""reconcile.py: compare the TGP config [symbols]/[data] (xbe_symbols output) with XbSymbolDatabase's results.
Writes analysis/xbsdb/reconcile.md and analysis/xbsdb/fill.toml (XbSDB addresses for names xbe_symbols left at 0)."""
import re, sys, tomllib
cfg = tomllib.load(open(sys.argv[1] if len(sys.argv) > 1 else 'config/game.toml', 'rb'))
tgp = {**cfg.get('symbols', {}), **cfg.get('data', {})}
xs = {}
for l in open('analysis/xbsdb/symbols.txt'):
    lib, kind, name, addr = l.split()
    xs.setdefault(name, []).append((lib, kind, int(addr, 16)))
# name mapping: XbSDB spelling -> TGP spelling
def tgp_name(n):
    n = re.sub(r'_\d+$', '', n) if n.startswith('D3DDevice_BeginPush_') else n
    m = {'D3D_g_pDevice': 'D3D_pDevice', 'D3D_g_RenderState': 'D3D_RenderState', 'D3D_g_Stream': 'D3D_Streams',
         'D3D_g_DeferredTextureState': 'D3D_DeferredTextureState', 'D3D_g_DirtyFlags': 'D3D_DirtyFlags',
         'D3D_g_Device': 'D3D_Device', 'D3D_g_IndexData': 'D3D_IndexData'}
    if n in m: return m[n]
    n = re.sub(r'^CDirectSound_', 'IDirectSound_', n) if ('IDirectSound_' + n[13:]) in tgp else n
    n = re.sub(r'^CDirectSoundBuffer_', 'IDirectSoundBuffer_', n) if ('IDirectSoundBuffer_' + n[19:]) in tgp else n
    return n
mapped = {}
for n, v in xs.items():
    mapped.setdefault(tgp_name(n), []).extend((n, *e) for e in v)
agree, disagree, filled, tgp_only, missing, xs_only = [], [], [], [], [], []
for n, v in sorted(tgp.items()):
    xa = sorted({e[3] for e in mapped.get(n, [])})
    if v and xa:
        (agree if v in xa else disagree).append((n, v, xa))
    elif v: tgp_only.append((n, v))
    elif xa: filled.append((n, xa))
    else: missing.append(n)
for n in sorted(mapped):
    if n not in tgp: xs_only.append((n, sorted({e[3] for e in mapped[n]})))
h = lambda a: f'0x{a:06X}'
o = ['# XbSymbolDatabase vs xbe_symbols (5849 signatures used as a proxy) on Breakdown default.xbe', '',
     f'agree {len(agree)}, DISAGREE {len(disagree)}, filled from XbSDB {len(filled)}, found only by xbe_symbols {len(tgp_only)}, '
     f'found by neither {len(missing)}, XbSDB names TGP does not use {len(xs_only)}', '', '## Disagree (must be resolved by hand)']
o += [f'- {n}: xbe_symbols {h(v)}, XbSDB {", ".join(map(h, xa))}' for n, v, xa in disagree]
o += ['', '## Filled from XbSDB (needs validation)'] + [f'- {n}: {", ".join(map(h, xa))}{"  AMBIGUOUS" if len(xa) > 1 else ""}' for n, xa in filled]
o += ['', '## Found only by xbe_symbols (needs validation)'] + [f'- {n}: {h(v)}' for n, v in tgp_only]
o += ['', '## Found by neither'] + [f'- {n}' for n in missing]
o += ['', '## Agree'] + [f'- {n}: {h(v)}' for n, v, _ in agree]
o += ['', '## XbSDB names the TGP runtime does not reference'] + [f'- {n}: {", ".join(map(h, xa))}' for n, xa in xs_only]
open('analysis/xbsdb/reconcile.md', 'w').write('\n'.join(o) + '\n')
open('analysis/xbsdb/fill.toml', 'w').write(''.join(f'{n} = {h(xa[0])}\n' for n, xa in filled if len(xa) == 1))
print(o[2]); print('\n'.join(o[4:4 + len(disagree)]))
