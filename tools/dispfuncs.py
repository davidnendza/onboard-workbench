# dispfuncs.py <disp> [...] : functions whose code uses [reg+disp] (capstone over every .pdata function); prints counts
import sys,struct,collections
sys.path.insert(0,r'C:/code/Stormworks/src/onboard_workbench/tools')
import os; os.chdir(r'C:/code/Stormworks/src/onboard_workbench/tools')
exec(open('xref.py').read().split("if sys.argv[1]=='dis':")[0])
pd=[s for s in secs if s[0]==b'.pdata'][0]
funcs=sorted(set((b,e) for b,e,u in (struct.unpack('<III',d[o:o+12]) for o in range(pd[3],pd[3]+pd[2],12)) if b))
disps=[int(x,16) for x in sys.argv[1:]]
pats=[struct.pack('<I',x) for x in disps]
md.detail=False
res=collections.defaultdict(lambda: collections.Counter())
for b,e in funcs:
    o=rva2off(b); blob=d[o:o+(e-b)]
    if not any(p in blob for p in pats): continue
    for ins in md.disasm(blob,b):
        for x in disps:
            if '+ 0x%x]'%x in ins.op_str: res[b][x]+=1
for b,c in sorted(res.items(), key=lambda kv:-len(kv[1])):
    print(hex(b), dict((hex(k),v) for k,v in c.items()))
