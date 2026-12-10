# vtref.py <rtti name fragment> ... : find vtables for RTTI classes whose mangled name contains the fragment,
# then the .text functions that lea/mov the vtable (constructors, usually) and their callers.
import sys, struct, bisect
exec(open('xref.py').read().split("if sys.argv[1]=='dis':")[0])
IMAGE = struct.unpack('<Q', d[pe + 24 + 24:pe + 24 + 32])[0]
pdata = [s for s in secs if s[0] == b'.pdata'][0]
funcs = sorted((b, e) for b, e, u in (struct.unpack('<III', d[o:o + 12]) for o in range(pdata[3], pdata[3] + pdata[2], 12)) if b)
starts = [f[0] for f in funcs]
def func_of(rva):
    i = bisect.bisect_right(starts, rva) - 1
    return funcs[i] if i >= 0 and funcs[i][0] <= rva < funcs[i][1] else None
_, tva, tvs, tra, trs = text
code = d[tra:tra + trs]
rdata = [s for s in secs if s[0] == b'.rdata'][0]
def ripref_sites(target):
    out = []
    for j in range(len(code) - 7):
        if code[j] in (0x48, 0x4c) and code[j + 1] in (0x8d, 0x8b) and (code[j + 2] & 0xc7) == 0x05:
            if tva + j + 7 + struct.unpack('<i', code[j + 3:j + 7])[0] == target: out.append(tva + j)
    return out
def calls_to(target):
    out = []; j = code.find(b'\xe8')
    while j >= 0:
        if tva + j + 5 + struct.unpack('<i', code[j + 1:j + 5])[0] == target: out.append(tva + j)
        j = code.find(b'\xe8', j + 1)
    return out
for frag in sys.argv[1:]:
    i = d.find(b'.?A')
    names = []
    while i >= 0:
        e = d.find(b'@@', i)
        n = d[i:e + 2]
        if frag.encode() in n and len(n) < 200: names.append((i, n))
        i = d.find(b'.?A', i + 3)
    for off, n in names:
        td = off2rva(off - 16)
        # COL: sig(1) off cdoff tdrva hierrva selfrva
        tdb = struct.pack('<I', td)
        cols = []
        k = d.find(tdb)
        while k >= 0:
            if k >= 12 and struct.unpack('<I', d[k - 12:k - 8])[0] == 1:
                cols.append(off2rva(k - 12))
            k = d.find(tdb, k + 1)
        for col in cols:
            vts = []
            pb = struct.pack('<Q', IMAGE + col)
            k = d.find(pb)
            while k >= 0:
                vts.append(off2rva(k) + 8); k = d.find(pb, k + 1)
            for vt in vts:
                first = [struct.unpack('<Q', d[rva2off(vt) + 8 * q:rva2off(vt) + 8 * q + 8])[0] - IMAGE for q in range(6)]
                print('%s vtable %x  slots %s' % (n.decode(), vt, ' '.join('%x' % f for f in first)))
                for s in ripref_sites(vt):
                    f = func_of(s)
                    print('   ref %x in func %s' % (s, '%x' % f[0] if f else '?'))
                    if f and '--callers' in sys.argv:
                        for c in calls_to(f[0])[:8]:
                            g = func_of(c); print('      called from %x (func %s)' % (c, '%x' % g[0] if g else '?'))
