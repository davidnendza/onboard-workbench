# vtstatic.py <class> : static vtable(s) of an RTTI class in the exe file, with their first N slots (rvas)
import sys, struct
exec(open('xref.py').read().split("text=[s for s")[0].replace("import sys, struct, capstone","import sys, struct"))
cls=sys.argv[1]; N=int(sys.argv[2]) if len(sys.argv)>2 else 8
IMG=0x140000000  # preferred image base
for pre in (b'.?AU',b'.?AV'):
    i=d.find(pre+cls.encode()+b'@@\0')
    if i>=0: break
td=off2rva(i)-16
j=d.find(struct.pack('<I',td))
while j>=0:
    if struct.unpack('<I',d[j-12:j-8])[0]==1:
        col=off2rva(j-12)
        # vtable: qword == IMG+col (relocated pointer stored as preferred-base VA)
        k=d.find(struct.pack('<Q',IMG+col))
        while k>=0:
            vt=off2rva(k)+8
            slots=[struct.unpack('<Q',d[k+8+8*s:k+16+8*s])[0]-IMG for s in range(N)]
            print('vtable rva %x:'%vt,' '.join('%x'%s for s in slots))
            k=d.find(struct.pack('<Q',IMG+col),k+1)
    j=d.find(struct.pack('<I',td),j+1)
