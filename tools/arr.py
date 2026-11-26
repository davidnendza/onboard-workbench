import sys
refs=[int(x,16) for x in sys.argv[1].split(',')]
sys.argv=['x','x']; exec(open('fields.py').read().split("d=read(obj,size)")[0].replace("obj=int(sys.argv[1],16); size=int(sys.argv[2],16)",""))
def iscomp(a):
    v=q(a) or 0
    if not (0x10000<v<0x7fff00000000): return False
    c=cls(q(v) or 0); return bool(c and 'component' in c)
for r in refs:
    s=r
    while iscomp(s-8): s-=8
    e=r
    while iscomp(e+8): e+=8
    print(hex(r),'array',hex(s),'..',hex(e+8),'count',(e+8-s)//8,'index',(r-s)//8, 'before', hex(q(s-8) or 0), 'after', hex(q(e+8) or 0))
