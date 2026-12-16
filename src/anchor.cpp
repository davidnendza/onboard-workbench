// Raw game-memory work for our own workbench box. Every read of game memory is SEH-guarded; no C++ objects with
// destructors live in these frames.
#include "anchor.h"

#include <windows.h>
#include <cstring>

namespace {
template <typename T> T rd(const void* p, size_t off) { return *reinterpret_cast<const T*>(static_cast<const uint8_t*>(p) + off); }
template <typename T> void wr(void* p, size_t off, T v) { *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + off) = v; }

void* scan_region(uintptr_t base, size_t size, uintptr_t vt) {
    __try {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(base);
        for (size_t i = 0, n = size / 8; i < n; i++)
            if (q[i] == vt) return const_cast<uint64_t*>(q + i);
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}

bool grid_ok(const uint8_t* g, const char* name, size_t name_len, const float* dims) {
    __try {
        const char* s = rd<const char*>(g, 0x110);
        if (rd<uint32_t>(g, 0x118) != name_len || !s || memcmp(s, name, name_len)) return false;
        for (int k = 0; k < 3; k++)
            if (rd<float>(g, 0x200 + 4 * k) != dims[k]) return false;
        return rd<void*>(g, 0x228) == nullptr && rd<uint32_t>(g, 0x1c8) == 0;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

void* grid_region(uintptr_t base, size_t size, uintptr_t vt, const char* name, size_t name_len, const float* dims) {
    __try {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(base);
        for (size_t i = 0, n = size / 8; i < n; i++)
            if (q[i] == vt && grid_ok(reinterpret_cast<const uint8_t*>(q + i), name, name_len, dims))
                return const_cast<uint64_t*>(q + i);
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}

template <typename F> void* each_region(F f) {
    MEMORY_BASIC_INFORMATION mi;
    for (uintptr_t a = 0x10000; VirtualQuery(reinterpret_cast<void*>(a), &mi, sizeof mi);) {
        const uintptr_t next = reinterpret_cast<uintptr_t>(mi.BaseAddress) + mi.RegionSize;
        if (mi.State == MEM_COMMIT && mi.Type == MEM_PRIVATE && mi.Protect == PAGE_READWRITE && mi.RegionSize >= 1024 &&
            mi.RegionSize <= 1024u * 1024 * 1024)
            if (void* hit = f(reinterpret_cast<uintptr_t>(mi.BaseAddress), mi.RegionSize)) return hit;
        if (next <= a) break;
        a = next;
    }
    return nullptr;
}

// Ring buffer {T* arr; u32 cap; u32 head; u32 count}.
struct Ring {
    void** arr;
    uint32_t cap, head, count;
};
} // namespace

void* find_object(uintptr_t vt) {
    return each_region([vt](uintptr_t b, size_t s) { return scan_region(b, s, vt); });
}

void* find_grid_source(uintptr_t vt_grid, const char* src_name, const float dims[3]) {
    const size_t len = strlen(src_name);
    return each_region([&](uintptr_t b, size_t s) { return grid_region(b, s, vt_grid, src_name, len, dims); });
}

void* tile_loaded_def(void* scene, int cx, int cz, void** inst) {
    *inst = nullptr;
    __try {
        const uint8_t* table = static_cast<uint8_t*>(scene) + kSceneTiles;
        const uint8_t* roots = rd<const uint8_t*>(table, 0x40);
        const uint32_t nroots = rd<uint32_t>(table, 0x48);
        for (uint32_t r = 0; r < nroots && r < 64; r++) {
            const uint8_t* root = roots + r * 0x270;
            const int w = rd<int>(root, 0x28), h = rd<int>(root, 0x2c), ox = rd<int>(root, 0x30), oz = rd<int>(root, 0x34);
            if (w <= 0 || w > 4096 || h <= 0 || h > 4096) continue;
            if (cx < ox - w / 2 || cx >= ox + w / 2 || cz < oz - h / 2 || cz >= oz + h / 2) continue;
            const int lx = cx - ox, lz = cz - oz;
            const uint8_t* slot = root + 8 + ((lx >= 0 ? 1 : 0) + 2 * (lz >= 0 ? 1 : 0)) * 8;
            int x0 = lx >= 0 ? 0 : -128, z0 = lz >= 0 ? 0 : -128, size = 128;
            for (;;) {
                const uint8_t* node = rd<const uint8_t*>(slot, 0);
                if (!node) return nullptr;
                if (size == 1) {
                    uint8_t* tile = rd<uint8_t*>(node, 0);
                    if (!tile) return nullptr;
                    *inst = tile;
                    uint8_t* loaded = rd<uint8_t*>(tile, 0x20);
                    return loaded ? loaded + 0x10 : nullptr;
                }
                const int half = size / 2, mx = x0 + half, mz = z0 + half;
                slot = node + (lz >= mz ? 0x10 : 0) + (lx >= mx ? 8 : 0);
                if (lx >= mx) x0 = mx;
                if (lz >= mz) z0 = mz;
                size = half;
            }
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}

namespace {
bool assign_string(const GameFns& g, void* obj, size_t off, const char* text);
// Give the copy its own buffer for the string/array at off (ptr, u32 len, u32 cap). Returns false on failure.
bool own_string(const GameFns& g, uint8_t* obj, size_t off) {
    const char* old = rd<const char*>(obj, off);
    if (!old) return true;
    const uint32_t len = rd<uint32_t>(obj, off + 8), cap = rd<uint32_t>(obj, off + 12);
    const uint32_t size = cap > len ? cap : len + 1;
    // Strings use the aligned allocator; plain malloc here corrupted the heap on free (crash 2026-11-18).
    char* buf = static_cast<char*>(g.aligned_alloc(size, 16));
    if (!buf) return false;
    memset(buf, 0, size);
    memcpy(buf, old, len < size ? len : size - 1);
    wr<char*>(obj, off, buf);
    return true;
}

// Replace the string at off with text (fresh aligned buffer).
bool set_string(const GameFns& g, uint8_t* obj, size_t off, const char* text) {
    const size_t len = strlen(text);
    const uint32_t cap = uint32_t(len < 31 ? 32 : len + 1);
    char* buf = static_cast<char*>(g.aligned_alloc(cap, 16));
    if (!buf) return false;
    memset(buf, 0, cap);
    memcpy(buf, text, len);
    wr<char*>(obj, off, buf);
    wr<uint32_t>(obj, off + 8, uint32_t(len));
    wr<uint32_t>(obj, off + 12, cap);
    return true;
}

// Copy size bytes of src, then give every string field in owned its own buffer (the destructors free them).
bool copy_owned(const GameFns& g, uint8_t* obj, const void* src, size_t size, const size_t* owned, int n) {
    __try {
        memcpy(obj, src, size);
        for (int i = 0; i < n; i++)
            if (!own_string(g, obj, owned[i])) return false;
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool copy_into(const GameFns& g, uint8_t* obj, const void* src, const char* name) {
    // Fields the destructors free (edit_grid 0x210/0x230, base 0x110/0x128/0x1d8; 0x1c0/0x228 are null by choice).
    const size_t owned[] = {0x110, 0x128, 0x1d8, 0x210, 0x230};
    if (!copy_owned(g, obj, src, 0x278, owned, 5)) return false;
    __try {
        // Never inherit the source's +0x1c0 array or +0x228 sub-object: the destructor would free them twice.
        wr<void*>(obj, 0x1c0, nullptr);
        wr<uint32_t>(obj, 0x1c8, 0);
        wr<void*>(obj, 0x228, nullptr);
        return assign_string(g, obj, 0x110, name); // fresh buffer if the copied one is too small
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool console_ok(const uint8_t* o) {
    __try {
        const char* label = rd<const char*>(o, 0x258);
        const char* target = rd<const char*>(o, 0x240);
        // +0x26c == 2: interact type "workbench" (the server's Return needs it; all 71 rom Workbench consoles have it).
        return rd<uint32_t>(o, 0x260) == 9 && label && !memcmp(label, "Workbench", 9) && rd<uint32_t>(o, 0x1c8) == 0 &&
               rd<uint32_t>(o, 0x26c) == 2 &&
               target && rd<uint32_t>(o, 0x248) > 0 && memcmp(target, "refit_", 6) != 0; // never one of our copies
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

void* console_region(uintptr_t base, size_t size, uintptr_t vt) {
    __try {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(base);
        for (size_t i = 0, n = size / 8; i < n; i++)
            if (q[i] == vt && console_ok(reinterpret_cast<const uint8_t*>(q + i))) return const_cast<uint64_t*>(q + i);
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}
} // namespace

void* clone_grid(const GameFns& g, const void* src, const char* name) {
    uint8_t* obj = static_cast<uint8_t*>(g.op_new(0x278));
    if (!obj) return nullptr;
    if (!copy_into(g, obj, src, name)) return nullptr; // leaks on failure (rare; can't free half-owned buffers safely)
    return obj;
}

void* find_console_source(uintptr_t vt) {
    return each_region([vt](uintptr_t b, size_t s) { return console_region(b, s, vt); });
}

void* clone_console(const GameFns& g, const void* src, const char* name, const char* target, void* target_obj) {
    uint8_t* obj = static_cast<uint8_t*>(g.op_new(0x280));
    if (!obj) return nullptr;
    // Console destructor frees +0x258 (label) and +0x240 (target id), then the base fields.
    const size_t owned[] = {0x110, 0x128, 0x1d8, 0x240, 0x258};
    if (!copy_owned(g, obj, src, 0x280, owned, 5)) return nullptr;
    __try {
        wr<void*>(obj, 0x1c0, nullptr);
        wr<uint32_t>(obj, 0x1c8, 0);
    } __except (seh_filter(GetExceptionInformation())) {
        return nullptr;
    }
    // The copies made above for +0x110 and +0x240 are replaced; free them through the game's own path later is not
    // possible, so they leak (a few dozen bytes per F9).
    __try {
        if (!set_string(g, obj, 0x110, name) || !set_string(g, obj, 0x240, target)) return nullptr;
        wr<void*>(obj, 0x250, target_obj);
        return obj;
    } __except (seh_filter(GetExceptionInformation())) {
        return nullptr;
    }
}

bool ring_append(const GameFns& g, void* def, void* obj, size_t ring) {
    __try {
        Ring* r = reinterpret_cast<Ring*>(static_cast<uint8_t*>(def) + ring);
        if (r->count >= r->cap) g.ring_grow(r, r->cap ? r->cap * 2 : 32);
        if (r->count >= r->cap || !r->arr) return false;
        r->arr[(r->head + r->count) % r->cap] = obj;
        r->count++;
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool ring_has(void* def, void* obj, size_t ring) {
    __try {
        const Ring* r = reinterpret_cast<const Ring*>(static_cast<uint8_t*>(def) + ring);
        for (uint32_t i = 0; i < r->count && r->cap; i++)
            if (r->arr[(r->head + i) % r->cap] == obj) return true;
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return false;
}

bool ring_remove(void* def, void* obj, size_t ring) {
    __try {
        Ring* r = reinterpret_cast<Ring*>(static_cast<uint8_t*>(def) + ring);
        for (uint32_t i = 0; i < r->count && r->cap; i++) {
            if (r->arr[(r->head + i) % r->cap] != obj) continue;
            for (uint32_t j = i; j + 1 < r->count; j++)
                r->arr[(r->head + j) % r->cap] = r->arr[(r->head + j + 1) % r->cap];
            r->count--;
            return true;
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return false;
}

int take_prefixed_consoles(void* def, uintptr_t vt_inter, const char* prefix, void** out, int room) {
    const size_t plen = strlen(prefix);
    int n = 0;
    __try {
        Ring* r = reinterpret_cast<Ring*>(static_cast<uint8_t*>(def) + kConsoleRing);
        for (uint32_t i = 0; i < r->count && r->cap && n < room; i++) {
            void* obj = r->arr[(r->head + i) % r->cap];
            if (!obj || *reinterpret_cast<const uintptr_t*>(obj) != vt_inter) continue;
            const char* s = rd<const char*>(obj, 0x240);
            const uint32_t len = rd<uint32_t>(obj, 0x248);
            if (s && len >= plen && !memcmp(s, prefix, plen)) out[n++] = obj;
        }
    } __except (seh_filter(GetExceptionInformation())) {
        return 0;
    }
    int taken = 0;
    for (int k = 0; k < n; k++)
        if (ring_remove(def, out[k], kConsoleRing)) out[taken++] = out[k];
    return taken;
}

uint32_t object_id(const void* obj) {
    __try {
        return obj ? rd<uint32_t>(obj, kObjId) : 0;
    } __except (seh_filter(GetExceptionInformation())) {
        return 0;
    }
}

bool object_set_id(void* obj, uint32_t id) {
    __try {
        if (!obj) return false;
        wr<uint32_t>(obj, kObjId, id);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

uint32_t next_object_id(void* def) {
    __try {
        if (!def) return 0;
        const uint32_t id = rd<uint32_t>(def, kDefIdCounter) + 1;
        if (!id) return 0; // wrapped (never in practice): 0 is "no id"
        wr<uint32_t>(def, kDefIdCounter, id);
        return id;
    } __except (seh_filter(GetExceptionInformation())) {
        return 0;
    }
}

void* lookup_object_id(const GameFns& g, void* def, uint32_t id, bool* ok) {
    *ok = false;
    if (!g.find_by_id || !def) return nullptr;
    __try {
        void* r = g.find_by_id(def, id);
        *ok = true;
        return r;
    } __except (seh_filter(GetExceptionInformation())) {
        return nullptr;
    }
}

void destroy_object(void* obj) {
    __try {
        using Dtor = void*(__fastcall*)(void*, uint32_t);
        Dtor d = **reinterpret_cast<Dtor**>(obj);
        d(obj, 1);
    } __except (seh_filter(GetExceptionInformation())) {
    }
}

void* find_record(void* scene, int vehicle_id) {
    __try {
        const uint8_t* t = static_cast<uint8_t*>(scene) + kSceneRecords;
        void** arr = rd<void**>(t, 0x320);
        const uint32_t cap = rd<uint32_t>(t, 0x328), head = rd<uint32_t>(t, 0x32c), count = rd<uint32_t>(t, 0x330);
        for (uint32_t i = 0; i < count && cap; i++) {
            void* rec = arr[(head + i) % cap];
            if (rec && rd<int>(rec, 4) == vehicle_id) return rec;
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}

bool record_set(void* rec, const char* name, const double pos[3]) {
    __try {
        char* s = rd<char*>(rec, 0x68);
        const uint32_t cap = rd<uint32_t>(rec, 0x74);
        const size_t len = strlen(name);
        if (!s || cap <= len) return false;
        memcpy(s, name, len + 1);
        wr<uint32_t>(rec, 0x70, uint32_t(len));
        for (int k = 0; k < 3; k++) wr<double>(rec, 0x78 + 8 * k, pos[k]);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool record_read(void* rec, char* name, int size, double pos[3]) {
    __try {
        const char* s = rd<const char*>(rec, 0x68);
        const uint32_t len = rd<uint32_t>(rec, 0x70);
        int n = 0;
        for (; s && n < size - 1 && n < int(len); n++) name[n] = s[n];
        name[n] = 0;
        for (int k = 0; k < 3; k++) pos[k] = rd<double>(rec, 0x78 + 8 * k);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        name[0] = 0;
        return false;
    }
}

uintptr_t peek_qword(const void* p) {
    __try {
        return *static_cast<const uintptr_t*>(p);
    } __except (seh_filter(GetExceptionInformation())) {
        return 0;
    }
}

namespace {
struct Section {
    uintptr_t start;
    size_t size;
    bool exec;
};
int image_sections(uintptr_t base, Section* out, int room) {
    int n = 0;
    __try {
        const uint8_t* b = reinterpret_cast<const uint8_t*>(base);
        const uint32_t pe = *reinterpret_cast<const uint32_t*>(b + 0x3c);
        const uint16_t count = *reinterpret_cast<const uint16_t*>(b + pe + 6);
        const uint16_t opt = *reinterpret_cast<const uint16_t*>(b + pe + 20);
        for (int i = 0; i < count && n < room; i++) {
            const uint8_t* s = b + pe + 24 + opt + i * 40;
            const uint32_t vsize = *reinterpret_cast<const uint32_t*>(s + 8), va = *reinterpret_cast<const uint32_t*>(s + 12);
            const uint32_t flags = *reinterpret_cast<const uint32_t*>(s + 36);
            out[n++] = {base + va, vsize, (flags & 0x20000000) != 0};
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return n;
}

uintptr_t find_bytes(uintptr_t start, size_t size, const uint8_t* pat, const char* mask, size_t len, size_t align) {
    __try {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(start);
        for (size_t i = 0; i + len <= size; i += align) {
            size_t k = 0;
            for (; k < len; k++)
                if (mask[k] != '?' && p[i + k] != pat[k]) break;
            if (k == len) return start + i;
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return 0;
}

uintptr_t find_u32_at(uintptr_t start, size_t size, uint32_t v, size_t from_off, uint32_t sig_at_minus) {
    // a COL: u32 signature 1 at +0, TypeDescriptor rva at +12 (we search for the rva and check the signature)
    __try {
        for (size_t i = 12; i + 4 <= size; i += 4) {
            if (*reinterpret_cast<const uint32_t*>(start + i) != v) continue;
            if (*reinterpret_cast<const uint32_t*>(start + i - 12) == sig_at_minus &&
                *reinterpret_cast<const uint32_t*>(start + i - 8) == from_off)
                return start + i - 12;
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return 0;
}
} // namespace

uintptr_t rtti_vtable(uintptr_t base, const char* mangled) {
    Section secs[32];
    const int n = image_sections(base, secs, 32);
    const size_t len = strlen(mangled) + 1; // include the terminating zero
    uintptr_t name = 0;
    char mask[256]; // every byte must match

    if (len >= sizeof mask) return 0;
    memset(mask, 'x', len);
    mask[len] = 0;
    for (int i = 0; i < n && !name; i++)
        if (!secs[i].exec) name = find_bytes(secs[i].start, secs[i].size, reinterpret_cast<const uint8_t*>(mangled), mask, len, 1);
    if (!name) return 0;
    const uint32_t td_rva = uint32_t(name - 16 - base);
    uintptr_t col = 0;
    for (int i = 0; i < n && !col; i++)
        if (!secs[i].exec) col = find_u32_at(secs[i].start, secs[i].size, td_rva, 0, 1);
    if (!col) return 0;
    const uint64_t want = col;
    for (int i = 0; i < n; i++) {
        if (secs[i].exec) continue;
        const uintptr_t at = find_bytes(secs[i].start, secs[i].size, reinterpret_cast<const uint8_t*>(&want), "xxxxxxxx", 8, 8);
        if (at) return at + 8;
    }
    return 0;
}

uintptr_t find_code(uintptr_t base, const uint8_t* pattern, const char* mask) {
    Section secs[32];
    const int n = image_sections(base, secs, 32);
    const size_t len = strlen(mask);
    for (int i = 0; i < n; i++) {
        if (!secs[i].exec) continue;
        if (uintptr_t at = find_bytes(secs[i].start, secs[i].size, pattern, mask, len, 1)) return at;
    }
    return 0;
}

bool poke_matrix(void* obj, const double m[16]) {
    __try {
        const int chk[] = {0, 1, 2, 8, 9, 10, 12, 13, 14};
        for (int i : chk)
            if (!(m[i] > -1e7 && m[i] < 1e7)) return false; // NaN or absurd: never write it
        double* d = reinterpret_cast<double*>(static_cast<uint8_t*>(obj) + 8);
        const int idx[] = {0, 1, 2, 8, 9, 10, 12, 13, 14};
        for (int i : idx) d[i] = m[i];
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

namespace {
// A ring of object pointers embedded in the scene at off: {arr, u32 cap, u32 head, u32 count}.
void* ring_find_u32(const uint8_t* ring, size_t key_off, uint32_t key) {
    void** arr = rd<void**>(ring, 0);
    const uint32_t cap = rd<uint32_t>(ring, 8), head = rd<uint32_t>(ring, 12), count = rd<uint32_t>(ring, 16);
    for (uint32_t i = 0; i < count && cap; i++) {
        void* e = arr[(head + i) % cap];
        if (e && rd<uint32_t>(e, key_off) == key) return e;
    }
    return nullptr;
}
} // namespace

void* find_group(void* scene, int vehicle_id) {
    __try {
        const uint8_t* s = static_cast<const uint8_t*>(scene);
        void* veh = ring_find_u32(s + 0x30, 4, uint32_t(vehicle_id));
        if (!veh) return nullptr;
        const uint32_t gid = rd<uint32_t>(veh, 8);
        return ring_find_u32(s + 0x18, 0xc4, gid);
    } __except (seh_filter(GetExceptionInformation())) {
        return nullptr;
    }
}

bool group_set(void* g, const char* name, const double pos[3]) {
    __try {
        char* s = rd<char*>(g, 0x18);
        const uint32_t cap = rd<uint32_t>(g, 0x24);
        const size_t len = strlen(name);
        if (!s || cap <= len) return false;
        memcpy(s, name, len + 1);
        wr<uint32_t>(g, 0x20, uint32_t(len));
        for (int k = 0; k < 3; k++) wr<double>(g, 0x28 + 8 * k, pos[k]);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool group_read(void* g, char* name, int size, double pos[3]) {
    __try {
        const char* s = rd<const char*>(g, 0x18);
        const uint32_t len = rd<uint32_t>(g, 0x20);
        int n = 0;
        for (; s && n < size - 1 && n < int(len); n++) name[n] = s[n];
        name[n] = 0;
        for (int k = 0; k < 3; k++) pos[k] = rd<double>(g, 0x28 + 8 * k);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        name[0] = 0;
        return false;
    }
}

bool read_doubles(const void* p, double* out, int n) {
    __try {
        memcpy(out, p, sizeof(double) * n);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool read_ints(const void* p, int* out, int n) {
    __try {
        memcpy(out, p, sizeof(int) * n);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool poke_size(void* obj, const float dims[3]) {
    for (int i = 0; i < 3; i++)
        if (!(dims[i] >= 0.5f && dims[i] <= 2000.f)) return false;
    __try {
        memcpy(static_cast<uint8_t*>(obj) + 0x200, dims, sizeof(float) * 3);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool grid_source_ok(const void* src, const float dims[3]) {
    return grid_ok(static_cast<const uint8_t*>(src), "edit1", 5, dims);
}

bool console_source_ok(const void* src) { return console_ok(static_cast<const uint8_t*>(src)); }

void* find_record_named(void* scene, const char* name, int skip_vid, int* vid_out) {
    const size_t len = strlen(name);
    __try {
        const uint8_t* t = static_cast<uint8_t*>(scene) + kSceneRecords;
        void** arr = rd<void**>(t, 0x320);
        const uint32_t cap = rd<uint32_t>(t, 0x328), head = rd<uint32_t>(t, 0x32c), count = rd<uint32_t>(t, 0x330);
        for (uint32_t i = 0; i < count && cap; i++) {
            void* rec = arr[(head + i) % cap];
            if (!rec || rd<int>(rec, 4) == skip_vid) continue;
            const char* s = rd<const char*>(rec, 0x68);
            if (s && rd<uint32_t>(rec, 0x70) == len && !memcmp(s, name, len)) {
                *vid_out = rd<int>(rec, 4);
                return rec;
            }
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}

int string_read(const void* obj, size_t off, char* out, int size, uint32_t* cap) {
    __try {
        const char* s = rd<const char*>(obj, off);
        const uint32_t len = rd<uint32_t>(obj, off + 8);
        *cap = rd<uint32_t>(obj, off + 12);
        if (!s || int(len) >= size) return -1;
        memcpy(out, s, len);
        out[len] = 0;
        return int(len);
    } __except (seh_filter(GetExceptionInformation())) {
        return -1;
    }
}

bool scene_has_vehicle(void* scene, int vehicle_id) {
    __try {
        return ring_find_u32(static_cast<const uint8_t*>(scene) + 0x30, 4, uint32_t(vehicle_id)) != nullptr;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

namespace {
void* scene_region(uintptr_t base, size_t size, uintptr_t vt, int vid) {
    __try {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(base);
        for (size_t i = 0, n = size / 8; i < n; i++)
            if (q[i] == vt && scene_has_vehicle(const_cast<uint64_t*>(q + i), vid)) return const_cast<uint64_t*>(q + i);
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}
} // namespace

void* find_scene(uintptr_t vt, int vehicle_id) {
    return each_region([vt, vehicle_id](uintptr_t b, size_t s) { return scene_region(b, s, vt, vehicle_id); });
}

namespace {
// Assign text to the {ptr, u32 len, u32 cap} string at off: in place if it fits, else a fresh aligned buffer.
bool assign_string(const GameFns& g, void* obj, size_t off, const char* text) {
    const size_t len = strlen(text);
    char* s = rd<char*>(obj, off);
    const uint32_t cap = rd<uint32_t>(obj, off + 12);
    if (s && cap > len) {
        memcpy(s, text, len + 1);
        wr<uint32_t>(obj, off + 8, uint32_t(len));
        return true;
    }
    return set_string(g, static_cast<uint8_t*>(obj), off, text);
}

bool name_is(const void* obj, size_t off, const char* name, size_t len) {
    const char* s = rd<const char*>(obj, off);
    return s && rd<uint32_t>(obj, off + 8) == len && !memcmp(s, name, len);
}
} // namespace

int rename_links(const GameFns& g, void* scene, const char* from, const char* to, const double pos[3],
                 void (*on_vid)(int vid, void* ctx), void* ctx) {
    const size_t flen = strlen(from);
    int n = 0;
    __try {
        const uint8_t* sc = static_cast<const uint8_t*>(scene);
        // vehicle records: ring at scene+kSceneRecords+0x320, name at +0x68, position at +0x78
        {
            const uint8_t* t = sc + kSceneRecords + 0x320;
            void** arr = rd<void**>(t, 0);
            const uint32_t cap = rd<uint32_t>(t, 8), head = rd<uint32_t>(t, 12), count = rd<uint32_t>(t, 16);
            for (uint32_t i = 0; i < count && cap; i++) {
                void* rec = arr[(head + i) % cap];
                if (!rec || !name_is(rec, 0x68, from, flen)) continue;
                if (!assign_string(g, rec, 0x68, to)) continue;
                for (int k = 0; k < 3; k++) wr<double>(rec, 0x78 + 8 * k, pos[k]);
                if (on_vid) on_vid(rd<int>(rec, 4), ctx);
                n++;
            }
        }
        // vehicle groups: ring at scene+0x18, name at +0x18, position at +0x28
        {
            const uint8_t* t = sc + 0x18;
            void** arr = rd<void**>(t, 0);
            const uint32_t cap = rd<uint32_t>(t, 8), head = rd<uint32_t>(t, 12), count = rd<uint32_t>(t, 16);
            for (uint32_t i = 0; i < count && cap; i++) {
                void* grp = arr[(head + i) % cap];
                if (!grp || !name_is(grp, 0x18, from, flen)) continue;
                if (!assign_string(g, grp, 0x18, to)) continue;
                for (int k = 0; k < 3; k++) wr<double>(grp, 0x28 + 8 * k, pos[k]);
                n++;
            }
        }
    } __except (seh_filter(GetExceptionInformation())) {
        return -1;
    }
    return n;
}

bool object_is(const void* obj, uintptr_t vt, size_t name_off, const char* name) {
    __try {
        return obj && rd<uintptr_t>(obj, 0) == vt && name_is(obj, name_off, name, strlen(name));
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool chain_ok(const void* rb, const void* body, int vid) {
    __try {
        const uint8_t* wrap = rd<const uint8_t*>(rb, 0x1f8);
        if (!wrap) return false;
        const uint8_t* back = rd<const uint8_t*>(wrap, 0xc0);
        return back == static_cast<const uint8_t*>(body) + kBodyLink && rd<int>(body, kBodyVid) == vid;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

namespace {
bool scene_has_all(void* scene, const int* vids, int n) {
    for (int i = 0; i < n; i++)
        if (!scene_has_vehicle(scene, vids[i])) return false;
    return n > 0;
}
void* scene_all_region(uintptr_t base, size_t size, uintptr_t vt, const int* vids, int n) {
    __try {
        const uint64_t* q = reinterpret_cast<const uint64_t*>(base);
        for (size_t i = 0, m = size / 8; i < m; i++)
            if (q[i] == vt && scene_has_all(const_cast<uint64_t*>(q + i), vids, n)) return const_cast<uint64_t*>(q + i);
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return nullptr;
}
int rename_ring(const GameFns& g, const uint8_t* t, size_t name_off, size_t pos_off, const char* from, size_t flen,
                const char* to, const double* pos, int only_vid) {
    int n = 0;
    void** arr = rd<void**>(t, 0);
    const uint32_t cap = rd<uint32_t>(t, 8), head = rd<uint32_t>(t, 12), count = rd<uint32_t>(t, 16);
    for (uint32_t i = 0; i < count && cap; i++) {
        void* e = arr[(head + i) % cap];
        if (!e) continue;
        if (from && !name_is(e, name_off, from, flen)) continue;
        if (only_vid >= 0 && rd<int>(e, 4) != only_vid) continue;
        if (!assign_string(g, e, name_off, to)) continue;
        for (int k = 0; k < 3; k++) wr<double>(e, pos_off + 8 * k, pos[k]);
        n++;
    }
    return n;
}
} // namespace

void* find_scene_all(uintptr_t vt, const int* vids, int n) {
    return each_region([vt, vids, n](uintptr_t b, size_t s) { return scene_all_region(b, s, vt, vids, n); });
}

int rename_links2(const GameFns& g, void* scene, const char* from, const char* rec_name, const double rec_pos[3],
                  const char* grp_name, const double grp_pos[3]) {
    const size_t flen = strlen(from);
    __try {
        const uint8_t* sc = static_cast<const uint8_t*>(scene);
        return rename_ring(g, sc + kSceneRecords + 0x320, 0x68, 0x78, from, flen, rec_name, rec_pos, -1) +
               rename_ring(g, sc + 0x18, 0x18, 0x28, from, flen, grp_name, grp_pos, -1);
    } __except (seh_filter(GetExceptionInformation())) {
        return -1;
    }
}

bool set_vehicle_links(const GameFns& g, void* scene, int vid, const char* rec_name, const double rec_pos[3],
                       const char* grp_name, const double grp_pos[3]) {
    void* rec = find_record(scene, vid);
    void* grp = find_group(scene, vid);
    __try {
        bool ok = true;
        if (rec) {
            ok &= assign_string(g, rec, 0x68, rec_name);
            for (int k = 0; k < 3; k++) wr<double>(rec, 0x78 + 8 * k, rec_pos[k]);
        }
        if (grp) {
            ok &= assign_string(g, grp, 0x18, grp_name);
            for (int k = 0; k < 3; k++) wr<double>(grp, 0x28 + 8 * k, grp_pos[k]);
        }
        return ok && (rec || grp);
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

bool object_rename(const GameFns& g, void* obj, size_t off, const char* name) {
    __try {
        return assign_string(g, obj, off, name);
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

int seh_filter(EXCEPTION_POINTERS* ep) {
    // A read that hits a guard page (some thread's stack growth) consumes the guard. Handle it like any other bad read,
    // but put the guard back first so that thread's stack can still grow.
    const EXCEPTION_RECORD* r = ep ? ep->ExceptionRecord : nullptr;
    if (r && r->ExceptionCode == STATUS_GUARD_PAGE_VIOLATION && r->NumberParameters >= 2) {
        // The kernel already dropped PAGE_GUARD. Re-arm it only on a plain read/write page (a thread stack's guard
        // page), always as exactly PAGE_READWRITE | PAGE_GUARD; any other page is left as it is.
        void* page = reinterpret_cast<void*>(r->ExceptionInformation[1]);
        MEMORY_BASIC_INFORMATION mi;
        DWORD old = 0;
        if (VirtualQuery(page, &mi, sizeof mi) && mi.State == MEM_COMMIT && !(mi.Protect & PAGE_GUARD) &&
            (mi.Protect & 0xff) == PAGE_READWRITE)
            VirtualProtect(page, 1, PAGE_READWRITE | PAGE_GUARD, &old);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

bool clear_pointer(void* obj, size_t off) {
    __try {
        wr<void*>(obj, off, nullptr);
        return true;
    } __except (seh_filter(GetExceptionInformation())) {
        return false;
    }
}

int records_with_prefix(void* scene, const char* prefix, int* vids, char (*names)[32], int room) {
    const size_t plen = strlen(prefix);
    int n = 0;
    __try {
        const uint8_t* t = static_cast<uint8_t*>(scene) + kSceneRecords + 0x320;
        void** arr = rd<void**>(t, 0);
        const uint32_t cap = rd<uint32_t>(t, 8), head = rd<uint32_t>(t, 12), count = rd<uint32_t>(t, 16);
        for (uint32_t i = 0; i < count && cap && n < room; i++) {
            void* rec = arr[(head + i) % cap];
            if (!rec) continue;
            const char* s = rd<const char*>(rec, 0x68);
            const uint32_t len = rd<uint32_t>(rec, 0x70);
            if (!s || len < plen || len >= 32 || memcmp(s, prefix, plen)) continue;
            memcpy(names[n], s, len);
            names[n][len] = 0;
            vids[n] = rd<int>(rec, 4);
            n++;
        }
    } __except (seh_filter(GetExceptionInformation())) {
    }
    return n;
}
