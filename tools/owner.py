import sys, struct, ctypes
refs=[int(x,16) for x in sys.argv[1].split(',')]
sys.argv=['x','x']; exec(open('fields.py').read().split("d=read(obj,size)")[0].replace("obj=int(sys.argv[1],16); size=int(sys.argv[2],16)",""))
for r in refs:
    # neighbours
    nb=[]
    for kk in range(-3,4):
        v=q(r+8*kk) or 0; p=q(v) if 0x10000<v<0x7fff00000000 else None
        nb.append((kk, cls(p) if p else None))
    arr=sum(1 for kk,c in nb if c and 'component' in c)
    # enclosing object: nearest vtable before
    enc=None
    for back in range(0,0x1000,8):
        c=cls(q(r-back) or 0)
        if c: enc=(back,c); break
    print(hex(r),'array-neighbours with component class:',arr,'| enclosing:',('-%#x '%enc[0]+enc[1]) if enc else None)
