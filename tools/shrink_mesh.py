# shrink_mesh.py <in.mesh> <out.mesh> [size_m] : uniformly scale a Stormworks .mesh to fit a size_m cube (default
# 0.24, one 0.25 m voxel minus a hair), centred on the block in x/z and standing on the block floor (y = -0.125).
# Format (vault: part-editor-mod-xml): "mesh", u16 7, u16 1, u16 nverts, u16 19, u16 0; 28-byte vertices (f32 xyz,
# u8 rgba, f32 normal); u32 nidx; u16 indices; u16 nsub, per submesh u32 start, u32 count, u32 flags, f32 bbox min/max,
# u16 0, u16 namelen, name, f32 (1,1,1); u16 trailer. Normals are kept (uniform scale).
import struct, sys

src, dst = sys.argv[1], sys.argv[2]
size = float(sys.argv[3]) if len(sys.argv) > 3 else 0.24
plate = float(sys.argv[4]) if len(sys.argv) > 4 else 0.02  # base plate thickness (0 = none); the model stands on it
plate_rgba = (72, 76, 82, 255)
d = bytearray(open(src, 'rb').read())
assert d[:4] == b'mesh', 'not a mesh'
nv = struct.unpack_from('<H', d, 8)[0]
assert struct.unpack_from('<H', d, 10)[0] == 19, 'unexpected vertex format'
v0 = 14
pos = [struct.unpack_from('<3f', d, v0 + 28 * i) for i in range(nv)]
lo = [min(p[k] for p in pos) for k in range(3)]
hi = [max(p[k] for p in pos) for k in range(3)]
s = size / max(hi[k] - lo[k] for k in range(3))
cx, cz = (lo[0] + hi[0]) / 2, (lo[2] + hi[2]) / 2
off = (-cx * s, -0.125 + plate - lo[1] * s, -cz * s)
print('verts', nv, 'bbox', [round(x, 3) for x in lo], [round(x, 3) for x in hi], 'scale %.4f' % s)
new = []
for i, p in enumerate(pos):
    q = (p[0] * s + off[0], p[1] * s + off[1], p[2] * s + off[2])
    struct.pack_into('<3f', d, v0 + 28 * i, *q)
    new.append(q)
at = v0 + 28 * nv
ni = struct.unpack_from('<I', d, at)[0]
at += 4 + 2 * ni
ns = struct.unpack_from('<H', d, at)[0]
at += 2
idx = struct.unpack_from('<%dH' % ni, d, v0 + 28 * nv + 4)
for k in range(ns):
    start, count, flags = struct.unpack_from('<3I', d, at)
    used = [new[idx[j]] for j in range(start, start + count)]
    bmin = [min(u[c] for u in used) for c in range(3)]
    bmax = [max(u[c] for u in used) for c in range(3)]
    struct.pack_into('<6f', d, at + 12, *bmin, *bmax)
    at += 12 + 24
    at += 2  # u16 0
    nl = struct.unpack_from('<H', d, at)[0]
    name = bytes(d[at + 2:at + 2 + nl]).decode(errors='replace')
    at += 2 + nl + 12
    print('submesh', k, name, 'indices', start, count, 'bbox', [round(x, 3) for x in bmin], [round(x, 3) for x in bmax])
print('bytes left after submeshes:', len(d) - at)
if plate > 0:
    # A 0.25 x plate x 0.25 slab on the block floor: 6 faces, 2 triangles each, flat shaded (3 vertices per triangle).
    h0, h1, e = -0.125, -0.125 + plate, 0.125
    faces = [((0, 1, 0), [(-e, h1, -e), (-e, h1, e), (e, h1, e), (e, h1, -e)]),
             ((0, -1, 0), [(-e, h0, -e), (e, h0, -e), (e, h0, e), (-e, h0, e)]),
             ((1, 0, 0), [(e, h0, -e), (e, h1, -e), (e, h1, e), (e, h0, e)]),
             ((-1, 0, 0), [(-e, h0, -e), (-e, h0, e), (-e, h1, e), (-e, h1, -e)]),
             ((0, 0, 1), [(-e, h0, e), (e, h0, e), (e, h1, e), (-e, h1, e)]),
             ((0, 0, -1), [(-e, h0, -e), (-e, h1, -e), (e, h1, -e), (e, h0, -e)])]
    verts = []
    for nrm, q in faces:
        for tri in ((0, 2, 1), (0, 3, 2)):  # clockwise seen from outside, like the rom meshes
            for k in tri: verts.append(struct.pack('<3f4B3f', *q[k], *plate_rgba, *nrm))
    # Winding checked 2026-11-21: rom meshes have cross(b-a, c-a) . normal < 0 for every triangle.
    nv2 = nv + len(verts)
    assert nv2 < 65536
    vbytes = bytes(d[v0:v0 + 28 * nv]) + b''.join(verts)
    old_idx = list(idx)
    new_idx = old_idx + list(range(nv, nv2))
    out = bytearray(d[:8]) + struct.pack('<H', nv2) + bytes(d[10:14]) + vbytes
    out += struct.pack('<I', len(new_idx)) + struct.pack('<%dH' % len(new_idx), *new_idx)
    # submesh table: one submesh covering everything
    tbl_at = v0 + 28 * nv + 4 + 2 * ni
    assert struct.unpack_from('<H', d, tbl_at)[0] == 1, 'only single-submesh meshes'
    sub = bytearray(d[tbl_at:])
    struct.pack_into('<I', sub, 2 + 4, len(new_idx))
    allp = new + [(-e, h0, -e), (e, h1, e)]
    struct.pack_into('<6f', sub, 2 + 12, *[min(p[c] for p in allp) for c in range(3)], *[max(p[c] for p in allp) for c in range(3)])
    out += sub
    d = out
    print('plate added:', len(verts), 'vertices')
open(dst, 'wb').write(bytes(d))
