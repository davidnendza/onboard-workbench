# idsnap.py save <id>     : save every heap address holding u32 <id> (plus the values around it) to idsnap.txt
# idsnap.py diff <newid>  : show saved addresses that now hold <newid>
import sys,struct,array
cmd,val=sys.argv[1],int(sys.argv[2])
sys.argv=['x','x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
if cmd=='save':
    out=[]
    for a,data,typ in chunks():
        if typ!=0x20000: continue
        n=len(data)//4; arr=array.array('I'); arr.frombytes(data[:n*4]); i=-1
        while True:
            try: i=arr.index(val,i+1)
            except ValueError: break
            out.append(a+i*4)
    open('idsnap.txt','w').write('\n'.join(hex(x) for x in out))
    print(len(out),'saved')
else:
    n=0
    for line in open('idsnap.txt'):
        a=int(line,16); v=struct.unpack('<I',read(a,4) or b'\0\0\0\0')[0]
        if v==val: print(hex(a),'now',val); n+=1
    print(n,'switched to',val)
