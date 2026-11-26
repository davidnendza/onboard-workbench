# Look for the ship <-> workbench link. Run from this folder with the game in a world, a ship with the Ship
# Workbench block spawned from a workbench. Read-only.
#   python -I link_probe.py dump  [x z]   dump the edit-grid objects at (x, z) (default: the Coastguard dock box)
#                                         and the block's vehicle bodies, and cross-search small ints between them
import sys, struct, math, ctypes, array
args = sys.argv[1:]
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]

def q(a):
    b = read(a, 8); return struct.unpack('<Q', b)[0] if len(b) == 8 else 0

def instances(vt_rva):
    vt = base + vt_rva; out = []
    for a, data, typ in chunks():
        if typ != 0x20000: continue
        n = len(data) // 8
        arr = array.array('Q'); arr.frombytes(data[:n * 8])
        i = arr.index(vt) if vt in arr else -1
        while i >= 0:
            out.append(a + i * 8)
            try: i = arr.index(vt, i + 1)
            except ValueError: i = -1
    return out

X, Z = (float(args[1]), float(args[2])) if len(args) >= 3 else (-27.8, -4.2)
grids = []
for g in instances(0xb0c390):
    m = struct.unpack('<16d', read(g + 8, 128))
    if math.hypot(m[12] - X, m[14] - Z) < 1.0:
        grids.append(g)
print('edit grids at', X, Z, ':', [hex(g) for g in grids])

blocks = []
for c in instances(0xb56ca0):
    d = q(c + 0x58)
    s = q(d + 0x288); ln = struct.unpack('<I', read(d + 0x290, 4))[0]
    if ln == 20 and read(s, 20) == b'refit_ship_workbench':
        body = q(c + 0x28)
        blocks.append((c, body, q(body + 0x718)))
print('blocks:', [(hex(c), hex(b), hex(w)) for c, b, w in blocks])

def ints(a, size):
    d = read(a, size); out = {}
    for o in range(0, len(d) - 3, 4):
        v = struct.unpack('<i', d[o:o + 4])[0]
        if 2 <= v < 100000: out.setdefault(v, []).append(o)
    return out

for g in grids:
    print('\n== edit grid', hex(g))
    d = read(g, 0x280)
    for o in range(0, len(d), 16):
        row = d[o:o + 16]
        print('+%03x' % o, row.hex(' '), ' i:', struct.unpack('<4i', row))
gi = {g: ints(g, 0x280) for g in grids}
for c, b, w in blocks:
    bi = ints(b, 0x1000)
    for g in grids:
        common = sorted(set(bi) & set(gi[g]))
        print('\nvehicle body %s (%s) vs grid %s: shared ints' % (hex(b), 'server' if w else 'client', hex(g)))
        for v in common[:40]:
            print('  %d (0x%x): body +%s  grid +%s' % (v, v, ','.join('%#x' % o for o in bi[v][:4]),
                                                   ','.join('%#x' % o for o in gi[g][v][:4])))
