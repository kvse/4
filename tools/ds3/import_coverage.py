# SPDX-License-Identifier: GPL-2.0-or-later
# DS3 host-import coverage of this runtime: NIDs computed from the runtime's export names and the GPU layer's
# LIB_FUNCTION NIDs, matched against the imports of eboot.bin, libc.prx and libSceFios2.prx.
# usage: python3 -I tools/ds3/import_coverage.py <game folder> [kvse/3 checkout, default tools/recomp]
#        writes missing.txt (library, NID or known name) next to this script.
import sys, re, glob, hashlib, base64, collections
import os
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.insert(0, os.path.join(sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'tools', 'recomp'), 'ds3'))
import imports as I
KEY = bytes.fromhex('518D64A635DED8C1E6B039B1C3E55230')
def nid(name):
    return base64.b64encode(hashlib.sha1(name.encode() + KEY).digest()[:8][::-1]).decode()[:11].replace('/', '-')
names = set()
for f in glob.glob(ROOT + '/src/*.c') + glob.glob(ROOT + '/gpu/**/*.c*', recursive=True):
    t = open(f, errors='ignore').read()
    for tab in re.findall(r'RuntimeExport\s+\w+\[\]\s*=\s*\{(.*?)\n\};', t, re.S):
        names |= set(re.findall(r'\{\s*"([^"]+)"\s*,', tab))
have = {nid(n): n for n in names}
# NIDs the runtime matches as literal scoped strings ("NID#lib#mod"), not through an export name.
for f in glob.glob(ROOT + '/src/*.c') + glob.glob(ROOT + '/src/*.inc') + glob.glob(ROOT + '/gpu/shim/**/*.c*', recursive=True) + glob.glob(ROOT + '/cpu/*'):
    for n in re.findall(r'"([A-Za-z0-9+-]{11})#[A-Za-z0-9+-]{1,2}#[A-Za-z0-9+-]{1,2}"', open(f, errors='ignore').read()):
        have.setdefault(n, 'scoped')
# src/runtime_ds3.c matches bare NIDs.
for n in re.findall(r'\{"([A-Za-z0-9+-]{11})",', open(ROOT + '/src/runtime_ds3.c').read()):
    have.setdefault(n, 'runtime_ds3')
gpu_cm = open(ROOT + '/gpu/CMakeLists.txt').read()
for f in set(re.findall(r'(shadps4/core/libraries/[^\s)]+\.cpp)', gpu_cm)):
    for g in glob.glob(ROOT + '/gpu/' + f):
      for n in re.findall(r'LIB_FUNCTION\("([^"]+)"', open(g, errors='ignore').read()):
        have.setdefault(n, 'gpu:' + f.split('/')[-1])
known = dict(re.findall(r'\{"([^"#]+)#[^"]*","([^"]+)"\}', open(ROOT + '/src/import_names.inc').read()))
def imports_of(path):
    f, ph, data = I.load(path)
    dl, _ = I.seg(f, ph, data, 0x61000000)
    dp = [x for x in ph if x[0] == 2][0]; dlp = [x for x in ph if x[0] == 0x61000000][0]
    dyn = dl[dp[2] - dlp[2]:dp[2] - dlp[2] + dp[5]]
    import struct
    tags = {}; libs = []
    for i in range(0, len(dyn), 16):
        t, v = struct.unpack_from('<qQ', dyn, i)
        if t in (0x61000015, 0x61000049): libs.append(v)
        else: tags[t] = v
    st = dl[tags[0x61000035]:tags[0x61000035] + tags[0x61000037]]
    s = lambda o: st[o:st.index(b'\0', o)].decode()
    libid = {(v >> 48) & 0xffff: s(v & 0xffffffff) for v in libs}
    A = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-"
    out = set()
    for i in range(tags[0x61000039], tags[0x61000039] + tags[0x6100003f], 24):
        name, info, other, shndx, val, size = struct.unpack_from('<IBBHQQ', dl, i)
        if shndx == 0 and name:
            p = s(name).split('#')
            if len(p) == 3:
                k = 0
                for ch in p[1]: k = k * 64 + A.index(ch)
                out.add((p[0], libid.get(k, p[1])))
    return out
G = sys.argv[1]
imp = set()
for m in ('eboot.bin', 'sce_module/libc.prx', 'sce_module/libSceFios2.prx'):
    imp |= imports_of(G + '/' + m)
host = {(n, l) for n, l in imp if l not in ('libc', 'libSceFios2')}
bylib = collections.defaultdict(lambda: [0, 0])
for n, l in host:
    bylib[l][0] += 1; bylib[l][1] += n in have
tot = len(host); cov = sum(n in have for n, l in host)
print(f'host imports {tot}, implemented by the runtime {cov} ({100*cov/tot:.0f}%), runtime export names {len(names)}')
print(f'{"library":28} {"DS3":>4} {"have":>5} {"missing":>8}')
for l, (a, b) in sorted(bylib.items(), key=lambda x: -(x[1][0] - x[1][1])):
    print(f'{l:28} {a:4} {b:5} {a-b:8}')
miss = sorted((l, known.get(n, n)) for n, l in host if n not in have)
open(os.path.join(os.path.dirname(__file__), 'missing.txt'), 'w').write('\n'.join(f'{l}\t{n}' for l, n in miss) + '\n')
