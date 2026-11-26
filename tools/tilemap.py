# tilemap.py x0 z0 x1 z1 : walk the game's tile quadtree (c_scene+0x6478) and print which cells hold a tile
import sys,struct
x0,z0,x1,z1=(int(v) for v in sys.argv[1:5])
sys.argv=['x','x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
def q(a):
    b=read(a,8); return struct.unpack('<Q',b)[0] if len(b)==8 else 0
def i32(a): return struct.unpack('<i',read(a,4))[0]
S=int(open('cscene.txt').read(),16) if False else None
S=int(open('cscene.txt').read().split()[0],16)
T=S+0x6478; B=q(T+0x40); NB=struct.unpack('<I',read(T+0x48,4))[0]
roots=[B+i*0x270 for i in range(NB) if 0<i32(B+i*0x270+0x28)<=4096]
def lookup(x,z):
    for r in roots:
        w,h,cx,cz=i32(r+0x28),i32(r+0x2c),i32(r+0x30),i32(r+0x34)
        if not (cx-w//2<=x<cx+w//2 and cz-h//2<=z<cz+h//2): continue
        lx,lz=x-cx,z-cz
        slot=r+8+((lx>=0)+2*(lz>=0))*8; ox=0 if lx>=0 else -128; oz=0 if lz>=0 else -128; size=128
        while True:
            node=q(slot)
            if not node: return None
            if size==1: return q(node)
            half=size//2; mx,mz=ox+half,oz+half
            off=(0x10 if lz>=mz else 0)+(8 if lx>=mx else 0)
            if lx>=mx: ox=mx
            if lz>=mz: oz=mz
            slot=node+off; size=half
    return None
for z in range(z1,z0-1,-1):
    row=''
    for x in range(x0,x1+1):
        t=lookup(x,z); row+=('#' if t else '.')
    print('%4d %s'%(z,row))
print('roots',[(hex(r),i32(r+0x28),i32(r+0x30),i32(r+0x34)) for r in roots])
for c in ((0,0),(7,0),(6,-10),(0,-3)):
    print(c,hex(lookup(*c) or 0))
