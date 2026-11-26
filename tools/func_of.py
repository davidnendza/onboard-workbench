# func_of.py <rva> [...] : the function (from .pdata RUNTIME_FUNCTION entries) containing each rva, plus its callers
import sys, struct, bisect
exec(open('xref.py').read().split("if sys.argv[1]=='dis':")[0])
pdata = [s for s in secs if s[0] == b'.pdata'][0]
_, pva, pvs, pra, prs = pdata
funcs = []
for o in range(pra, pra + pvs, 12):
    b, e, u = struct.unpack('<III', d[o:o + 12])
    if b: funcs.append((b, e))
funcs.sort()
starts = [f[0] for f in funcs]
def func_of(rva):
    i = bisect.bisect_right(starts, rva) - 1
    while i >= 0:
        b, e = funcs[i]
        if b <= rva < e: return b, e
        i -= 1
        if rva - funcs[i][0] > 0x40000: break
    return None
_, va, vs, ra, rs = text
code = d[ra:ra + rs]
def callers(target):
    out = []
    j = code.find(b'\xe8')
    while j >= 0:
        if j + 5 <= len(code) and va + j + 5 + struct.unpack('<i', code[j + 1:j + 5])[0] == target:
            out.append(va + j)
        j = code.find(b'\xe8', j + 1)
    return out
for a in sys.argv[1:]:
    rva = int(a, 16); f = func_of(rva)
    print('rva %x in function %s' % (rva, '%x-%x' % f if f else '?'))
    if f and '--callers' not in sys.argv:
        for c in callers(f[0])[:12]:
            g = func_of(c)
            print('   called from %x (in %s)' % (c, '%x' % g[0] if g else '?'))
