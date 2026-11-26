# texts.py [ids...] : decode the localized text table built at rva 0x1f7ce0 (lea r8,[rip+s]; mov edx,id)
import sys
exec(open('xref.py').read().split("if sys.argv[1]=='dis':")[0])
start=0x1f7ce0; off=rva2off(start); tab={}; last=None
for ins in md.disasm(d[off:off+0x40000],start):
    if ins.mnemonic=='lea' and ins.op_str.startswith('r8, [rip'):
        last=ins.address+ins.size+int(ins.op_str.split('+ ')[1].rstrip(']'),16)
    elif ins.mnemonic=='mov' and ins.op_str.startswith('edx, 0x') and last:
        o=rva2off(last); tab[int(ins.op_str[5:],16)]=d[o:d.find(b'\0',o)].decode(errors='replace'); last=None
    elif ins.mnemonic=='ret': break
import json; json.dump({hex(k):v for k,v in tab.items()},open('texts.json','w'),indent=0)
for a in sys.argv[1:]: print(a, repr(tab.get(int(a,16))))
print(len(tab),'texts')
