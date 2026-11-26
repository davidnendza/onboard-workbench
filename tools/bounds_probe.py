# bounds_probe.py : find the Ship Workbench block's vehicle body and print candidates for the vehicle's bounds:
# int32 triples that look like voxel min/max around the block's voxel, and float/double values in body-sized ranges.
import sys, struct, array, re
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import ctypes
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]
pe = struct.unpack('<I', read(base + 0x3c, 4))[0]; size = struct.unpack('<I', read(base + pe + 0x50, 4))[0]
img = b''.join(read(base + o, min(1 << 24, size - o)) for o in range(0, size, 1 << 24))
def q(a): return struct.unpack('<Q', read(a, 8))[0]
def d32(a): return struct.unpack('<I', read(a, 4))[0]
def cls_of(obj):
    try:
        vt = q(obj); col = q(vt - 8); return read(base + d32(col + 12) + 16, 90).split(b'\0')[0].decode()
    except Exception: return '?'
def vtable(name):
    i = img.find(('.?AU' + name + '@@\0').encode())
    if i < 0: i = img.find(('.?AV' + name + '@@\0').encode())
    td = i - 16; j = img.find(struct.pack('<I', td))
    while j >= 0:
        if struct.unpack('<I', img[j - 12:j - 8])[0] == 1:
            k = img.find(struct.pack('<Q', base + j - 12))
            if k >= 0: return base + k + 8
        j = img.find(struct.pack('<I', td), j + 1)
vt = vtable('c_scene_vehicle_component_basic')
hits = []
for a, data, typ in chunks():
    if typ != 0x20000: continue
    n = len(data) // 8; arr = array.array('Q'); arr.frombytes(data[:n * 8])
    for i, v in enumerate(arr):
        if v != vt: continue
        c = a + i * 8
        try:
            df = q(c + 0x58); p = q(df + 0x288); ln = d32(df + 0x290)
            if ln == 20 and read(p, 20) == b'refit_ship_workbench': hits.append(c)
        except Exception: pass
for c in hits:
    body = q(c + 0x28); vid = d32(body + 0x264); vox = struct.unpack('<3i', read(c + 0x18, 12))
    print('block', hex(c), 'voxel', vox, 'body', hex(body), cls_of(body), 'vid', vid)
    B = read(body, 0x2000)
    print(' int triples (min<=vox<=max candidates):')
    for o in range(0, len(B) - 24, 4):
        lo = struct.unpack_from('<3i', B, o); hi = struct.unpack_from('<3i', B, o + 12)
        if all(-200 < lo[k] <= vox[k] <= hi[k] < 200 for k in range(3)) and lo != hi:
            print('   +%#x min %s max %s' % (o, lo, hi))
    print(' float triples 3..120 m:')
    for o in range(0, len(B) - 12, 4):
        f = struct.unpack_from('<3f', B, o)
        if all(0.5 <= abs(x) <= 120 for x in f) and len(set(round(x, 3) for x in f)) > 1:
            print('   +%#x %s' % (o, tuple(round(x, 3) for x in f)))
