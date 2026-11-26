# rebind.py <record_hex> <x> <y> <z> [name] : write a vehicle's workbench link (record +0x78 position; name only if
# it fits the existing string buffer). Writes game memory: single player test tool.
import sys,struct,ctypes
rec=int(sys.argv[1],16); pos=[float(v) for v in sys.argv[2:5]]
sys.argv=['x','x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
hw=k.OpenProcess(0x0008|0x0020|0x0010|0x0400,False,pid)
k.WriteProcessMemory.argtypes=[w.HANDLE,ctypes.c_ulonglong,ctypes.c_void_p,ctypes.c_size_t,ctypes.POINTER(ctypes.c_size_t)]
r=read(rec,0x90)
print('before: vehicle',struct.unpack('<i',r[4:8])[0],'group',struct.unpack('<i',r[0x40:0x44])[0],'pos',[round(x,2) for x in struct.unpack('<3d',r[0x78:0x90])])
buf=struct.pack('<3d',*pos); n=ctypes.c_size_t()
ok=k.WriteProcessMemory(hw,rec+0x78,buf,len(buf),ctypes.byref(n))
r=read(rec,0x90); print('write',bool(ok),'after pos',[round(x,2) for x in struct.unpack('<3d',r[0x78:0x90])])
