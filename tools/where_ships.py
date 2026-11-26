# where_ships.py : every Ship Workbench block's vehicle (id, rigid body position) and every edit_grid named refit_*
# (address, name, position, size) - to see which box a respawn used.
import sys, struct, array
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import ctypes
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]
pe = struct.unpack('<I', read(base + 0x3c, 4))[0]; size = struct.unpack('<I', read(base + pe + 0x50, 4))[0]
img = b''.join(read(base + o, min(1 << 24, size - o)) for o in range(0, size, 1 << 24))
def q(a): return struct.unpack('<Q', read(a, 8))[0]
def d32(a): return struct.unpack('<I', read(a, 4))[0]
def vtable(name):
    i = img.find(('.?AU' + name + '@@\0').encode()); td = i - 16; j = img.find(struct.pack('<I', td))
    while j >= 0:
        if struct.unpack('<I', img[j - 12:j - 8])[0] == 1:
            k = img.find(struct.pack('<Q', base + j - 12))
            if k >= 0: return base + k + 8
        j = img.find(struct.pack('<I', td), j + 1)
vb = vtable('c_scene_vehicle_component_basic'); vg = vtable('c_scene_object_edit_grid')
for a, data, typ in chunks():
    if typ != 0x20000: continue
    n = len(data) // 8; arr = array.array('Q'); arr.frombytes(data[:n * 8])
    for i, v in enumerate(arr):
        c = a + i * 8
        try:
            if v == vb:
                df = q(c + 0x58)
                if d32(df + 0x290) == 20 and read(q(df + 0x288), 20) == b'refit_ship_workbench':
                    body = q(c + 0x28); vid = d32(body + 0x264); wrap = q(body + 0x718)
                    pos = struct.unpack('<3d', read(q(wrap + 0xb8) + 0x70, 24)) if wrap else None
                    grid = struct.unpack('<3d', read(body + 0xc40 + 96, 24))
                    print('block vid', vid, 'rb pos', pos and tuple(round(x, 1) for x in pos), 'grid origin', tuple(round(x, 1) for x in grid))
            elif v == vg:
                ln = d32(c + 0x118)
                if 0 < ln < 40:
                    nm = read(q(c + 0x110), ln)
                    if nm.startswith(b'refit_'):
                        m = struct.unpack('<16d', read(c + 8, 128)); sz = struct.unpack('<3f', read(c + 0x200, 12))
                        print('box', hex(c), nm.decode(), 'pos', tuple(round(x, 1) for x in m[12:15]), 'size', tuple(round(x, 1) for x in sz))
        except Exception:
            pass
