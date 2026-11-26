import sys, struct
addrs=[int(x,16) for x in sys.argv[1:]]
sys.argv=[sys.argv[0],'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import ctypes
psapi=ctypes.WinDLL('psapi'); mods=(ctypes.c_ulonglong*1)(); need=ctypes.c_ulong()
psapi.EnumProcessModules(h,mods,8,ctypes.byref(need)); base=mods[0]
print('exe base',hex(base))
def q(a): return struct.unpack('<Q',read(a,8))[0]
def d(a): return struct.unpack('<I',read(a,4))[0]
for vt in addrs:
    try:
        col=q(vt-8); td=base+d(col+12); name=read(td+16,120).split(b'\0')[0]
        print(hex(vt),'rva',hex(vt-base),name.decode(errors='replace'))
    except Exception as e: print(hex(vt),'?',e)
