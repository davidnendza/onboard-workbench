# vtables for an RTTI class name in the running exe, then instances on the heap
import sys, struct, array, ctypes
cls=sys.argv[1]; want_inst=len(sys.argv)>2
sys.argv=['x','x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
psapi=ctypes.WinDLL('psapi'); mods=(ctypes.c_ulonglong*1)(); need=ctypes.c_ulong()
psapi.EnumProcessModules(h,mods,8,ctypes.byref(need)); base=mods[0]
size=struct.unpack('<I',read(base+read(base+0x3c,4)[0]+0x50 if False else 0,0) or b'\0\0\0\0')[0]
pe=struct.unpack('<I',read(base+0x3c,4))[0]; size=struct.unpack('<I',read(base+pe+0x50,4))[0]
img=b''.join(read(base+o,min(1<<24,size-o)) for o in range(0,size,1<<24))
name=('.?AV'+cls+'@@').encode(); i=img.find(name)
if i<0: name=('.?AU'+cls+'@@').encode(); i=img.find(name)
td_rva=i-16; print('TD rva',hex(td_rva))
cols=[]
j=img.find(struct.pack('<I',td_rva))
while j>=0:
    if j>=12 and struct.unpack('<I',img[j-12:j-8])[0]==1: cols.append(j-12)
    j=img.find(struct.pack('<I',td_rva),j+1)
vts=[]
for c in cols:
    kk=img.find(struct.pack('<Q',base+c))
    while kk>=0:
        vts.append(base+kk+8); print('COL',hex(c),'offset',struct.unpack('<I',img[c+4:c+8])[0],'vtable',hex(base+kk+8),'rva',hex(kk+8))
        kk=img.find(struct.pack('<Q',base+c),kk+1)
if want_inst:
    s=set(vts); n=0
    for a,data,typ in chunks():
        if typ!=0x20000: continue
        m=len(data)//8
        arr=array.array('Q'); arr.frombytes(data[:m*8])
        for x,v in enumerate(arr):
            if v in s: print('inst',hex(a+x*8),hex(v)); n+=1
    print(n,'instances')
