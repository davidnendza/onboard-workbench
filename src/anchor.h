#pragma once
// A workbench box of our own: a copy of a game edit_grid object added to the loaded tile under a ship.
// Layout facts (build 0x6ae31989): reference-vehicle-workbench-link in the vault.
#include <cstdint>

struct GameFns {
    uintptr_t base = 0;
    void* (*op_new)(size_t) = nullptr;            // operator new
    void* (*c_malloc)(size_t) = nullptr;          // malloc: whole objects only (operator new / delete)
    // The game's aligned allocator (header before the block): strings and arrays, freed by the destructors' free.
    void* (*aligned_alloc)(size_t size, size_t align) = nullptr;
    void (*ring_grow)(void* ring, uint32_t cap) = nullptr;
};

// First heap object whose vtable is vt (8-aligned qword scan), or null.
void* find_object(uintptr_t vt);
// An edit_grid we can copy safely: named src_name, size dims, no +0x228 sub-object, no +0x1c0 array.
void* find_grid_source(uintptr_t vt_grid, const char* src_name, const float dims[3]);
// The loaded c_scene_tile_definition of cell (cx, cz), or null if no tile or not loaded. inst gets the instance.
void* tile_loaded_def(void* scene, int cx, int cz, void** inst);
// Copy src with its own heap buffers and a new name. Null on failure.
void* clone_grid(const GameFns& g, const void* src, const char* name);
// Tile definition object rings: edit_grid at +0xd0, interactable (consoles) at +0xe8.
constexpr size_t kGridRing = 0xd0, kConsoleRing = 0xe8;
bool ring_append(const GameFns& g, void* def, void* obj, size_t ring = kGridRing);
bool ring_has(void* def, void* obj, size_t ring = kGridRing);
bool ring_remove(void* def, void* obj, size_t ring = kGridRing);
// Takes every console (vtable vt_inter) in the tile's console ring whose target name (+0x240) starts with prefix out of
// the ring, keeping the others' order; returns them in ring order (at most room). Used to keep our consoles out of the
// game's tile-state save, which writes a fixed-size record per console.
int take_prefixed_consoles(void* def, uintptr_t vt_inter, const char* prefix, void** out, int room);
// A workbench console (interactable labelled "Workbench") we can copy safely, or null.
void* find_console_source(uintptr_t vt_interactable);
// Copy a console with its own buffers: id name, target box name, +0x250 = target box object.
void* clone_console(const GameFns& g, const void* src, const char* name, const char* target, void* target_obj);
void destroy_object(void* obj); // virtual destructor with delete
// The per-vehicle workbench record (rec+4 == vehicle id) in c_scene+0x4990, or null.
void* find_record(void* scene, int vehicle_id);
bool record_set(void* rec, const char* name, const double pos[3]);
bool record_read(void* rec, char* name, int size, double pos[3]);
// The qword at p (0 if unreadable).
uintptr_t peek_qword(const void* p);
// Find things in the game image at runtime so a game update doesn't break the mod.
// The live vtable of an RTTI class (mangled name like ".?AUc_scene@@"), or 0.
uintptr_t rtti_vtable(uintptr_t image_base, const char* mangled);
// First match of a byte pattern in executable sections ('?' in mask = any byte), or 0.
uintptr_t find_code(uintptr_t image_base, const uint8_t* pattern, const char* mask);
// Write the yaw rotation + position of a scene object's +0x08 matrix (SEH-guarded).
bool poke_matrix(void* obj, const double m[16]);
// The vehicle's group object (scene+0x18 ring, matched on +0xc4 == the group id of the scene+0x30 vehicle entry with
// +4 == vehicle id). The server's "return to workbench" reads its +0x18 name and +0x28 position. Null if not found.
void* find_group(void* scene, int vehicle_id);
bool group_set(void* group, const char* name, const double pos[3]);
bool group_read(void* group, char* name, int size, double pos[3]);
// Read n doubles at p (false if unreadable).
bool read_doubles(const void* p, double* out, int n);
bool read_ints(const void* p, int* out, int n);
// Writes an edit_grid's float32 size (+0x200); refuses non-finite or absurd values. Confirmed in game 2026-11-22: the
// return check, the editor's area and the respawn all use it.
bool poke_size(void* obj, const float dims[3]);
// Re-check a copy source right before cloning (it may have been freed since the scan).
bool grid_source_ok(const void* src, const float dims[3]);
bool console_source_ok(const void* src);
// A record (vehicle record ring) whose box name is name and whose vehicle id is not skip_vid, or null.
void* find_record_named(void* scene, const char* name, int skip_vid, int* vid_out);
// Exact name bytes of a record/group string (up to size-1 chars); returns the string length (or -1) and its capacity.
int string_read(const void* obj, size_t off, char* out, int size, uint32_t* cap);
// The live c_scene: the candidate must have the scene vtable AND a vehicle ring holding vehicle_id.
bool scene_has_vehicle(void* scene, int vehicle_id);
// The live c_scene: vtable vt and its vehicle ring holds vehicle_id (a freed scene from an old world won't).
void* find_scene(uintptr_t vt, int vehicle_id);
// Point every record AND group whose box name is `from` at (to, pos). Strings that are too small get a fresh buffer
// from the game's aligned allocator (the old one is left alone: a few bytes leak). Returns the number renamed, -1 on
// fault. Vehicle id of each renamed record is passed to on_vid (may be null).
int rename_links(const GameFns& g, void* scene, const char* from, const char* to, const double pos[3],
                 void (*on_vid)(int vid, void* ctx), void* ctx);
// Our clone check: vtable vt and the {ptr,len} string at name_off equals name.
bool object_is(const void* obj, uintptr_t vt, size_t name_off, const char* name);
// rb -> wrapper (+0x1f8) -> vehicle body (+0xc0 points at body+0x260) and body+0x264 == vid: the chain still holds.
bool chain_ok(const void* rb, const void* body, int vid);
// Like find_scene, but every id in vids must be in the scene's vehicle ring.
void* find_scene_all(uintptr_t vt, const int* vids, int n);
// Rename every record whose box name is `from` to (rec_name, rec_pos) and every group to (grp_name, grp_pos).
int rename_links2(const GameFns& g, void* scene, const char* from, const char* rec_name, const double rec_pos[3],
                  const char* grp_name, const double grp_pos[3]);
// The same for ONE vehicle's record and group only.
bool set_vehicle_links(const GameFns& g, void* scene, int vid, const char* rec_name, const double rec_pos[3],
                       const char* grp_name, const double grp_pos[3]);
// Rename the {ptr,len,cap} string at off of a game object (fresh aligned buffer if it doesn't fit).
bool object_rename(const GameFns& g, void* obj, size_t off, const char* name);
// SEH filter for our read guards: handle access violations, but let guard-page hits (another thread's stack growth)
// go on to their real handler.
struct _EXCEPTION_POINTERS;
int seh_filter(struct _EXCEPTION_POINTERS* ep);
// Write nullptr into the pointer field at off (SEH-guarded).
bool clear_pointer(void* obj, size_t off);
// Vehicle records whose box name starts with prefix: fills vids/names (up to room); returns the count.
int records_with_prefix(void* scene, const char* prefix, int* vids, char (*names)[32], int room);
