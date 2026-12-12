#pragma once
#include <cstdint>

// One edit-area copy: the 4x4 double matrix (row-major; rows = the box's local axes in world space,
// m[12..14] = box centre) and the float32 size triple it sits before. layout = bytes from matrix to size:
// 504 = tile template or world copy, 128 = the one shared "active workbench" struct.
struct AreaHit {
    double* m;
    float* size;
    int size_index;
    int layout;
};

// A dynamic Bullet body: R = basis (rows), columns are the body's axes in world space.
struct BodySnap {
    const void* ptr;
    double R[9];
    double pos[3];
};

int scan_edit_areas(const float (*sizes)[3], int nsizes, AreaHit* out, int room);
bool read_area(const AreaHit& h, const float dims[3], double m[16]);
bool write_area(const AreaHit& h, const float dims[3], const double m[16]);
int read_bodies(const void* world, BodySnap* out, int room);
// 1 = ref is in the world's body list (out filled), 0 = not there, -1 = fault while reading.
int watch_body(const void* world, const void* ref, BodySnap* out);

// A placed Ship Workbench block (definition id "refit_ship_workbench") on a vehicle that has physics.
// Chain (found on build 0x6ae31989, reference-vehicle-component-memory; checked on 0x6b17ced0
// and 0x6b1d3ac3): component +0x58
// definition (+0x288 id string {ptr, u32 len}), +0x28 vehicle body, body +kBodyWrapper physics wrapper, wrapper +0xb8
// btRigidBody; +0x18 voxel ints.
struct BlockHit {
    const void* comp;
    const void* rb;
    int voxel[3];
    double pos[3]; // rigid body origin at scan time
    int vid;       // vehicle id (vehicle body +kBodyVid)
    const void* body; // the vehicle body (block +0x28); +kBodyGrid = its grid transform (column-major 4x4)
    uintptr_t vt;     // the component's vtable (which class the part type made)
};
// Pose of a rigid body (basis rows, origin); false if unreadable.
bool read_pose(const void* rb, BodySnap* out);
// Also collects up to char_room objects whose vtable is vt_char (characters) into chars / *nchars.
// vts: sorted vtables of every vehicle component class; a hit is any of them whose definition id is `id` (the part
// type decides the class, e.g. sign for type 28, basic for type 9; the fields used here sit in the shared base).
int scan_blocks(const uintptr_t* vts, int nvts, uintptr_t vt_rb, const char* id, BlockHit* out, int room, uintptr_t vt_char,
                const void** chars, int char_room, int* nchars);
// The MSVC RTTI class name behind a vtable ("" if unreadable). buf gets the mangled name.
void rtti_name(uintptr_t vtable, uintptr_t image_base, char* buf, int size);
