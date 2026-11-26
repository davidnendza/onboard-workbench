# movebox.py <home_x> <home_z> <near_x> <near_z> : move every 7.5x7.5x15 box copy at home onto the dynamic body
# nearest (near_x, near_z), with that body's heading. Writes game memory: single player test tool.
import sys,struct,math,ctypes,array
hx,hz,nx,nz=(float(v) for v in sys.argv[1:5]); FORCE=sys.argv[5] if len(sys.argv)>5 else None
sys.argv=['x','x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
hw=k.OpenProcess(0x0008|0x0020|0x0010|0x0400,False,pid)
k.WriteProcessMemory.argtypes=[w.HANDLE,ctypes.c_ulonglong,ctypes.c_void_p,ctypes.c_size_t,ctypes.POINTER(ctypes.c_size_t)]
def wr(a,b): n=ctypes.c_size_t(); return k.WriteProcessMemory(hw,a,b,len(b),ctypes.byref(n))
base=0x7ff7e1250000
want=struct.pack('<3f',7.5,7.5,15); mats=[]; rbs=[]
vt_rb=base+0xae5d48
for a,data,typ in chunks():
    if typ!=0x20000: continue
    i=data.find(want)
    while i>=0:
        for lay in (504,128):
            if i>=lay:
                m=struct.unpack('<16d',data[i-lay:i-lay+128])
                if abs(math.hypot(m[0],m[2])-1)<0.01 and abs(m[5]-1)<0.01 and math.hypot(m[12]-hx,m[14]-hz)<0.5: mats.append(a+i-lay)
        i=data.find(want,i+1)
    n=len(data)//8; arr=array.array('Q'); arr.frombytes(data[:n*8]); j=-1
    while True:
        try: j=arr.index(vt_rb,j+1)
        except ValueError: break
        rbs.append(a+j*8)
best=None
force=int(FORCE,16) if FORCE else None
for rb in ([force] if force else rbs):
    d=read(rb,0x1a4)
    if len(d)<0x1a4 or struct.unpack('<I',d[0x1a0:0x1a4])[0]&3: continue
    p=struct.unpack('<3d',d[0x70:0x88]); dist=math.hypot(p[0]-nx,p[2]-nz)
    if best is None or dist<best[0]: best=(dist,rb,p,[struct.unpack('<3d',d[0x10+r*32:0x28+r*32]) for r in range(3)])
dist,rb,p,R=best
fx,fz=R[0][2],R[2][2]; L=math.hypot(fx,fz); fx/=L; fz/=L
print('box copies',[hex(m) for m in mats],'body',hex(rb),'at',[round(x,2) for x in p],'dist',round(dist,1),'heading',round(math.degrees(math.atan2(fx,fz))))
for m in mats:
    for idx,v in ((0,fz),(1,0),(2,-fx),(8,fx),(9,0),(10,fz),(12,p[0]),(13,p[1]+1.5),(14,p[2])): wr(m+idx*8,struct.pack('<d',v))
print('moved',len(mats))
