# consoles.py [x0 z0 x1 z1] : list c_scene_object_interactable objects (id +0x110, target +0x240, label +0x258,
# position +0x68/+0x78), optionally only those whose position lies in the given x/z box, plus every refit_* one.
import sys, struct, array
box = [float(v) for v in sys.argv[1:5]] if len(sys.argv) >= 5 else None
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import ctypes
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]
pe = struct.unpack('<I', read(base + 0x3c, 4))[0]; size = struct.unpack('<I', read(base + pe + 0x50, 4))[0]
img = b''.join(read(base + o, min(1 << 24, size - o)) for o in range(0, size, 1 << 24))
def q(a): return struct.unpack('<Q', read(a, 8))[0]
def d32(a): return struct.unpack('<I', read(a, 4))[0]
def s(a, off):
    ln = d32(a + off + 8)
    return read(q(a + off), ln).decode(errors='replace') if 0 < ln < 80 else ''
i = img.find(b'.?AUc_scene_object_interactable@@\0'); td = i - 16; j = img.find(struct.pack('<I', td)); vt = None
while j >= 0 and vt is None:
    if struct.unpack('<I', img[j - 12:j - 8])[0] == 1:
        kk = img.find(struct.pack('<Q', base + j - 12))
        if kk >= 0: vt = base + kk + 8
    j = img.find(struct.pack('<I', td), j + 1)
for a, data, typ in chunks():
    if typ != 0x20000: continue
    n = len(data) // 8; arr = array.array('Q'); arr.frombytes(data[:n * 8])
    for x, v in enumerate(arr):
        if v != vt: continue
        c = a + x * 8
        try:
            p = struct.unpack('<3d', read(c + 0x68, 24)); idn = s(c, 0x110); tg = s(c, 0x240); lb = s(c, 0x258)
            inbox = box and box[0] <= p[0] <= box[2] and box[1] <= p[2] <= box[3]
            if inbox or idn.startswith('refit_') or tg.startswith('refit_'):
                print(hex(c), repr(idn), '->', repr(tg), repr(lb), 'type', d32(c + 0x26c), 'pos', tuple(round(t, 1) for t in p))
        except Exception:
            pass
