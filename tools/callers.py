# callers.py <rva> [...]: list call/jmp rel32 sites in .text that target each rva, with the containing .pdata function
import sys, struct
exec(open(__file__.replace('callers.py','xref.py')).read().split("if sys.argv[1]=='dis':")[0])
_,va,vs,ra,rs=text; code=d[ra:ra+rs]
pd=[s for s in secs if s[0]==b'.pdata'][0]; pdd=d[pd[3]:pd[3]+pd[2]]
funcs=sorted(struct.unpack_from('<II',pdd,i) for i in range(0,len(pdd)-11,12))
def fn(r):
    import bisect
    i=bisect.bisect_right(funcs,(r,0xffffffff))-1
    return funcs[i] if i>=0 and funcs[i][0]<=r<funcs[i][1] else (0,0)
for t in [int(a,16) for a in sys.argv[1:]]:
    print('callers of %x:'%t)
    j=-1
    while True:
        j=min([x for x in (code.find(b'\xe8',j+1),code.find(b'\xe9',j+1)) if x>=0],default=-1)
        if j<0 or j+5>len(code): break
        if va+j+5+struct.unpack_from('<i',code,j+1)[0]==t:
            f=fn(va+j); print('  %x (%s) in %x-%x'%(va+j,'call' if code[j]==0xe8 else 'jmp',f[0],f[1]))
