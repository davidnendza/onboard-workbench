# comps.py : one heap pass counting every c_scene_vehicle_component_* instance and sampling its definition id
# (component +0x58 -> definition, definition +0x288 = {char* id, u32 len}). Shows which part types get which class.
import sys, struct, array, re, collections
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import ctypes
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]
pe = struct.unpack('<I', read(base + 0x3c, 4))[0]; size = struct.unpack('<I', read(base + pe + 0x50, 4))[0]
img = b''.join(read(base + o, min(1 << 24, size - o)) for o in range(0, size, 1 << 24))
vt2cls = {}
for m in re.finditer(rb'\.\?A[UV](c_scene_vehicle_component_[A-Za-z0-9_]+)@@', img):
    td = m.start() - 16
    j = img.find(struct.pack('<I', td))
    while j >= 0:
        if j >= 12 and struct.unpack('<I', img[j - 12:j - 8])[0] == 1:
            col = j - 12
            k = img.find(struct.pack('<Q', base + col))
            while k >= 0:
                vt2cls[base + k + 8] = m.group(1).decode()
                k = img.find(struct.pack('<Q', base + col), k + 1)
        j = img.find(struct.pack('<I', td), j + 1)
print(len(vt2cls), 'component vtables')
cnt = collections.Counter(); ids = collections.defaultdict(collections.Counter)
def q(a):
    try: return struct.unpack('<Q', read(a, 8))[0]
    except Exception: return 0
for a, data, typ in chunks():
    if typ != 0x20000: continue
    n = len(data) // 8; arr = array.array('Q'); arr.frombytes(data[:n * 8])
    for i, v in enumerate(arr):
        c = vt2cls.get(v)
        if not c: continue
        cnt[c] += 1
        if sum(ids[c].values()) < 40:
            d = q(a + i * 8 + 0x58)
            try:
                p = q(d + 0x288); ln = struct.unpack('<I', read(d + 0x290, 4))[0]
                ids[c][read(p, min(ln, 60)).decode(errors='replace') if 0 < ln < 200 else '?'] += 1
            except Exception: ids[c]['?'] += 1
for c, n in cnt.most_common():
    print('%5d %-45s %s' % (n, c, ', '.join('%s×%d' % kv for kv in ids[c].most_common(6))))
