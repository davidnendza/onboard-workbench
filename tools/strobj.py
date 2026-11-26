# find MSVC std::string objects {ptr, size, cap} whose ptr points at an occurrence of the text
import sys, array, struct
sys.argv=[sys.argv[0],'x']; exec(open('memscan.py').read().split("cmd = sys.argv[1]")[0])
import builtins
text=builtins.TEXT.encode()
hits=set()
for a,data,typ in chunks():
    i=data.find(text)
    while i>=0:
        hits.add(a+i); i=data.find(text,i+1)
for a,data,typ in chunks():
    n=len(data)//8
    if n<3: continue
    arr=array.array('Q'); arr.frombytes(data[:n*8])
    for i in range(n-2):
        if arr[i] in hits and arr[i+1]==len(text) and len(text)<=arr[i+2]<4096:
            print(hex(a+i*8),'->',hex(arr[i]))
