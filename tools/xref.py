# xref.py <string>   : find RIP-relative references in .text to a string in stormworks64.exe, print RVAs
# xref.py dis <rva> <n>: disassemble n instructions at rva
import sys, struct, capstone
EXE=r'D:/Steam/steamapps/common/Stormworks/stormworks64.exe'
d=open(EXE,'rb').read()
pe=struct.unpack('<I',d[0x3c:0x40])[0]; nsec=struct.unpack('<H',d[pe+6:pe+8])[0]; opt=struct.unpack('<H',d[pe+20:pe+22])[0]
secs=[]
for i in range(nsec):
    o=pe+24+opt+i*40; name=d[o:o+8].rstrip(b'\0'); vs,va,rs,ra=struct.unpack('<IIII',d[o+8:o+24]); secs.append((name,va,vs,ra,rs))
def off2rva(off):
    for n,va,vs,ra,rs in secs:
        if ra<=off<ra+rs: return va+off-ra
def rva2off(rva):
    for n,va,vs,ra,rs in secs:
        if va<=rva<va+max(vs,rs): return ra+rva-va
text=[s for s in secs if s[0]==b'.text'][0]
md=capstone.Cs(capstone.CS_ARCH_X86,capstone.CS_MODE_64)
if sys.argv[1]=='dis':
    rva=int(sys.argv[2],16); n=int(sys.argv[3]); off=rva2off(rva)
    for k,ins in enumerate(md.disasm(d[off:off+n*16],rva)):
        if k>=n: break
        print('%x: %s %s'%(ins.address,ins.mnemonic,ins.op_str))
    sys.exit()
s=sys.argv[1].encode()+b'\0'
targets=[]
i=d.find(s)
while i>=0:
    if d[i-1]==0: targets.append(off2rva(i))
    i=d.find(s,i+1)
print('string rvas',[hex(t) for t in targets])
_,va,vs,ra,rs=text; code=d[ra:ra+rs]
# scan for 7-byte lea/mov with rip disp32: REX(48/4c) 8d/8b modrm(..101)
for j in range(len(code)-7):
    if code[j] in (0x48,0x4c) and code[j+1] in (0x8d,0x8b) and (code[j+2]&0xc7)==0x05:
        disp=struct.unpack('<i',code[j+3:j+7])[0]; tgt=va+j+7+disp
        if tgt in targets: print('xref at rva %x'%(va+j))
