# Read-only scan of stormworks64.exe memory. Usage:
#   memscan.py str <text>            find ASCII occurrences
#   memscan.py ptr <hex lo> <hex hi>  find 8-byte aligned pointers into [lo, hi)
#   memscan.py dump <hex addr> <len>  hex dump
import ctypes, ctypes.wintypes as w, struct, sys, subprocess

k = ctypes.WinDLL('kernel32', use_last_error=True)
class MBI(ctypes.Structure):
    _fields_ = [('BaseAddress', ctypes.c_ulonglong), ('AllocationBase', ctypes.c_ulonglong), ('AllocationProtect', w.DWORD),
                ('PartitionId', w.WORD), ('RegionSize', ctypes.c_ulonglong), ('State', w.DWORD), ('Protect', w.DWORD), ('Type', w.DWORD)]
k.VirtualQueryEx.argtypes = [w.HANDLE, ctypes.c_ulonglong, ctypes.POINTER(MBI), ctypes.c_size_t]
k.ReadProcessMemory.argtypes = [w.HANDLE, ctypes.c_ulonglong, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
k.OpenProcess.restype = w.HANDLE

out = subprocess.check_output(['tasklist', '/FI', 'IMAGENAME eq stormworks64.exe', '/FO', 'CSV', '/NH'], text=True)
pid = int(out.split(',')[1].strip('"'))
h = k.OpenProcess(0x0400 | 0x0010, False, pid)

def regions():
    a, m = 0, MBI()
    while k.VirtualQueryEx(h, a, ctypes.byref(m), ctypes.sizeof(m)):
        if m.State == 0x1000 and m.Protect in (0x04, 0x02, 0x20, 0x40, 0x08) and m.RegionSize <= 1 << 30:
            yield m.BaseAddress, m.RegionSize, m.Type
        a = m.BaseAddress + m.RegionSize

def read(a, n):
    buf = ctypes.create_string_buffer(n); got = ctypes.c_size_t()
    k.ReadProcessMemory(h, a, buf, n, ctypes.byref(got))
    return buf.raw[:got.value]

def chunks():
    for base, size, typ in regions():
        for off in range(0, size, 1 << 24):
            yield base + off, read(base + off, min(1 << 24, size - off)), typ

cmd = sys.argv[1]
if cmd == 'str':
    pat = sys.argv[2].encode()
    for a, data, typ in chunks():
        i = data.find(pat)
        while i >= 0:
            print(hex(a + i), hex(typ), data[max(0, i - 16):i + len(pat) + 16])
            i = data.find(pat, i + 1)
elif cmd == 'ptr':
    lo, hi = int(sys.argv[2], 16), int(sys.argv[3], 16)
    import array
    for a, data, typ in chunks():
        n = len(data) // 8
        if not n: continue
        arr = array.array('Q'); arr.frombytes(data[:n * 8])
        for i, v in enumerate(arr):
            if lo <= v < hi: print(hex(a + i * 8), '->', hex(v), hex(typ))
elif cmd == 'dump':
    a, n = int(sys.argv[2], 16), int(sys.argv[3])
    d = read(a, n)
    for i in range(0, len(d), 16):
        row = d[i:i + 16]
        print(hex(a + i), row.hex(' '), ''.join(chr(c) if 32 <= c < 127 else '.' for c in row))
