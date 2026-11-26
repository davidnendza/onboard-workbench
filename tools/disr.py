# disr.py <func_start_rva> <from_rva> <to_rva> : linear disassembly from the function start, print a window
import sys
start,lo,hi=(int(x,16) for x in sys.argv[1:4])
exec(open('xref.py').read().split("if sys.argv[1]=='dis':")[0])
off=rva2off(start)
for ins in md.disasm(d[off:off+(hi-start)+64],start):
    if ins.address>hi: break
    if ins.address>=lo: print('%x: %s %s'%(ins.address,ins.mnemonic,ins.op_str))
