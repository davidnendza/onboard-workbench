#pragma once
// A workbench box of our own: a copy of a game edit_grid object added to the loaded tile under a ship.
// Layout facts: the vehicle record's and group's workbench links (found on build 0x6ae31989; offsets below checked
// against game build PE 0x6b17ced0, v1.15.28, and unchanged on 0x6b1c07cc (1.15.29) and 0x6b1d3ac3 (1.15.32, the
// 2026-12-12 update).
#include <cstddef>
#include <cstdint>

// Struct offsets that moved in build 0x6b17ced0 (old values from 0x6b0b0b98 in brackets).
// c_scene: vehicle record table [0x4990] (its ring is at +0x320 inside it) and tile table [0x6478].
constexpr size_t kSceneRecords = 0x4a28, kSceneTiles = 0x6510;
// Vehicle body (block component +0x28): every field from ~0x220 up moved by -0x58.
constexpr size_t kBodyLink = 0x208;    // [0x260] the physics wrapper's +0xc0 points here
constexpr size_t kBodyVid = 0x20c;     // [0x264] vehicle id
constexpr size_t kBodyWrapper = 0x6c0; // [0x718] mm_physics_scene_object_compound_shape* (null on the client copy)
constexpr size_t kBodyGrid = 0xbe8;    // [0xc40] grid transform, column-major 4x4 double
constexpr size_t kBodyMin = 0xcf8;     // [0xd50] main-hull voxel min, int3
constexpr size_t kBodyMax = 0xd04;     // [0xd5c] main-hull voxel max, int3

struct GameFns {
    uintptr_t base = 0;
    void* (*op_new)(size_t) = nullptr;            // operator new
    void* (*c_malloc)(size_t) = nullptr;          // malloc: whole objects only (operator new / delete)
    // The game's aligned allocator (header before the block): strings and arrays, freed by the destructors' free.
    void* (*aligned_alloc)(size_t size, size_t align) = nullptr;
    void (*ring_grow)(void* ring, uint32_t cap) = nullptr;
    // The game's tile-object lookup by numeric id (rva 0x5cb810 on 0x6b1d3ac3, 0x5ca5d0 on 0x6b17ced0): the first object in the definition's
    // rings whose +0x120 == id, no type check, null if none. Read-only. The client's use_workbench handler and the
    // server's spawn-from-editor handler find the workbench box with it. Null if the pattern wasn't found.
    void* (*find_by_id)(void* def, uint32_t id) = nullptr;
};

// Tile objects carry a numeric id at +0x120, unique within one tile definition: the game numbers them 1..N after
// loading (renumber rva 0x5cbdc0, 0x5cab80 before 1.15.32: def+0x08 = 0, then obj+0x120 = ++def+0x08 over all rings) and its own creators take
// ++def+0x08 too. A copy keeps its source's id, which in another tile is some other object's (2026-12-09: Return in
// the home tile despawned the ship and never opened the editor). Our copies take a fresh id the same way.
constexpr size_t kObjId = 0x120, kDefIdCounter = 0x08;
uint32_t object_id(const void* obj); // 0 if unreadable
bool object_set_id(void* obj, uint32_t id);
// ++(def+0x08), written back; 0 on fault.
uint32_t next_object_id(void* def);
// g.find_by_id(def, id), SEH-guarded. ok = false if it couldn't be called (not resolved, or faulted).
void* lookup_object_id(const GameFns& g, void* def, uint32_t id, bool* ok);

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
// The per-vehicle workbench record (rec+4 == vehicle id) in the c_scene record table (kSceneRecords), or null.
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
// rb -> wrapper (+0x1f8) -> vehicle body (+0xc0 points at body+kBodyLink) and body+kBodyVid == vid: the chain still holds.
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
