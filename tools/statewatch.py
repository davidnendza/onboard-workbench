# statewatch.py <app_state_addr_hex> [seconds] : print the RTTI class of the current game state (app +0x350) whenever it changes
import sys, struct, time
app = int(sys.argv[1], 16); secs = float(sys.argv[2]) if len(sys.argv) > 2 else 180
sys.argv = ['x', 'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import ctypes
psapi = ctypes.WinDLL('psapi'); mods = (ctypes.c_ulonglong * 1)(); need = ctypes.c_ulong()
psapi.EnumProcessModules(h, mods, 8, ctypes.byref(need)); base = mods[0]
def q(a): return struct.unpack('<Q', read(a, 8))[0]
def d(a): return struct.unpack('<I', read(a, 4))[0]
def cls(obj):
    try:
        vt = q(obj); col = q(vt - 8); td = base + d(col + 12)
        return read(td + 16, 80).split(b'\0')[0].decode()
    except Exception as e: return '?'
last = None; t0 = time.time()
while time.time() - t0 < secs:
    try: cur = q(app + 0x350)
    except Exception: cur = -1
    name = cls(cur) if cur > 0 else str(cur)
    if name != last:
        print('%6.1fs app+0x350 = %x %s' % (time.time() - t0, cur, name), flush=True); last = name
    time.sleep(0.2)
