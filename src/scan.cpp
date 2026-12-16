// Raw memory reads for the refit mod. Everything that touches game memory we don't own goes through
// these functions, each wrapped in SEH so a freed page fails the call instead of crashing the game.
// No C++ objects with destructors live in these frames (SEH rule).
#include "scan.h"
#include "anchor.h"

#include <windows.h>
#include <cmath>
#include <cstring>

namespace {
bool sane_matrix(const double* m) {
    // Yaw-only rotation (as the tile XML writes it): unit row 0 in x/z, m11 = 1, finite position.
    if (std::fabs(std::hypot(m[0], m[2]) - 1.0) > 0.01) return false;
    if (std::fabs(m[5] - 1.0) > 0.01 || std::fabs(m[1]) > 0.01 || std::fabs(m[4]) > 0.01 || std::fabs(m[6]) > 0.01)
        return false;
    for (int i = 12; i < 15; i++)
        if (!(std::fabs(m[i]) < 1e6)) return false;
    return true;
}

int scan_one(uintptr_t base, size_t size, const float (*sizes)[3], int nsizes, const uint8_t* bitmap, AreaHit* out,
             int room) {
    int n = 0;
    __try {
        const uintptr_t first = base + 504, last = base + size - 12;
        for (uintptr_t a = first; a <= last && n < room; a += 4) {
            const uint32_t bits = *reinterpret_cast<const uint32_t*>(a);
            if (!(bitmap[bits >> 19] & (1u << ((bits >> 16) & 7)))) continue;
            const float* s = reinterpret_cast<const float*>(a);
            for (int k = 0; k < nsizes; k++) {
                if (s[0] != sizes[k][0] || s[1] != sizes[k][1] || s[2] != sizes[k][2]) continue;
                // Index loop: VS2022 rejects a range-for over a braced list inside __try (C2059).
                for (int li = 0; li < 2; li++) {
                    const int layout = li == 0 ? 504 : 128;
                    const double* m = reinterpret_cast<const double*>(a - layout);
                    if (!sane_matrix(m) || n >= room) continue;
                    out[n++] = {const_cast<double*>(m), const_cast<float*>(s), k, layout};
                }
            }
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return n;
}
} // namespace

int scan_edit_areas(const float (*sizes)[3], int nsizes, AreaHit* out, int room) {
    static uint8_t bitmap[8192]; // one bit per top-16-bit float prefix of every size.x
    memset(bitmap, 0, sizeof bitmap);
    for (int k = 0; k < nsizes; k++) {
        uint32_t bits;
        memcpy(&bits, &sizes[k][0], 4);
        bitmap[bits >> 19] |= uint8_t(1u << ((bits >> 16) & 7));
    }
    int n = 0;
    MEMORY_BASIC_INFORMATION mi;
    for (uintptr_t a = 0x10000; n < room && VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi); ) {
        const uintptr_t next = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
        if (mi.State == MEM_COMMIT && mi.Type == MEM_PRIVATE && mi.Protect == PAGE_READWRITE &&
            mi.RegionSize >= 1024 && mi.RegionSize <= 256u * 1024 * 1024)
            n += scan_one(reinterpret_cast<uintptr_t>(mi.BaseAddress), mi.RegionSize, sizes, nsizes, bitmap, out + n,
                          room - n);
        if (next <= a) break;
        a = next;
    }
    return n;
}

bool read_area(const AreaHit& h, const float dims[3], double m[16]) {
    __try {
        if (h.size[0] != dims[0] || h.size[1] != dims[1] || h.size[2] != dims[2]) return false;
        memcpy(m, h.m, 16 * sizeof(double));
        return sane_matrix(m);
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool write_area(const AreaHit& h, const float dims[3], const double m[16]) {
    __try {
        double now[16];
        if (h.size[0] != dims[0] || h.size[1] != dims[1] || h.size[2] != dims[2]) return false;
        memcpy(now, h.m, sizeof now);
        if (!sane_matrix(now)) return false;
        // Only the yaw rotation and the position: m00 m01 m02, m20 m21 m22, m30 m31 m32.
        const int idx[] = {0, 1, 2, 8, 9, 10, 12, 13, 14};
        for (int i : idx) h.m[i] = m[i];
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

int watch_body(const void* world, const void* ref, BodySnap* out) {
    __try {
        const auto* w = static_cast<const uint8_t*>(world);
        const int count = *reinterpret_cast<const int*>(w + 0x1c4);
        auto* const* arr = *reinterpret_cast<const uint8_t* const* const*>(w + 0x1d0);
        if (count < 0 || count > 1000000 || !arr) return -1;
        for (int i = 0; i < count; i++) {
            if (arr[i] != ref) continue;
            const uint8_t* p = arr[i];
            out->ptr = p;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) out->R[r * 3 + c] = *reinterpret_cast<const double*>(p + 0x10 + r * 32 + c * 8);
            for (int k = 0; k < 3; k++) out->pos[k] = *reinterpret_cast<const double*>(p + 0x70 + k * 8);
            return 1;
        }
        return 0;
    } __except (seh_filter(GetExceptionInformation())) {
        return -1;
    }
}

int read_bodies(const void* world, BodySnap* out, int room) {
    int n = 0;
    __try {
        const auto* w = static_cast<const uint8_t*>(world);
        const int count = *reinterpret_cast<const int*>(w + 0x1c4);
        auto* const* arr = *reinterpret_cast<const uint8_t* const* const*>(w + 0x1d0);
        if (count < 0 || count > 1000000 || !arr) return 0;
        for (int i = 0; i < count && n < room; i++) {
            const uint8_t* p = arr[i];
            if (*reinterpret_cast<const uint32_t*>(p + 0x1a0) & 3) continue; // static / kinematic
            BodySnap& b = out[n++];
            b.ptr = p;
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 3; c++) b.R[r * 3 + c] = *reinterpret_cast<const double*>(p + 0x10 + r * 32 + c * 8);
            for (int k = 0; k < 3; k++) b.pos[k] = *reinterpret_cast<const double*>(p + 0x70 + k * 8);
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return n;
}

namespace {
bool is_comp_vt(uint64_t v, const uintptr_t* vts, int nvts) {
    if (nvts <= 0 || v < vts[0] || v > vts[nvts - 1]) return false;
    int lo = 0, hi = nvts - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (vts[mid] == v) return true;
        if (vts[mid] < v) lo = mid + 1;
        else hi = mid - 1;
    }
    return false;
}

int blocks_one(uintptr_t base, size_t size, const uintptr_t* vts, int nvts, uintptr_t vt_rb, const char* id, size_t id_len,
               BlockHit* out, int room, uintptr_t vt_char, const void** chars, int char_room, int* nchars) {
    int n = 0;
    __try {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(base);
        const size_t count = size / 8;
        for (size_t i = 0; i < count; i++) {
            if (vt_char && q[i] == vt_char) {
                if (*nchars < char_room) chars[(*nchars)++] = q + i;
                continue;
            }
            if (n >= room || !is_comp_vt(q[i], vts, nvts)) continue;
            const uint8_t* c = reinterpret_cast<const uint8_t*>(q + i);
            __try {
                const uint8_t* def = *reinterpret_cast<uint8_t* const*>(c + 0x58);
                if (!def) continue;
                const char* str = *reinterpret_cast<const char* const*>(def + 0x288);
                if (*reinterpret_cast<const uint32_t*>(def + 0x290) != id_len || !str || memcmp(str, id, id_len))
                    continue;
                const uint8_t* body = *reinterpret_cast<uint8_t* const*>(c + 0x28);
                if (!body) continue;
                const uint8_t* wrap = *reinterpret_cast<uint8_t* const*>(body + kBodyWrapper);
                if (!wrap) continue; // the client copy of the vehicle, or a ship too far away to simulate
                const uint8_t* rb = *reinterpret_cast<uint8_t* const*>(wrap + 0xb8);
                if (!rb || *reinterpret_cast<const uintptr_t*>(rb) != vt_rb) continue;
                BlockHit& h = out[n++];
                h.comp = c, h.rb = rb;
                h.vid = *reinterpret_cast<const int*>(body + kBodyVid);
                h.body = body;
                h.vt = q[i];
                for (int k = 0; k < 3; k++) {
                    h.voxel[k] = *reinterpret_cast<const int*>(c + 0x18 + 4 * k);
                    h.pos[k] = *reinterpret_cast<const double*>(rb + 0x70 + 8 * k);
                }
            } __except (seh_filter(GetExceptionInformation())) {
            }
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return n;
}
} // namespace

int scan_blocks(const uintptr_t* vts, int nvts, uintptr_t vt_rb, const char* id, BlockHit* out, int room, uintptr_t vt_char,
                const void** chars, int char_room, int* nchars) {
    const size_t id_len = strlen(id);
    int n = 0;
    *nchars = 0;
    MEMORY_BASIC_INFORMATION mi;
    for (uintptr_t a = 0x10000; VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi); ) {
        const uintptr_t next = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
        if (mi.State == MEM_COMMIT && mi.Type == MEM_PRIVATE && mi.Protect == PAGE_READWRITE &&
            mi.RegionSize >= 1024 && mi.RegionSize <= 1024u * 1024 * 1024)
            n += blocks_one(reinterpret_cast<uintptr_t>(mi.BaseAddress), mi.RegionSize, vts, nvts, vt_rb, id, id_len,
                            out + n, room - n, vt_char, chars, char_room, nchars);
        if (next <= a) break;
        a = next;
    }
    return n;
}

void rtti_name(uintptr_t vtable, uintptr_t image_base, char* buf, int size) {
    buf[0] = 0;
    __try {
        const uintptr_t col = *reinterpret_cast<const uintptr_t*>(vtable - 8);
        const uintptr_t td = image_base + *reinterpret_cast<const uint32_t*>(col + 12);
        const char* name = reinterpret_cast<const char*>(td + 16);
        int i = 0;
        for (; i < size - 1 && name[i]; i++) buf[i] = name[i];
        buf[i] = 0;
    } __except (seh_filter(GetExceptionInformation())) {
        buf[0] = 0;
    }
}

bool read_pose(const void* rb, BodySnap* out) {
    __try {
        const uint8_t* p = static_cast<const uint8_t*>(rb);
        out->ptr = rb;
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) out->R[r * 3 + c] = *reinterpret_cast<const double*>(p + 0x10 + r * 32 + c * 8);
        for (int k = 0; k < 3; k++) out->pos[k] = *reinterpret_cast<const double*>(p + 0x70 + k * 8);
        return std::isfinite(out->pos[0]) && std::isfinite(out->pos[2]);
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}
