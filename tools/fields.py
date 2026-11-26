# for each qword field of an object: if it points to an object with an RTTI vtable, print the class
import sys, struct, ctypes
obj=int(sys.argv[1],16); size=int(sys.argv[2],16)
sys.argv=['x','x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
psapi=ctypes.WinDLL('psapi'); mods=(ctypes.c_ulonglong*1)(); need=ctypes.c_ulong()
psapi.EnumProcessModules(h,mods,8,ctypes.byref(need)); base=mods[0]
def q(a):
    b=read(a,8); return struct.unpack('<Q',b)[0] if len(b)==8 else None
def cls(vt):
    if not (base<=vt<base+0xd8e000): return None
    col=q(vt-8)
    if not col or not (base<=col<base+0xd8e000): return None
    td=base+struct.unpack('<I',read(col+12,4))[0]
    return read(td+16,100).split(b'\0')[0].decode(errors='replace')
d=read(obj,size)
for o in range(0,len(d),8):
    v=struct.unpack('<Q',d[o:o+8])[0]
    if 0x10000<v<0x7fff00000000:
        c=cls(v)
        if c: print('+%#x'%o,hex(v),'vtable',c); continue
        p=q(v)
        c2=cls(p) if p else None
        if c2: print('+%#x'%o,hex(v),'->obj',c2)
        elif p is not None: print('+%#x'%o,hex(v),'ptr')
