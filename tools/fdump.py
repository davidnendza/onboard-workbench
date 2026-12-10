# fdump.py <rva> [maxlines] : disassemble the whole .pdata function containing rva; annotate rip-relative
# float/double constants, strings and call targets.
import sys, struct, bisect
sys.argv_saved=sys.argv; 
exec(open('xref.py').read().split("if sys.argv[1]=='dis':")[0])
pd=[s for s in secs if s[0]==b'.pdata'][0]
funcs=[]
for o in range(pd[3],pd[3]+pd[2],12):
    b,e,u=struct.unpack('<III',d[o:o+12])
    if b: funcs.append((b,e))
funcs.sort(); starts=[f[0] for f in funcs]
def func_of(rva):
    i=bisect.bisect_right(starts,rva)-1
    return funcs[i] if i>=0 and funcs[i][0]<=rva<funcs[i][1] else None
def cstr(rva):
    o=rva2off(rva)
    if o is None: return None
    e=d.find(b'\0',o,o+80)
    s=d[o:e]
    if len(s)>=3 and all(32<=c<127 for c in s): return s.decode()
import re
if __name__=='__main__':
    rva=int(sys.argv[1],16); mx=int(sys.argv[2]) if len(sys.argv)>2 else 100000
    b,e=func_of(rva); print('func %x-%x size %x'%(b,e,e-b))
    md.detail=False
    n=0
    for ins in md.disasm(d[rva2off(b):rva2off(b)+(e-b)],b):
        note=''
        m=re.search(r'\[rip ([+-]) (0x[0-9a-f]+)\]',ins.op_str)
        if m:
            t=ins.address+ins.size+(int(m.group(2),16) if m.group(1)=='+' else -int(m.group(2),16))
            o=rva2off(t)
            note=' ; ->%x'%t
            if o is not None and o+8<=len(d):
                if 'ss' in ins.mnemonic or 'dword' in ins.op_str and 'xmm' in ins.op_str: note+=' f=%g'%struct.unpack('<f',d[o:o+4])[0]
                elif 'sd' in ins.mnemonic or 'qword' in ins.op_str and 'xmm' in ins.op_str: note+=' d=%g'%struct.unpack('<d',d[o:o+8])[0]
                elif ins.mnemonic=='lea':
                    s=cstr(t)
                    if s: note+=' "%s"'%s
        print('%x: %s %s%s'%(ins.address,ins.mnemonic,ins.op_str,note))
        n+=1
        if n>=mx: break
