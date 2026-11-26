# resize_box.py <box addr hex> <name> <x> <y> <z> : write a workbench area's float32 size (+0x200) after checking it is
# a c_scene_object_edit_grid whose +0x110 name is <name>. Experiment for "does the game honour a resized area".
import sys, struct, ctypes
addr = int(sys.argv[1], 16); name = sys.argv[2].encode(); size = [float(v) for v in sys.argv[3:6]]
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]
def q(a): return struct.unpack('<Q', read(a, 8))[0]
vt = q(addr); col = q(vt - 8); td = base + struct.unpack('<I', read(col + 12, 4))[0]
cls = read(td + 16, 60).split(b'\0')[0]
nm = read(q(addr + 0x110), struct.unpack('<I', read(addr + 0x118, 4))[0])
old = struct.unpack('<3f', read(addr + 0x200, 12))
print('class', cls, 'name', nm, 'size', old)
assert cls == b'.?AUc_scene_object_edit_grid@@' and nm == name, 'not our box'
hw = k.OpenProcess(0x0008 | 0x0020 | 0x0010 | 0x0400, False, pid)
buf = struct.pack('<3f', *size); n = ctypes.c_size_t()
k.WriteProcessMemory.argtypes = [w.HANDLE, ctypes.c_ulonglong, ctypes.c_char_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
ok = k.WriteProcessMemory(hw, addr + 0x200, buf, 12, ctypes.byref(n))
print('write', bool(ok), n.value, '->', struct.unpack('<3f', read(addr + 0x200, 12)))
