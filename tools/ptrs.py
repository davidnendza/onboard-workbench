# pointers into [t-BEFORE, t+AFTER] for each target t
import sys, array
targets=[int(x,16) for x in sys.argv[1].split(',')]; BEFORE=int(sys.argv[2],16); AFTER=int(sys.argv[3],16)
sys.argv=[sys.argv[0],'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
lo=min(targets)-BEFORE; hi=max(targets)+AFTER
for a,data,typ in chunks():
    n=len(data)//8
    if not n: continue
    arr=array.array('Q'); arr.frombytes(data[:n*8])
    for i,v in enumerate(arr):
        if lo<=v<=hi:
            for t in targets:
                if t-BEFORE<=v<=t+AFTER: print(hex(a+i*8),'->',hex(v),'= copy',hex(t),'%+#x'%(v-t))
