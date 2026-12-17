// Onboard Workbench: every vehicle carrying an Onboard Workbench block (shipped in this mod's game/ folder) gets its
// own workbench that travels with it. (Internal names still say "refit": the project began as "Ship Refit", and the
// box names refit_XXXXXX are stored in saves and origins.txt, so they stay.)
//
// No keys needed. Every 2 s a worker scans for Ship Workbench blocks on ships that have physics. For each such
// ship the mod copies a game workbench box (edit_grid) and a "Workbench" console into the loaded tile under the
// ship, and points the ship's two workbench links at them: the vehicle record (read by the client's "Return To
// Workbench" prompt) and the vehicle group (read by the server when you press the key). The box and console move
// with the ship every game tick, hopping into the next tile as the ship crosses tile borders.
// Return to workbench: the hull jumps or leaves the world, so the box freezes where the ship was. The respawn lands
// in it carrying the same box name, which is how the mod finds it again.
// The hotkey (F8) turns the whole thing off: links go back to the original workbench, the copies are removed.
//
// Lifetime: the game tells us when things die. Destructor hooks on the game state
// (world teardown) and edit_grid/interactable objects run BEFORE the memory is freed and, under the same lock as
// tick(), clear every pointer we hold into it. A tile unload deletes our box and console through those same
// destructors (the tile definition's destructor deletes every object in its rings), so a.obj/a.con are cleared
// before the tile definition goes; a.def is only ever used while a.obj is set. Scans carry the world generation
// and an object-free counter; stale results are thrown away. Game objects are touched only on the game thread in
// tick(), only while physics is stepping, and only after an identity check (vtable + our name).
// Layout facts (checked on game build PE 0x6b17ced0, v1.15.28, again on 0x6b1c07cc, 2026-12-11, and on 0x6b1d3ac3,
// v1.15.32, 2026-12-12): the vehicle record and group workbench links, the block -> vehicle body -> physics chain
// (see scan.h), and the rules above for touching game memory safely.
#include <algorithm>
#include "game.h"
#include "hooks.h"
#include "input_bindings.h"
#include "log.h"
#include "scan.h"
#include "anchor.h"
#include "sdk.h"
#include "sdk_v2.hpp"
#include "gl_text.h"
#include "game_addrs.h"
#include "present.h"

#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr double kPi = 3.14159265358979;

// One lock for everything that touches our anchors: tick() and the destructor hooks (any thread).
std::recursive_mutex g_mu;
uint64_t g_gen = 1;                          // world generation, bumped when the game state is destroyed
std::atomic<uint64_t> g_free_epoch{0};       // bumped whenever a box or console object is destroyed

// ---- physics hook: heartbeat only ----
// btDiscreteDynamicsWorld::integrateTransforms (its vtable slot 35), builds 0x6b17ced0, 0x6b1c07cc and 0x6b1d3ac3
// (0x136200 on 0x6b0b0b98). The RVA is the one on build 0x6b21ad68; addr_find::live finds it on the running build.
constexpr uintptr_t kIntegrateRva = 0x13e4d0;
constexpr uint8_t kIntegratePrologue[] = {0x48, 0x8b, 0xc4, 0x48, 0x89, 0x58, 0x08, 0x48,
                                          0x89, 0x70, 0x10, 0x48, 0x89, 0x78, 0x18, 0x4c};
using IntegrateFn = void(__fastcall*)(void*, double);
IntegrateFn g_integrate = nullptr;
std::atomic<ULONGLONG> g_last_step{0};
std::atomic<uint64_t> g_steps{0};
std::atomic<void*> g_world{nullptr};

void __fastcall integrate_detour(void* world, double dt) {
    g_last_step.store(GetTickCount64(), std::memory_order_relaxed);
    g_steps.fetch_add(1, std::memory_order_relaxed);
    g_world.store(world, std::memory_order_relaxed);
    g_integrate(world, dt);
}

bool install_physics_hook() {
    auto* at = reinterpret_cast<uint8_t*>(addr_find::live(kIntegrateRva));
    if (!at || !addr_find::same(kIntegrateRva, kIntegratePrologue, sizeof kIntegratePrologue)) {
        swlog("integrateTransforms at +%llx doesn't match (game updated, or another mod hooks it); refit is off",
              static_cast<unsigned long long>(kIntegrateRva));
        return false;
    }
    return hook_address(reinterpret_cast<uintptr_t>(at), reinterpret_cast<void*>(&integrate_detour),
                        reinterpret_cast<void**>(&g_integrate));
}
HookRegistrar g_reg_phys{{"refit physics heartbeat", false, &install_physics_hook}};

bool physics_running() { return GetTickCount64() - g_last_step.load(std::memory_order_relaxed) < 500; }

// ---- game lookups (resolved at setup) ----
uintptr_t g_vt_sign = 0, g_vt_rigid = 0, g_vt_scene = 0, g_vt_grid = 0, g_vt_tdef = 0, g_vt_inter = 0;
// Every vehicle component class: the Ship Workbench part may be any part type (cube sign = type 28, mini model =
// type 9); the scan matches the definition id, not the class.
std::vector<uintptr_t> g_vt_comps;
const char* const kCompClasses[] = {"base", "basic", "basic_dynamic", "block", "buoyancy", "button", "camera", "composite",
    "connector", "data_logger", "door", "door_custom", "door_dock", "door_manual", "door_manual_sliding", "dynamic_base",
    "electric", "engine", "extended_base", "fire", "fish_finder", "flag", "flare_launcher", "force_emitter",
    "friction_block", "gyro", "handle", "heater", "indicator", "inventory", "jet_engine", "ladder", "light",
    "light_dynamic", "lobster_pot", "logic_gate", "lua", "lua_base", "magall", "metadata", "microprocessor",
    "modular_engine", "monitor", "multibody", "nuclear", "oil_rig", "parachute", "pump", "radar", "rope_hook", "rudder",
    "rx", "scope", "seat", "sign", "ski", "solid_rocket", "sonar", "stabilizer", "steam", "tool", "torque", "train",
    "transmission_line", "water", "weapon", "wheel", "wheel_advanced", "winch"};
uintptr_t g_vt_char = 0; // c_scene_object_character: +0x08 world matrix, translation at +0x68
// Game states (c_application_state_game +kAppCurrentState = the current one; confirmed 2026-11-19: simulation ->
// vehicle_editor while the workbench editor is open). c_scene is embedded in the application state at +kSceneInApp.
// Build 0x6b17ced0: both moved by -0x60 (were 0x350 and 0x120c0 on 0x6b0b0b98); unchanged on 0x6b1d3ac3.
uintptr_t g_vt_app = 0, g_vt_sim = 0;
constexpr size_t kSceneInApp = 0x12060, kAppCurrentState = 0x2f0;
GameFns g_fns;
bool g_ok = false;
// The fixed struct offsets (anchor.h, kSceneInApp, kAppCurrentState) were checked against this exe build only
// (0x6b21ad68 = v1.15.33, the 2026-12-16 update; same offsets as 0x6b1d3ac3 = v1.15.32, checked by how often the game code
// uses each one; that build had the same data layout as 0x6b1c07cc and v1.15.28 = 0x6b17ced0, code moved).
// Any other build: the mod stays off instead of writing through offsets that may have moved.
// Keep this gate even though the code addresses are found at run time (addr_find): no run-time check pins the ~30-40
// struct offsets, so the mod stays locked to the build they were verified on.
constexpr uint32_t kGameBuild = 0x6b21ad68;
constexpr char kBlockId[] = "onboard_workbench"; // the part's definition id (game/data/definitions/<id>.xml)
constexpr char kNamePrefix[] = "refit_";
constexpr int kMaxAnchors = 16;
const float kBoxDims[3] = {7.5f, 7.5f, 15.f}; // the size of the box we copy (the Coastguard dock's "edit1")

// ---- per-ship workbench ----
enum class AState { following, frozen };
struct Anchor {
    std::string name;            // our box name ("refit_N"), also written into the ship's links
    int vid = 0;                 // the ship's vehicle id (changes on every respawn)
    const void* rb = nullptr;    // hull rigid body (null while the ship is gone)
    const void* body = nullptr;  // vehicle body (block +0x28), for the vehicle transform
    int voxel[3] = {};           // the block's voxel position on the ship
    void* obj = nullptr;         // our box (edit_grid) in tile (cx, cz); null once the game freed it
    void* con = nullptr;         // our console (interactable), same tile
    void* def = nullptr;         // the loaded tile definition holding them
    int cx = 0, cz = 0;
    double rel_R[9] = {}, rel_p[3] = {}; // box in the hull frame
    double con_rel[3] = {};              // console (above the block, at the top of the box) in the hull frame
    float dims[3] = {7.5f, 7.5f, 15.f};  // our box's size (fitted to the ship: hull bounds + margin)
    double blk_rel[3] = {};              // the Ship Workbench block in the hull frame
    double box[16] = {};                 // box, world coordinates (last written / frozen)
    BodySnap last{};
    bool have_last = false;
    AState st = AState::following;
    int no_block_scans = 0; // consecutive scans that saw our respawn without a Ship Workbench block
    int idle_scans = 0;     // consecutive scans while frozen with no vehicle naming the box
    bool inactive = false;  // kept live but not followed (turned off / no original to return to)
    bool links_ok = false;  // the ship's links are known to point at our box in its current tile
    bool jumped = false;    // frozen by a jump (return to workbench: the hull goes home first) - only a respawn re-attaches
    // Return To Workbench only at the block: while nobody stands at it the ship's links point at its original
    // workbench (gated); someone within reach of the block links the ship to our box again.
    bool gated = false;
    ULONGLONG near_ms = 0;     // last time someone was within reach of the block
    ULONGLONG gate_try_ms = 0;
    int gone_scans = 0;     // consecutive scans (outside the editor) frozen with the ship gone and no vehicle naming us
    int stay_scans = 0;     // consecutive scans (outside the editor) a jump-frozen ship was still in the world
    bool stay_seen = false; // seen in the current scan (once per scan, even with several blocks)
    bool linked_at_freeze = false; // the ship left while its links named our box: a return into it, keep the box
    int sim_scans = 0;      // scans in plain simulation since the box froze (bounds the "someone near" veto)
    // Last id-lookup result logged by box_findable (logged again only when it changes).
    uint32_t chk_id = 0;
    const void* chk_hit = nullptr;
    const void* chk_def = nullptr;
    const char* chk_why = nullptr;
    uint64_t retry_tick = 0; // a box we had to drop because the ship couldn't be linked to it: rebuild no sooner (g_ticks)
    int drops = 0;           // boxes dropped in a row that way (3: no more; each one stays in its tile until it unloads)
};
std::vector<Anchor> g_anchors;

// The ship's links before we bound it, per box name. Box names are unique ("refit_" + 6 hex digits), so this map is
// kept across worlds and game sessions in the mod's storage file origins.txt (a save made while a ship is bound
// must still be undoable later).
struct Orig {
    std::string rec_name, grp_name;
    double rec_pos[3], grp_pos[3];
};
std::vector<std::pair<std::string, Orig>> g_origs;
constexpr wchar_t kOriginsFile[] = L"origins.txt";
const Orig* orig_of(const std::string& box) {
    for (auto& o : g_origs)
        if (o.first == box) return &o.second;
    return nullptr;
}
void save_origs() {
    std::string out;
    char line[512];
    for (auto& e : g_origs) {
        const Orig& o = e.second;
        snprintf(line, sizeof line, "%s\t%s\t%.3f\t%.3f\t%.3f\t%s\t%.3f\t%.3f\t%.3f\n", e.first.c_str(), o.rec_name.c_str(),
                 o.rec_pos[0], o.rec_pos[1], o.rec_pos[2], o.grp_name.c_str(), o.grp_pos[0], o.grp_pos[1], o.grp_pos[2]);
        out += line;
    }
    if (swml2::write(kOriginsFile, out.data(), static_cast<uint32_t>(out.size())) != SWML_OK) swlog("couldn't write origins.txt");
}
void load_origs() {
    std::vector<uint8_t> bytes;
    if (swml2::read(kOriginsFile, bytes) != SWML_OK) return;
    std::string text(bytes.begin(), bytes.end());
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find('\n', at);
        if (end == std::string::npos) end = text.size();
        const std::string ln = text.substr(at, end - at);
        at = end + 1;
        std::vector<std::string> f;
        for (size_t p0 = 0;;) {
            const size_t t = ln.find('\t', p0);
            f.push_back(ln.substr(p0, t == std::string::npos ? std::string::npos : t - p0));
            if (t == std::string::npos) break;
            p0 = t + 1;
        }
        if (f.size() != 9 || f[0].empty()) continue;
        if (!strncmp(f[1].c_str(), kNamePrefix, strlen(kNamePrefix)) || !strncmp(f[5].c_str(), kNamePrefix, strlen(kNamePrefix)))
            continue; // one of our own names is never an original (v0.6.2 could store "refit_retired")
        Orig o{};
        o.rec_name = f[1], o.grp_name = f[5];
        for (int k = 0; k < 3; k++) o.rec_pos[k] = atof(f[2 + k].c_str()), o.grp_pos[k] = atof(f[6 + k].c_str());
        g_origs.emplace_back(f[0], o);
    }
    swlog("origins.txt: %zu ship originals", g_origs.size());
}
void remember_orig(const std::string& box, const Orig& o) {
    bool found = false;
    for (auto& e : g_origs)
        if (e.first == box) e.second = o, found = true;
    if (!found) g_origs.emplace_back(box, o);
    save_origs();
}
void forget_orig(const std::string& box) {
    for (size_t i = 0; i < g_origs.size(); i++)
        if (g_origs[i].first == box) {
            g_origs.erase(g_origs.begin() + i);
            save_origs();
            return;
        }
}

void g_backoff_clear();
void g_last_src_clear();
void g_chars_clear();
void* g_scene = nullptr;
void* g_scene_world = nullptr;

// True only when the game is verifiably in plain simulation (not the vehicle editor, spawning, or anything we can't
// read). Retiring a box someone may be editing in is never safe, so every doubt counts as "busy".
bool game_in_simulation() {
    if (!g_scene || !g_vt_app || !g_vt_sim) return false;
    const uint8_t* app = static_cast<const uint8_t*>(g_scene) - kSceneInApp;
    if (peek_qword(app) != g_vt_app) return false;
    const uintptr_t cur = peek_qword(app + kAppCurrentState);
    return cur && peek_qword(reinterpret_cast<const void*>(cur)) == g_vt_sim;
}
bool g_enabled = true;
bool g_need_sources = true; // next scan should look for copy sources
uint64_t g_prev_steps = 0, g_fresh_tick = 0;
uint64_t g_ticks = 0;
std::atomic<int> g_line_count{0};

// ---- destructor hooks: the game tells us before it frees things ----
using DeletingDtor = void*(__fastcall*)(void*, uint32_t);
DeletingDtor g_app_dtor = nullptr, g_grid_dtor = nullptr, g_con_dtor = nullptr;

void forget_world(const char* why) {
    if (!g_anchors.empty() || g_scene) swlog("%s: forgetting %zu ship workbenches (no memory touched)", why,
                                             g_anchors.size());
    g_gen++;
    g_anchors.clear();
    g_backoff_clear();
    g_last_src_clear();
    g_chars_clear();
    g_scene = nullptr;
    g_need_sources = true;
    g_line_count.store(0);
}

void* __fastcall app_state_dtor(void* self, uint32_t flags) {
    {
        std::lock_guard<std::recursive_mutex> lock(g_mu);
        forget_world("game state destroyed (left the world)");
    }
    return g_app_dtor(self, flags);
}

void* volatile g_src_grid = nullptr; // copy sources handed out by the last scans (compared, never dereferenced here)
void* volatile g_src_con = nullptr;
void forget_last_src(void* self); // clears the kept copy sources if self is one of them
void forget_object(void* self) {
    if (self == g_src_grid || self == g_src_con) g_free_epoch.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    forget_last_src(self);
    for (auto& a : g_anchors) {
        if (a.obj == self) a.obj = nullptr;
        if (a.con == self) a.con = nullptr;
    }
}
void* __fastcall grid_dtor(void* self, uint32_t flags) {
    forget_object(self);
    return g_grid_dtor(self, flags);
}
void* __fastcall con_dtor(void* self, uint32_t flags) {
    forget_object(self);
    return g_con_dtor(self, flags);
}

// Hook vtable slot `slot` of an RTTI class (its deleting destructor, found 2026-11-18: game state slot 0, edit_grid
// slot 0 size 0x278, interactable slot 0 size 0x280; same code on builds 0x6b17ced0 and 0x6b1d3ac3).
// No tile-definition hook: c_scene_tile_definition has only 3 virtual functions and no virtual destructor. The old
// "slot 4" hook (up to v0.7.0) read past its vtable into the next class's (c_scene_object_logic_audio's deleting
// destructor on 0x6b0b0b98, so it never fired for a tile); on 0x6b17ced0 that slot is not code at all.
bool hook_vslot(const char* cls, int slot, void* detour, void** original) {
    const uintptr_t vt = rtti_vtable(game_base(), cls);
    if (!vt) {
        swlog("no vtable for %s; refit stays off", cls);
        return false;
    }
    const uintptr_t fn = *reinterpret_cast<const uintptr_t*>(vt + 8 * slot);
    return hook_address(fn, detour, original);
}
bool install_app_hook() {
    // The class is a struct (.?AU); the .?AV retry only runs if that fails (trying .?AV first logged a harmless
    // "no vtable" line on every start).
    return hook_vslot(".?AUc_application_state_game@@", 0, reinterpret_cast<void*>(&app_state_dtor),
                      reinterpret_cast<void**>(&g_app_dtor)) ||
           hook_vslot(".?AVc_application_state_game@@", 0, reinterpret_cast<void*>(&app_state_dtor),
                      reinterpret_cast<void**>(&g_app_dtor));
}
bool install_grid_hook() {
    return hook_vslot(".?AUc_scene_object_edit_grid@@", 0, reinterpret_cast<void*>(&grid_dtor),
                      reinterpret_cast<void**>(&g_grid_dtor));
}
bool install_con_hook() {
    return hook_vslot(".?AUc_scene_object_interactable@@", 0, reinterpret_cast<void*>(&con_dtor),
                      reinterpret_cast<void**>(&g_con_dtor));
}
HookRegistrar g_reg_app{{"refit world teardown", false, &install_app_hook}};
HookRegistrar g_reg_grid{{"refit box free", false, &install_grid_hook}};
HookRegistrar g_reg_con{{"refit console free", false, &install_con_hook}};
// ---- tile-state save: keep our consoles out of it ----
// The game saves each loaded tile's state (saves/<save>/tiles/tile_X_Z.bin) by writing a record for every console in
// the tile definition's console ring into a buffer sized for the tile's OWN consoles. Ours shifted every following
// byte and cut the end off, corrupting the tile on load (land/buildings gone; found 2026-11-21). So while a tile is
// saved, our consoles (target name "refit_...", live or retired) are out of the ring.
using TileSaveFn = uintptr_t(__fastcall*)(void*, void*, void*, void*);
TileSaveFn g_tile_save = nullptr;
uintptr_t __fastcall tile_save_detour(void* def, void* a2, void* a3, void* a4) {
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    // No cap: retired consoles pile up in a tile that stays loaded; take batches until none are left.
    std::vector<void*> ours;
    void* batch[256];
    for (int n; g_vt_inter && (n = take_prefixed_consoles(def, g_vt_inter, kNamePrefix, batch, 256)) > 0;)
        ours.insert(ours.end(), batch, batch + n);
    const uintptr_t r = g_tile_save(def, a2, a3, a4);
    for (void* c : ours)
        if (!ring_append(g_fns, def, c, kConsoleRing)) swlog("tile save: couldn't put a console back (%p)", c);
    return r;
}
bool install_tile_save_hook() {
    static const uint8_t kSave[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18,
                                    0x57, 0x41, 0x56, 0x41, 0x57, 0x48, 0x83, 0xec, 0x20, 0x44, 0x8b, 0xb9, 0, 0, 0, 0,
                                    0x33, 0xed, 0x44, 0x8b, 0xf5, 0x49, 0x8b, 0xf8, 0x48, 0x8b, 0xf2, 0x48, 0x8b, 0xd9};
    const uintptr_t fn = find_code(game_base(), kSave, "xxxxxxxxxxxxxxxxxxxxxxxxxxx????xxxxxxxxxxxxxx");
    if (!fn) {
        swlog("tile-state save function not found; refit stays off (it would corrupt saves)");
        return false;
    }
    // Its first ring read is the console ring's count (ring + 0x10); a different offset means the layout changed.
    const uint32_t disp = *reinterpret_cast<const uint32_t*>(fn + 27);
    if (disp != kConsoleRing + 0x10) {
        swlog("tile-state save reads ring field 0x%x, expected 0x%zx; refit stays off", disp, kConsoleRing + 0x10);
        return false;
    }
    return hook_address(fn, reinterpret_cast<void*>(&tile_save_detour), reinterpret_cast<void**>(&g_tile_save));
}
HookRegistrar g_reg_tsave{{"refit tile save", false, &install_tile_save_hook}};
bool hooks_ok() { return g_integrate && g_app_dtor && g_grid_dtor && g_con_dtor && g_tile_save; }

// ---- scan worker (one at a time; results handed over with g_scan_state) ----
constexpr int kMaxBlocks = 256;
constexpr int kMaxChars = 1024;
struct ScanOut {
    BlockHit blocks[kMaxBlocks];
    int n = 0;
    void* scene = nullptr;
    void* grid_src = nullptr;
    void* con_src = nullptr;
    const void* chars[kMaxChars] = {};
    int nchars = 0;
    void* world = nullptr; // the Bullet world when the scan started
    uint64_t gen = 0;      // world generation when the scan started
    uint64_t epoch = 0;    // object-free counter when the scan started
};
ScanOut g_scan;
std::atomic<int> g_scan_state{0}; // 0 idle, 1 running, 2 done

void start_scan(bool want_scene, bool want_sources) {
    g_scan_state = 1;
    g_scan.world = g_world.load();
    g_scan.gen = g_gen;
    g_scan.epoch = g_free_epoch.load();
    std::thread([want_scene, want_sources] {
        ScanOut& o = g_scan;
        o.scene = o.grid_src = o.con_src = nullptr;
        o.n = scan_blocks(g_vt_comps.data(), int(g_vt_comps.size()), g_vt_rigid, kBlockId, o.blocks, kMaxBlocks, g_vt_char, o.chars, kMaxChars, &o.nchars);
        if (want_scene && o.n) {
            int vids[kMaxBlocks];
            for (int i = 0; i < o.n; i++) vids[i] = o.blocks[i].vid;
            o.scene = find_scene_all(g_vt_scene, vids, o.n); // a stale scene won't hold every live block ship
        }
        if (want_sources) {
            // Publish each source the moment it is found, so its destruction bumps the epoch from then on; a free in
            // the gap between find and publish is caught because the epoch was captured before the scan started and
            // the source must still pass the vtable/content checks on the game thread.
            o.grid_src = find_grid_source(g_vt_grid, "edit1", kBoxDims);
            g_src_grid = o.grid_src;
            o.con_src = find_console_source(g_vt_inter);
            g_src_con = o.con_src;
        }
        g_scan_state.store(2, std::memory_order_release);
    }).detach();
}

// ---- on-screen text ----
std::mutex g_text_mu;
std::string g_msg;
ULONGLONG g_msg_until = 0;
constexpr ULONGLONG kMsgMs = 6000;
uint32_t g_vk = VK_F8, g_mods = 0;
std::string g_key_name = "F8";
bool g_key_was_down = false;

void show(const char* msg) {
    std::lock_guard<std::mutex> lock(g_text_mu);
    g_msg = msg;
    g_msg_until = GetTickCount64() + kMsgMs;
}

enum class Tone { on, off, error };
void tone(Tone t) {
    std::thread([t] {
        switch (t) {
        case Tone::on: Beep(784, 80), Beep(1175, 120); break;
        case Tone::off: Beep(1175, 80), Beep(784, 120); break;
        case Tone::error: Beep(196, 350); break;
        }
    }).detach();
}

void say(Tone t, const char* fmt, ...) {
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof msg, fmt, args);
    va_end(args);
    swlog("%s", msg);
    // SWML's launcher shows "OK" only for status text starting with "OK".
    if (t == Tone::error) mod_status("%s", msg);
    else mod_status("OK - %s", msg);
    tone(t);
    show(msg);
}

// ---- maths ----
double off_deg(const double* a, const double* b) {
    double worst = 1;
    for (int c = 0; c < 3; c++) {
        double dot = 0;
        for (int r = 0; r < 3; r++) dot += a[r * 3 + c] * b[r * 3 + c];
        if (dot < worst) worst = dot;
    }
    return std::acos(std::fmax(-1.0, std::fmin(1.0, worst))) * 180 / kPi;
}
double bx(const double* m, int i, int r) { return m[r * 4 + i]; } // box axis-matrix element (i, r)

void relate(Anchor& a, const BodySnap& b, const double* m) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) {
            double s = 0;
            for (int k = 0; k < 3; k++) s += b.R[k * 3 + i] * bx(m, k, j);
            a.rel_R[i * 3 + j] = s;
        }
        double s = 0;
        for (int k = 0; k < 3; k++) s += b.R[k * 3 + i] * (m[12 + k] - b.pos[k]);
        a.rel_p[i] = s;
    }
}

bool box_from(const Anchor& a, const BodySnap& b, double* m) {
    double f[3], c[3];
    for (int k = 0; k < 3; k++) {
        f[k] = c[k] = 0;
        for (int i = 0; i < 3; i++) {
            f[k] += b.R[k * 3 + i] * a.rel_R[i * 3 + 2];
            c[k] += b.R[k * 3 + i] * a.rel_p[i];
        }
        c[k] += b.pos[k];
    }
    const double len = std::hypot(f[0], f[2]);
    if (len < 1e-6) return false;
    const double fx = f[0] / len, fz = f[2] / len;
    m[0] = fz, m[1] = 0, m[2] = -fx;
    m[8] = fx, m[9] = 0, m[10] = fz;
    m[12] = c[0], m[13] = c[1], m[14] = c[2];
    return true;
}

void console_from(const Anchor& a, const BodySnap& b, const double* box, double* cm) {
    memcpy(cm, box, 16 * sizeof(double));
    for (int k = 0; k < 3; k++) {
        double v = b.pos[k];
        for (int i = 0; i < 3; i++) v += b.R[k * 3 + i] * a.con_rel[i];
        cm[12 + k] = v;
    }
}

int cell_of(double v) { return int(std::floor(v / 1000 + 0.5)); }

// The point a Return teleports the player to, from the console's matrix cm (server 0x7ea2ec on 0x6b1d3ac3, 0x7e90ec on 0x6b17ced0): the
// console origin plus h along the matrix's first column, h = float((+0x228 - +0x210) * 0.5) + 1. The client looks the
// box up by id in the tile under this point (msg+0x18 -> cell), so it must lie in the box's cell. False if
// unreadable or absurd.
bool console_return_xz(const void* con, const double* cm, double* x, double* z) {
    double e[4];
    if (!con || !read_doubles(static_cast<const uint8_t*>(con) + 0x210, e, 4)) return false;
    const double h = double(float((e[3] - e[0]) * 0.5) + 1.0f);
    if (!std::isfinite(h) || std::fabs(h) > 200) return false;
    *x = cm[12] + h * cm[0], *z = cm[14] + h * cm[2];
    return std::isfinite(*x) && std::isfinite(*z);
}
// Shift a console matrix so that point stays inside cell (cx, cz), 1 m from its edges. Near a tile edge the player
// then lands a little off the block after a respawn, instead of the client searching the neighbouring tile.
void clamp_console_cell(const void* con, double* cm, int cx, int cz) {
    double x, z;
    if (!console_return_xz(con, cm, &x, &z)) return;
    const auto in = [](double v, int c) { return std::fmin(std::fmax(v, (c - 0.5) * 1000 + 1), (c + 0.5) * 1000 - 1); };
    cm[12] += in(x, cx) - x;
    cm[14] += in(z, cz) - z;
}

void compute_console_rel(Anchor& a, const BodySnap& hull) {
    double vm[16] = {};
    double block[3] = {hull.pos[0], hull.pos[1] + 1.0, hull.pos[2]};
    bool vm_ok = false;
    if (a.body && read_doubles(static_cast<const uint8_t*>(a.body) + kBodyGrid, vm, 16) && std::fabs(vm[15] - 1) < 1e-6) {
        double b[3];
        bool finite = true;
        for (int k = 0; k < 3; k++) {
            b[k] = vm[12 + k] + (vm[0 + k] * a.voxel[0] + vm[4 + k] * a.voxel[1] + vm[8 + k] * a.voxel[2]) * 0.25;
            finite &= std::isfinite(b[k]) && std::fabs(b[k] - hull.pos[k]) < 200;
        }
        if (finite) memcpy(block, b, sizeof block), vm_ok = true;
    }
    for (int i = 0; i < 3; i++) {
        double v = 0;
        for (int k = 0; k < 3; k++) v += hull.R[k * 3 + i] * (block[k] - hull.pos[k]);
        a.con_rel[i] = v;
        a.blk_rel[i] = v;
    }
    // The game teleports the player to the console after a respawn: put it above the block, just over the hull's top
    // (the main hull's bounds max y: one height for the whole hull, the game keeps no per-column top; the box top as
    // fallback), so the player never lands inside the hull. Over an open deck with a tall mast elsewhere this is a drop
    // from mast height; a cap would put the player inside a tall hull again (v0.6.1 check).
    double top = a.rel_p[1] + a.rel_R[1 * 3 + 1] * a.dims[1] * 0.5;
    int lo[3], hi[3];
    if (vm_ok && read_ints(static_cast<const uint8_t*>(a.body) + kBodyMin, lo, 3) &&
        read_ints(static_cast<const uint8_t*>(a.body) + kBodyMax, hi, 3) && lo[0] <= a.voxel[0] && a.voxel[0] <= hi[0] &&
        lo[1] <= a.voxel[1] && a.voxel[1] <= hi[1] && lo[2] <= a.voxel[2] && a.voxel[2] <= hi[2] &&
        hi[1] - a.voxel[1] < 400) {
        double t[3], r = 0;
        for (int k = 0; k < 3; k++)
            t[k] = vm[12 + k] + (vm[0 + k] * a.voxel[0] + vm[4 + k] * (hi[1] + 0.5) + vm[8 + k] * a.voxel[2]) * 0.25;
        for (int k = 0; k < 3; k++) r += hull.R[k * 3 + 1] * (t[k] - hull.pos[k]);
        if (std::isfinite(r)) top = r;
    }
    a.con_rel[1] = std::fmax(a.con_rel[1] + 0.5, top + 0.3);
}

// ---- tile objects ----
bool tile_def_ok(void* def) {
    char cls[128] = "";
    if (def) rtti_name(peek_qword(def), game_base(), cls, sizeof cls);
    return def && !strcmp(cls, ".?AUc_scene_tile_definition@@");
}

void retire_object(void* obj, bool console, const std::string& box);

// Our box/console are only trusted while the hooks haven't cleared them AND they are still ours in a loaded tile.
bool objects_alive(Anchor& a) {
    if (!a.obj || !a.def) return false;
    void* inst = nullptr;
    void* def = tile_loaded_def(g_scene, a.cx, a.cz, &inst);
    if (!def) return false; // not loaded right now: unknown, try again (if it goes, the box destructor hook clears a.obj)
    if (def == a.def && ring_has(def, a.obj) && object_is(a.obj, g_vt_grid, 0x110, a.name.c_str())) {
        if (a.con && ring_has(def, a.con, kConsoleRing) && object_is(a.con, g_vt_inter, 0x240, a.name.c_str()))
            return true;
        // A box without its console is useless and dangerous: the server despawns the ship BEFORE it looks for the
        // console and without one sends no use_workbench, so no editor opens. Retire both
        // (renamed: the server then finds no box by this name and refuses the Return) and rebuild.
        swlog("%s: console no longer in its tile; box retired, will rebuild", a.name.c_str());
        if (a.con && object_is(a.con, g_vt_inter, 0x240, a.name.c_str())) retire_object(a.con, true, a.name);
        retire_object(a.obj, false, a.name);
        a.obj = a.con = a.def = nullptr;
        a.links_ok = false;
        return false;
    }
    swlog("%s: box no longer in tile (%d, %d); will rebuild", a.name.c_str(), a.cx, a.cz);
    a.obj = a.con = a.def = nullptr;
    return false;
}

// Make one of our objects inert instead of freeing it (safety pass): the game only ever frees workbench objects
// when their tile unloads, so it may still hold pointers to ours (editor, the console you're looking at). Renamed so
// no lookup ever matches it again, sunk far below the map; the game frees it with its tile.
constexpr char kRetired[] = "refit_retired";
constexpr size_t kRetiredLen = sizeof kRetired - 1;
// Each retired box gets its own name, refit_retired_<suffix of the box name>: the game may still spawn a ship into it
// (and write that name into the ship's links), and the suffix leads back to the box's originals. Never one shared
// name: a lookup would find whichever retired box sits in the tile.
std::string retired_name(const std::string& box) {
    return std::string(kRetired) + "_" + (box.size() > strlen(kNamePrefix) ? box.substr(strlen(kNamePrefix)) : box);
}
bool is_retired(const char* n) { return !strncmp(n, kRetired, kRetiredLen); }
// The live box name a retired name came from ("" if it is the old shared "refit_retired" or not retired).
std::string base_of_retired(const char* n) {
    if (!is_retired(n) || n[kRetiredLen] != '_' || !n[kRetiredLen + 1]) return {};
    return std::string(kNamePrefix) + (n + kRetiredLen + 1);
}
void retire_object(void* obj, bool console, const std::string& box) {
    if (!obj) return;
    const std::string rn = retired_name(box);
    object_rename(g_fns, obj, 0x110, console ? (rn + "_console").c_str() : rn.c_str());
    if (console) {
        object_rename(g_fns, obj, 0x240, rn.c_str());
        clear_pointer(obj, 0x250); // never point at a box that may be freed with another tile
    }
    // Only consoles are sunk (out of reach). A retired box stays where it is: renamed, no lookup finds it, but the game
    // may still spawn into one it picked earlier for a return; sunk, that ship came back under the world (2026-11-22).
    double m[16];
    if (console && read_doubles(static_cast<uint8_t*>(obj) + 8, m, 16)) {
        m[13] = -5000;
        poke_matrix(obj, m);
    }
}

// True when nothing of ours is left live (retired now, or already gone). False = unknown right now (tile not loaded
// but not freed either): keep the anchor and try again later.
bool retire_objects(Anchor& a) {
    if (!a.obj) return true;
    if (!objects_alive(a)) return !a.obj; // cleared = gone; still set = unknown
    swlog("%s: box retired (left for the game to free with its tile)", a.name.c_str());
    retire_object(a.con, true, a.name);
    retire_object(a.obj, false, a.name);
    a.obj = a.con = a.def = nullptr;
    return true;
}

struct Sources {
    void* grid = nullptr;
    void* con = nullptr;
};

// Can a Return into our box open the editor? The server despawns the ship, then needs our console (in the box's
// tile's console ring, target = box name, +0x26c == 2) to send use_workbench; the client then looks the box up by id
// in the tile under the console's teleport point, and any other object with that id comes first (the client returns
// silently, ship lost). So: tile still loaded, console live, its point in the box's cell, and the game's id lookup
// returns our box. Logs when the answer changes (always when force_log). The id part is skipped if the lookup wasn't
// found (logged once at setup).
bool box_findable(Anchor& a, const char* where, bool force_log = false) {
    if (!a.obj || !a.def) return false;
    const char* why = nullptr;
    void* inst = nullptr;
    double cm[16], x = 0, z = 0;
    int type = 0;
    uint32_t id = 0;
    void* hit = nullptr;
    if (tile_loaded_def(g_scene, a.cx, a.cz, &inst) != a.def) {
        why = "its tile is not the loaded one";
    } else if (!a.con || !ring_has(a.def, a.con, kConsoleRing) || !object_is(a.con, g_vt_inter, 0x240, a.name.c_str()) ||
               !read_ints(static_cast<const uint8_t*>(a.con) + 0x26c, &type, 1) || type != 2) {
        why = "no working console in its tile";
    } else if (!read_doubles(static_cast<const uint8_t*>(a.con) + 8, cm, 16) || !console_return_xz(a.con, cm, &x, &z) ||
               cell_of(x) != a.cx || cell_of(z) != a.cz) {
        why = "the console's return point is in another tile";
    } else if (g_fns.find_by_id) {
        bool ok = false;
        if ((id = object_id(a.obj)) == 0) why = "box id unreadable";
        else if (hit = lookup_object_id(g_fns, a.def, id, &ok), !ok) why = "lookup faulted";
        else if (hit != a.obj) why = "ANOTHER OBJECT HAS THIS ID";
    }
    if (force_log || id != a.chk_id || hit != a.chk_hit || a.def != a.chk_def || why != a.chk_why) {
        swlog("%s: %s: box id %u in tile (%d, %d), lookup -> %p (vt %llx), ours %p: %s%s", a.name.c_str(), where, id,
              a.cx, a.cz, hit, static_cast<unsigned long long>(hit ? peek_qword(hit) - game_base() : 0), a.obj,
              why ? why : "ok", why ? "; the ship is not linked to this box" : "");
        a.chk_id = id, a.chk_hit = hit, a.chk_def = a.def, a.chk_why = why;
    }
    return !why;
}

// The vehicle back on its original workbench (gated) while our box can't be used; false if the original is unknown.
bool link_original(Anchor& a, int vid) {
    const Orig* o = orig_of(a.name);
    if (!o || !set_vehicle_links(g_fns, g_scene, vid, o->rec_name.c_str(), o->rec_pos, o->grp_name.c_str(), o->grp_pos)) {
        swlog("%s: vehicle %d stays linked to this box (original workbench unknown)", a.name.c_str(), vid);
        return false;
    }
    a.gated = true, a.links_ok = false;
    return true;
}

bool create_objects(Anchor& a, const double* m, const Sources& src) {
    const int cx = cell_of(m[12]), cz = cell_of(m[14]);
    void* inst = nullptr;
    void* def = tile_loaded_def(g_scene, cx, cz, &inst);
    if (!tile_def_ok(def)) return false;
    if (!src.grid || peek_qword(src.grid) != g_vt_grid || !grid_source_ok(src.grid, kBoxDims)) {
        g_need_sources = true; // the only failure that a fresh source scan can fix
        return false;
    }
    if (!src.con || peek_qword(src.con) != g_vt_inter || !console_source_ok(src.con)) {
        // No box without its console: the server despawns a returning ship before it looks for the console, and
        // without one no editor opens.
        g_need_sources = true;
        return false;
    }
    void* obj = clone_grid(g_fns, src.grid, a.name.c_str());
    if (!obj) return false;
    void* con = clone_console(g_fns, src.con, (a.name + "_console").c_str(), a.name.c_str(), obj);
    if (!con) {
        destroy_object(obj); // never in a ring
        return false;
    }
    // Size, poses and ids before the rings, so the game never sees the copies' originals: a fresh id from THIS tile's
    // counter each, so the game's id lookup finds the copy and not whatever object of this tile has the source's id.
    // The console's return point is kept inside this tile (the client searches the tile under it).
    const uint32_t src_id = object_id(obj), con_src_id = object_id(con);
    uint32_t id = 0, con_id = 0;
    double cm[16];
    memcpy(cm, m, sizeof cm);
    clamp_console_cell(con, cm, cx, cz);
    if (!poke_size(obj, a.dims) || !poke_matrix(obj, m) || !poke_matrix(con, cm) || (id = next_object_id(def)) == 0 ||
        !object_set_id(obj, id) || (con_id = next_object_id(def)) == 0 || !object_set_id(con, con_id) ||
        !ring_append(g_fns, def, obj)) {
        destroy_object(con); // neither is in a ring: nothing in the game can know them (used ids only leave a gap)
        destroy_object(obj);
        return false;
    }
    if (!ring_append(g_fns, def, con, kConsoleRing)) {
        // Same game-thread tick as the box's append: no game code has run since, so taking the box out again and
        // freeing it is as safe as never adding it.
        destroy_object(con);
        if (ring_remove(def, obj)) destroy_object(obj);
        else retire_object(obj, false, a.name);
        swlog("%s: couldn't add the console; box dropped", a.name.c_str());
        return false;
    }
    a.obj = obj, a.con = con, a.def = def, a.cx = cx, a.cz = cz;
    swlog("%s: box %p (id %u -> %u) + console %p (id %u -> %u) in tile (%d, %d)", a.name.c_str(), obj, src_id, id, con,
          con_src_id, con_id, cx, cz);
    box_findable(a, "created", true);
    return true;
}

void migrate(Anchor& a) {
    const int cx = cell_of(a.box[12]), cz = cell_of(a.box[14]);
    if (cx == a.cx && cz == a.cz) return;
    void* inst = nullptr;
    void* def = tile_loaded_def(g_scene, cx, cz, &inst);
    if (!tile_def_ok(def)) return; // stay in the old tile until the new one is loaded
    // Ids are only unique within one tile: each object takes a fresh one from the new tile's counter before it goes
    // into that tile's ring, and gets its old one back if it has to go back (the new tile's counter keeps a gap).
    const uint32_t old_id = object_id(a.obj);
    if (!ring_remove(a.def, a.obj)) return;
    uint32_t id = next_object_id(def);
    if (!id || !object_set_id(a.obj, id) || !ring_append(g_fns, def, a.obj)) {
        object_set_id(a.obj, old_id);
        ring_append(g_fns, a.def, a.obj);
        return;
    }
    // The console must follow (a box without it loses the ship on a Return): if it can't, the box goes back too.
    const uint32_t con_old = object_id(a.con);
    uint32_t con_id = 0;
    const bool con_out = a.con && ring_remove(a.def, a.con, kConsoleRing);
    if (!con_out || (con_id = next_object_id(def)) == 0 || !object_set_id(a.con, con_id) ||
        !ring_append(g_fns, def, a.con, kConsoleRing)) {
        if (con_out) {
            object_set_id(a.con, con_old);
            ring_append(g_fns, a.def, a.con, kConsoleRing);
        }
        ring_remove(def, a.obj);
        object_set_id(a.obj, old_id);
        ring_append(g_fns, a.def, a.obj); // (if anything here failed, objects_alive retires and rebuilds)
        swlog("%s: console couldn't move to tile (%d, %d); box stays in (%d, %d)", a.name.c_str(), cx, cz, a.cx, a.cz);
        return;
    }
    // Its return point into the new tile now (update_anchor re-places it from the hull later this tick).
    double cm[16];
    if (read_doubles(static_cast<const uint8_t*>(a.con) + 8, cm, 16)) {
        clamp_console_cell(a.con, cm, cx, cz);
        poke_matrix(a.con, cm);
    }
    swlog("%s: moved to tile (%d, %d): box id %u -> %u, console id %u -> %u", a.name.c_str(), cx, cz, old_id, id,
          con_old, con_id);
    a.def = def, a.cx = cx, a.cz = cz;
    // The links' position picks the tile the game searches for our box: keep it in the new tile (retried by scans).
    // Gated ships point at their original workbench; linking at the block uses the box's current position.
    if (!box_findable(a, "moved", true)) {
        // Unknown original: the links keep the old tile's position, where the server finds no box by this name.
        if (!a.gated && !link_original(a, a.vid)) a.links_ok = false;
        return;
    }
    if (!a.gated)
        a.links_ok = set_vehicle_links(g_fns, g_scene, a.vid, a.name.c_str(), a.box + 12, a.name.c_str(), a.box + 12);
}

// ---- workbench links ----
// Only to a box the game's id lookup finds (box_findable): a Return into any other would despawn the ship with no
// editor opening.
bool bind_links(Anchor& a, int vid, const double* pos) {
    if (!box_findable(a, "link")) return false;
    return set_vehicle_links(g_fns, g_scene, vid, a.name.c_str(), pos, a.name.c_str(), pos);
}

// Every record and group still naming our box goes back to the original workbench. False if the original is unknown
// (bound in an earlier game session) or the rewrite faulted: then the box must stay.
bool restore_links(const Anchor& a) {
    const Orig* o = orig_of(a.name);
    if (!o) {
        swlog("%s: original workbench unknown (bound in an earlier game session); keeping the box", a.name.c_str());
        return false;
    }
    const int n = rename_links2(g_fns, g_scene, a.name.c_str(), o->rec_name.c_str(), o->rec_pos, o->grp_name.c_str(),
                                o->grp_pos);
    swlog("%s: %d links back to '%s'", a.name.c_str(), n, o->rec_name.c_str());
    return n >= 0;
}

std::string free_name() {
    static uint32_t seed = uint32_t(GetTickCount64() ^ GetCurrentProcessId() * 2654435761u);
    for (int n = 1; n <= 99; n++) {
        seed = seed * 1664525u + 1013904223u;
        char buf[16];
        snprintf(buf, sizeof buf, "%s%06x", kNamePrefix, (seed >> 8) & 0xffffff);
        const std::string name = buf;
        bool used = false;
        for (auto& a : g_anchors) used |= a.name == name;
        int vid = 0;
        if (!used && !find_record_named(g_scene, name.c_str(), -1, &vid)) return name;
    }
    return {};
}

Anchor* anchor_by_vid(int vid) {
    for (auto& a : g_anchors)
        if (a.vid == vid) return &a;
    return nullptr;
}
Anchor* anchor_by_name(const std::string& n) {
    for (auto& a : g_anchors)
        if (a.name == n) return &a;
    return nullptr;
}

struct Backoff {
    int vid;
    uint64_t until;
    int fails;
};
std::vector<Backoff> g_backoff; // vehicles adopt skips for a while (3 bind failures: for the rest of the world)
void g_backoff_clear() { g_backoff.clear(); }
bool backed_off(int vid) {
    for (auto& b : g_backoff)
        if (b.vid == vid) return b.fails >= 3 || g_ticks < b.until;
    return false;
}
void back_off(int vid, bool failure = false) {
    for (auto& b : g_backoff)
        if (b.vid == vid) {
            b.until = g_ticks + 1800;
            b.fails += failure;
            return;
        }
    g_backoff.push_back({vid, g_ticks + 1800, failure ? 1 : 0}); // 30 s
}

bool fit_box(const void* body, const int* block_voxel, const BodySnap& hull, double* m, float* dims);
void box_at_hull(const BodySnap& hull, double* m);

void adopt(const BlockHit& h, const Sources& src, const BodySnap& hull) {
    int active = 0;
    for (auto& e : g_anchors) active += !e.inactive;
    if (active >= kMaxAnchors || backed_off(h.vid)) return;
    void* rec = find_record(g_scene, h.vid);
    void* grp = find_group(g_scene, h.vid);
    if (!rec || !grp) { // not spawned from a workbench (or not ready yet)
        back_off(h.vid);
        return;
    }
    char rn[64] = "", gn[64] = "";
    uint32_t rcap = 0, gcap = 0;
    if (string_read(rec, 0x68, rn, sizeof rn, &rcap) < 0 || string_read(grp, 0x18, gn, sizeof gn, &gcap) < 0) return;
    const bool retired = is_retired(rn);
    const bool our_name = !strncmp(rn, kNamePrefix, strlen(kNamePrefix)) && !retired;
    const Anchor* parent = our_name ? anchor_by_name(rn) : nullptr; // spawned from a tracked ship's console
    Anchor a;
    a.name = our_name && !parent ? std::string(rn) : free_name(); // untracked: bound earlier (world reload)
    if (a.name.empty() || anchor_by_name(a.name)) return;
    Orig o;
    bool have_orig = false;
    if (retired) {
        // Spawned into a box we had retired: its originals are the ship's (unknown for the old shared name).
        if (const Orig* po = orig_of(base_of_retired(rn))) o = *po, have_orig = true;
    } else if (!our_name && strncmp(gn, kNamePrefix, strlen(kNamePrefix)) != 0) {
        o.rec_name = rn, o.grp_name = gn;
        char tmp[64];
        record_read(rec, tmp, sizeof tmp, o.rec_pos);
        group_read(grp, tmp, sizeof tmp, o.grp_pos);
        have_orig = true;
    } else if (const Orig* po = orig_of(rn)) {
        o = *po; // a tracked ship's console spawn, or a box name seen earlier in this world
        have_orig = true;
    }
    a.vid = h.vid, a.rb = h.rb, a.body = h.body;
    memcpy(a.voxel, h.voxel, sizeof a.voxel);
    double m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    if (!fit_box(h.body, h.voxel, hull, m, a.dims)) {
        box_at_hull(hull, m);
        memcpy(a.dims, kBoxDims, sizeof a.dims);
        swlog("vehicle %d: hull bounds not usable; default %.1f x %.1f x %.1f m box", h.vid, a.dims[0], a.dims[1],
              a.dims[2]);
    }
    if (!create_objects(a, m, src)) return;
    if (!bind_links(a, h.vid, m + 12)) {
        if (have_orig) set_vehicle_links(g_fns, g_scene, h.vid, o.rec_name.c_str(), o.rec_pos, o.grp_name.c_str(),
                                         o.grp_pos);
        retire_objects(a);
        back_off(h.vid, true);
        swlog("vehicle %d: couldn't bind its links", h.vid);
        return;
    }
    if (have_orig) remember_orig(a.name, o);
    a.links_ok = true;
    relate(a, hull, m);
    compute_console_rel(a, hull);
    memcpy(a.box, m, sizeof a.box);
    a.last = hull, a.have_last = true;
    g_anchors.push_back(a);
    const std::string was = have_orig ? ", was " + o.rec_name : std::string();
    say(Tone::on, "Onboard Workbench: vehicle %d has its own workbench (%s%s).", h.vid, a.name.c_str(), was.c_str());
    swlog("%s: box %.1f x %.1f x %.1f m", a.name.c_str(), a.dims[0], a.dims[1], a.dims[2]);
    char cls[96] = "";
    rtti_name(h.vt, game_base(), cls, sizeof cls);
    swlog("%s: the Ship Workbench block is a %s", a.name.c_str(), cls);
}

// Box fitted to the ship: centred on the main hull's voxel bounds (vehicle body +kBodyMin / +kBodyMax, ints, found
// 2026-11-22), heading from the vehicle grid's z axis (yaw only, level), size = bounds + g_margin on every side.
// False (caller falls back to box_at_hull and the default size) if anything looks wrong.
double g_margin = 2.0;
bool fit_box(const void* body, const int* block_voxel, const BodySnap& hull, double* m, float* dims) {
    double vm[16];
    int lo[3], hi[3];
    if (!body || !read_doubles(static_cast<const uint8_t*>(body) + kBodyGrid, vm, 16) || std::fabs(vm[15] - 1) > 1e-6 ||
        !read_ints(static_cast<const uint8_t*>(body) + kBodyMin, lo, 3) ||
        !read_ints(static_cast<const uint8_t*>(body) + kBodyMax, hi, 3))
        return false;
    for (int k = 0; k < 16; k++)
        if (!std::isfinite(vm[k])) return false;
    for (int c = 0; c < 3; c++) { // the grid's axes are unit vectors (rotation only)
        const double n = std::hypot(vm[c * 4], vm[c * 4 + 1], vm[c * 4 + 2]);
        if (n < 0.95 || n > 1.05) return false;
    }
    for (int k = 0; k < 3; k++)
        if (lo[k] > hi[k] || hi[k] - lo[k] > 2000 || std::abs(lo[k]) > 5000 || std::abs(hi[k]) > 5000) return false;
    // The block must lie inside the bounds (else they are not this body's, or not filled in yet), and a ship is more
    // than a sliver: anything else keeps the previous/default box.
    for (int k = 0; k < 3; k++)
        if (block_voxel[k] < lo[k] || block_voxel[k] > hi[k]) return false;
    if ((hi[0] - lo[0]) + (hi[1] - lo[1]) + (hi[2] - lo[2]) < 6) return false;
    const double v[3] = {(lo[0] + hi[0]) * 0.5, (lo[1] + hi[1]) * 0.5, (lo[2] + hi[2]) * 0.5};
    double c[3];
    for (int k = 0; k < 3; k++) c[k] = vm[12 + k] + (vm[0 + k] * v[0] + vm[4 + k] * v[1] + vm[8 + k] * v[2]) * 0.25;
    if (std::hypot(c[0] - hull.pos[0], c[1] - hull.pos[1], c[2] - hull.pos[2]) > 300) return false;
    double fx = vm[8], fz = vm[10];
    const double len = std::hypot(fx, fz);
    if (len < 1e-3) return false; // grid z pointing straight up or down
    fx /= len, fz /= len;
    for (int i = 0; i < 16; i++) m[i] = i % 5 == 0 ? 1 : 0;
    m[0] = fz, m[2] = -fx, m[8] = fx, m[10] = fz;
    m[12] = c[0], m[13] = c[1], m[14] = c[2];
    // Extent along the level box axes of the hull's 8 bound corners as it lies now, then slack for ~8 degrees of later
    // pitch/roll (a level box that no longer contains a tilted ship hides Return To Workbench), then the margin. Never
    // smaller than the dock area: parts on pivots (turrets, cranes) are not in the main hull bounds.
    const double ax[3][3] = {{m[0], m[1], m[2]}, {m[4], m[5], m[6]}, {m[8], m[9], m[10]}};
    double ext[3] = {0, 0, 0};
    for (int cx = 0; cx < 2; cx++)
        for (int cy = 0; cy < 2; cy++)
            for (int cz = 0; cz < 2; cz++) {
                const double u[3] = {(cx ? hi[0] + 0.5 : lo[0] - 0.5) - v[0], (cy ? hi[1] + 0.5 : lo[1] - 0.5) - v[1],
                                     (cz ? hi[2] + 0.5 : lo[2] - 0.5) - v[2]};
                double w[3];
                for (int k = 0; k < 3; k++) w[k] = (vm[0 + k] * u[0] + vm[4 + k] * u[1] + vm[8 + k] * u[2]) * 0.25;
                for (int i = 0; i < 3; i++)
                    ext[i] = std::fmax(ext[i], 2 * std::fabs(w[0] * ax[i][0] + w[1] * ax[i][1] + w[2] * ax[i][2]));
            }
    const double s = 0.14; // sin 8 degrees
    const double tilt[3] = {ext[1] * s, (ext[0] + ext[2]) * s, ext[1] * s};
    const float floor_dims[3] = {7.5f, 7.5f, 15.f};
    for (int k = 0; k < 3; k++) {
        const double d = std::ceil((ext[k] + tilt[k] + 2 * g_margin) * 2) / 2; // to 0.5 m: stable across small tilts
        dims[k] = std::fmin(1000.f, std::fmax(floor_dims[k], float(d)));
    }
    return true;
}

// Box pose at the hull, as adopt placed one before fitting: heading (yaw only), 1.5 m above the hull origin.
void box_at_hull(const BodySnap& hull, double* m) {
    double fx = hull.R[0 * 3 + 2], fz = hull.R[2 * 3 + 2];
    const double len = std::hypot(fx, fz);
    if (len > 1e-6) fx /= len, fz /= len;
    else fx = 0, fz = 1;
    m[0] = fz, m[1] = 0, m[2] = -fx, m[8] = fx, m[9] = 0, m[10] = fz;
    m[12] = hull.pos[0], m[13] = hull.pos[1] + 1.5, m[14] = hull.pos[2];
}

void reattach(Anchor& a, const BlockHit& h, const Sources& src, const BodySnap& hull) {
    // The same vehicle again (turned back on, physics came back, a jump that wasn't a return): the frozen box may be
    // far from where the ship is now, so put it back on the hull. A new vehicle id is a respawn INTO the frozen box:
    // keep the box exactly where it is.
    // Either way the box is then refitted to the ship as it is now (an edit may have made it bigger): a respawn sits in
    // the old box, so re-centring on it moves nothing the player sees.
    {
        double m[16];
        float dims[3];
        if (fit_box(h.body, h.voxel, hull, m, dims)) {
            memcpy(a.box, m, sizeof m);
            if (a.vid == h.vid)
                for (int k = 0; k < 3; k++) dims[k] = std::fmax(dims[k], a.dims[k]);
            if (memcmp(dims, a.dims, sizeof dims)) {
                memcpy(a.dims, dims, sizeof dims);
                swlog("%s: box %.1f x %.1f x %.1f m", a.name.c_str(), a.dims[0], a.dims[1], a.dims[2]);
            }
        } else if (a.vid == h.vid) {
            box_at_hull(hull, a.box);
        }
    }
    a.inactive = false;
    const bool rebuilt = !a.obj;
    if (rebuilt && !create_objects(a, a.box, src)) return;
    const bool respawn = a.vid != h.vid;
    if (respawn ||
        (!a.gated && (rebuilt || !a.links_ok || cell_of(a.box[12]) != a.cx || cell_of(a.box[14]) != a.cz))) {
        // A respawn (the game wrote our name with its own position) or a rebuilt box (maybe in another tile). A gated
        // ship keeps its original links; the gate links it again when someone stands at the block.
        a.links_ok = bind_links(a, h.vid, a.box + 12);
        if (respawn) {
            a.gated = false; // the respawn names our box (the game wrote it)
            swlog("%s: vehicle %d -> %d (respawn)", a.name.c_str(), a.vid, h.vid);
        }
        // A Return into the box wouldn't open the editor: the ship goes to its original workbench instead (gated;
        // the gate tries our box again when someone stands at the block). With no original known the ship must not
        // stay linked to it: retire the box (renamed, the server finds no box by this name and refuses the Return)
        // and build a new one, with fresh ids, no sooner than 30 s from now.
        if (!a.links_ok && a.obj && !box_findable(a, "link") && !link_original(a, h.vid) && retire_objects(a)) {
            a.retry_tick = ++a.drops >= 3 ? UINT64_MAX : g_ticks + 1800;
            swlog("%s: box retired; %s", a.name.c_str(), a.drops >= 3 ? "3 in a row, no new one for this ship" : "a new one in 30 s");
        }
        if (a.links_ok) a.drops = 0, a.retry_tick = 0;
    }
    a.vid = h.vid, a.rb = h.rb, a.body = h.body;
    memcpy(a.voxel, h.voxel, sizeof a.voxel);
    relate(a, hull, a.box);
    if (a.obj && objects_alive(a)) {
        poke_matrix(a.obj, a.box);
        if (!poke_size(a.obj, a.dims)) swlog("%s: couldn't write the box size", a.name.c_str());
    }
    compute_console_rel(a, hull);
    a.last = hull, a.have_last = true;
    a.st = AState::following;
    a.jumped = false;
    a.gone_scans = a.stay_scans = a.sim_scans = 0;
    a.no_block_scans = 0;
}

// Characters found by the last scan. Only compared and read under SEH after a vtable check (never written), so a
// freed one is skipped or, at worst, read as a stale position.
std::vector<const void*> g_chars;
void g_chars_clear() { g_chars.clear(); }
double g_reach = 3.0;               // metres from the block that make Return To Workbench available (0 = always)
constexpr ULONGLONG kLingerMs = 4000; // links stay on our box this long after the last character left the block

// Is any character within reach of world point p?
bool someone_within(const double* p, double r) {
    for (const void* ch : g_chars) {
        double q[3];
        if (peek_qword(ch) != g_vt_char || !read_doubles(static_cast<const uint8_t*>(ch) + 0x68, q, 3)) continue;
        if (!std::isfinite(q[0]) || !std::isfinite(q[1]) || !std::isfinite(q[2])) continue;
        if (std::hypot(q[0] - p[0], q[1] - p[1], q[2] - p[2]) <= r) return true;
    }
    return false;
}
bool someone_near(const double* p) { return someone_within(p, g_reach); }
constexpr double kBoxNear = 25; // someone this close to a frozen box may still use it (left the editor, spawns later)

// Links the following ship to our box only while someone is at the block; otherwise to its original workbench, so
// the game offers Return To Workbench only there. Ships whose original is unknown stay linked.
// Within this distance (x/z) of its home workbench a vehicle uses that workbench, never ours: 2026-11-22 a Return at
// the base dock, with our area overlapping the dock's, removed the ship and never opened the editor (ship lost).
// Root cause found 2026-12-09: the copy kept its source's object id, which in a busy tile belongs to another object
// (see create_objects / box_findable). Fixed in 0.7.2; this guard stays until that is confirmed in game.
constexpr double kHomeRange = 300;

void gate(Anchor& a, const BodySnap& b) {
    const Orig* o = orig_of(a.name);
    if (!o) return;
    const bool at_home = std::hypot(a.box[12] - o->rec_pos[0], a.box[14] - o->rec_pos[2]) < kHomeRange;
    const ULONGLONG now = GetTickCount64();
    bool want;
    if (at_home) {
        want = false;
        a.near_ms = 0;
    } else if (g_reach <= 0 || !g_vt_char) {
        want = true; // gating off: away from home the vehicle always belongs to its onboard workbench
    } else {
        double p[3];
        for (int k = 0; k < 3; k++) {
            p[k] = b.pos[k];
            for (int i = 0; i < 3; i++) p[k] += b.R[k * 3 + i] * a.blk_rel[i];
        }
        if (someone_near(p)) a.near_ms = now;
        want = a.near_ms && now - a.near_ms < kLingerMs;
    }
    if (want == !a.gated || now - a.gate_try_ms < 500) return;
    a.gate_try_ms = now;
    if (want) {
        if (bind_links(a, a.vid, a.box + 12)) {
            a.gated = false, a.links_ok = true;
            swlog("%s: someone at the block; vehicle %d can return to this workbench", a.name.c_str(), a.vid);
        }
    } else if (set_vehicle_links(g_fns, g_scene, a.vid, o->rec_name.c_str(), o->rec_pos, o->grp_name.c_str(),
                                 o->grp_pos)) {
        a.gated = true, a.links_ok = false;
        swlog("%s: nobody at the block; vehicle %d linked to '%s'", a.name.c_str(), a.vid, o->rec_name.c_str());
    }
}

Sources g_last_src;            // the last sources a scan found, kept while their destruction hasn't bumped the epoch
uint64_t g_last_src_epoch = 0;
void g_last_src_clear() { g_last_src = Sources{}; }
void forget_last_src(void* self) {
    if (self && (self == g_last_src.grid || self == g_last_src.con)) g_last_src = Sources{};
}

void on_scan_done() {
    ScanOut& s = g_scan;
    void* world = g_world.load();
    if (s.gen != g_gen || s.world != world) return; // the world changed while scanning
    g_chars.assign(s.chars, s.chars + s.nchars);
    static bool cap_logged = false;
    if (s.nchars >= kMaxChars && !cap_logged)
        cap_logged = true, swlog("%d+ characters found; some are ignored (Return at the block may not show)", kMaxChars);
    if (s.grid_src) g_last_src = Sources{s.grid_src, s.con_src}, g_last_src_epoch = s.epoch;
    Sources src = g_last_src;
    if (g_last_src_epoch != g_free_epoch.load()) src = g_last_src = Sources{}; // one of them was freed
    if (src.grid && src.con) g_need_sources = false;
    if (s.scene && s.scene != g_scene) {
        if (g_scene) forget_world("a different live scene");
        g_scene = s.scene, g_scene_world = s.world;
    }
    if (!g_scene || !g_enabled) return;
    const bool sim = game_in_simulation();
    for (auto& a : g_anchors) a.stay_seen = false;
    for (int i = 0; i < s.n; i++) {
        const BlockHit& h = s.blocks[i];
        BodySnap hull{};
        // Still in the world, and still the same ship (a freed body's address may have been reused).
        if (watch_body(world, h.rb, &hull) != 1 || !chain_ok(h.rb, h.body, h.vid)) continue;
        if (Anchor* a = anchor_by_vid(h.vid)) {
            if (a->inactive) continue;
            if (a->st == AState::frozen && a->jumped) {
                // The returned hull at home: wait for its respawn. A return opens the editor, so a hull still here
                // after 3 scans outside it was a glitch, not a return: follow it again.
                if (a->stay_seen) continue; // another block of the same ship: count once per scan
                a->stay_seen = true;
                a->stay_scans = sim ? a->stay_scans + 1 : 0;
                if (a->stay_scans < 3) continue;
                swlog("%s: vehicle %d jumped but nobody is editing; following it again", a->name.c_str(), h.vid);
                a->jumped = false;
                reattach(*a, h, src, hull);
                continue;
            }
            const bool frozen = a->st == AState::frozen;
            if (!frozen && a->rb == h.rb && g_ticks < a->retry_tick) continue; // a dropped box: rebuilt later
            if (frozen || a->rb != h.rb || !a->obj || (!a->links_ok && !a->gated)) reattach(*a, h, src, hull);
            continue;
        }
        void* rec = find_record(g_scene, h.vid);
        char rn[64] = "";
        uint32_t cap = 0;
        if (rec && string_read(rec, 0x68, rn, sizeof rn, &cap) > 0)
            if (Anchor* a = anchor_by_name(rn))
                if (a->st == AState::frozen) {
                    reattach(*a, h, src, hull);
                    continue;
                }
        adopt(h, src, hull);
    }
    // A frozen box whose name a vehicle without the block now carries: most likely the respawn after the block was
    // removed in the editor. Give THAT vehicle its original link back (after 3 scans: it may lack physics yet), keep
    // the box in case the real respawn still comes.
    for (auto& a : g_anchors) {
        int vid = 0;
        if (a.inactive || a.st != AState::frozen || !find_record_named(g_scene, a.name.c_str(), a.vid, &vid)) continue;
        bool has_block = false;
        for (int k = 0; k < s.n; k++) has_block |= s.blocks[k].vid == vid;
        a.no_block_scans = has_block ? 0 : a.no_block_scans + 1;
        if (a.no_block_scans < 3) continue;
        a.no_block_scans = 0;
        if (const Orig* o = orig_of(a.name)) {
            set_vehicle_links(g_fns, g_scene, vid, o->rec_name.c_str(), o->rec_pos, o->grp_name.c_str(), o->grp_pos);
            a.linked_at_freeze = false;
            swlog("%s: vehicle %d has no Ship Workbench block; it goes back to '%s'", a.name.c_str(), vid,
                  o->rec_name.c_str());
        } else {
            // No original to give it: leave its box live where it stands so it can still return there, but stop
            // waiting for a respawn with the block.
            a.inactive = true;
            swlog("%s: vehicle %d has no Ship Workbench block and no known original; box kept where it is",
                  a.name.c_str(), vid);
        }
    }
    for (auto& a : g_anchors)
        if (!a.stay_seen) a.stay_scans = 0; // only consecutive sightings of a jumped hull count
    // Frozen, the ship is gone from the scene, no vehicle names the box, and the game is in plain simulation (nobody
    // can be editing in it): the ship was despawned or went to another workbench. ~10 s covers editor -> spawn.
    for (size_t i = 0; i < g_anchors.size();) {
        Anchor& a = g_anchors[i];
        if (a.st == AState::frozen && !a.inactive) {
            int holder = 0;
            if (sim) a.sim_scans++;
            // Someone at the box (just left the editor, may spawn from its console) holds it for ~3 min of play;
            // a full character list counts as "maybe someone".
            const bool held = a.sim_scans < 90 && (g_chars.size() >= size_t(kMaxChars) || someone_within(a.box + 12, kBoxNear));
            const bool gone = sim && !scene_has_vehicle(g_scene, a.vid) &&
                              !find_record_named(g_scene, a.name.c_str(), -1, &holder) && !held;
            a.gone_scans = gone ? a.gone_scans + 1 : 0;
            // A box the ship was returned into waits ~20 min of play (not counting the editor) for the respawn; others
            // ~10 s. With gating off (reach 0, original unknown) every ship counts as returned, hence a limit at all.
            if (a.gone_scans >= (a.linked_at_freeze ? 600 : 5) && retire_objects(a)) {
                swlog("%s: vehicle %d is gone and nobody is editing; box retired", a.name.c_str(), a.vid);
                g_anchors.erase(g_anchors.begin() + i);
                continue;
            }
        }
        i++;
    }
    // Frozen boxes nobody names any more (the ship was despawned for good): retire after ~10 min. While you edit in the
// workbench nothing names the box either, so this must outlast any normal edit; a later respawn still gets a new box.
    for (size_t i = 0; i < g_anchors.size();) {
        Anchor& a = g_anchors[i];
        int vid = 0;
        if (sim && a.st == AState::frozen && !find_record_named(g_scene, a.name.c_str(), -1, &vid)) a.idle_scans++;
        else a.idle_scans = 0;
        // Only when all slots are taken: a frozen box nobody names may be the one someone is editing in.
        int active = 0;
        for (auto& e : g_anchors) active += !e.inactive;
        if (a.idle_scans >= (a.linked_at_freeze ? 600 : 300) && active >= kMaxAnchors && retire_objects(a)) {
            swlog("%s: no vehicle names this box any more; retired", a.name.c_str());
            g_anchors.erase(g_anchors.begin() + i);
        } else {
            i++;
        }
    }
    // Vehicles naming one of our boxes that we don't track and that don't carry the block (a world saved while
    // bound, or the block removed): give them their original workbench back if we know it.
    int vids[64];
    char names[64][32];
    const int nr = records_with_prefix(g_scene, kNamePrefix, vids, names, 64);
    for (int r = 0; r < nr; r++) {
        const std::string key = is_retired(names[r]) ? base_of_retired(names[r]) : std::string(names[r]);
        if (key.empty() || anchor_by_name(names[r])) continue;
        bool has_block = false;
        for (int k = 0; k < s.n; k++) has_block |= s.blocks[k].vid == vids[r];
        if (has_block) continue;
        if (const Orig* o = orig_of(key))
            if (set_vehicle_links(g_fns, g_scene, vids[r], o->rec_name.c_str(), o->rec_pos, o->grp_name.c_str(),
                                  o->grp_pos))
                swlog("vehicle %d named untracked box %s; back to '%s'", vids[r], names[r], o->rec_name.c_str());
    }
    int active = 0;
    for (auto& a : g_anchors) active += !a.inactive && a.st == AState::following;
    g_line_count.store(active, std::memory_order_relaxed);
}

void update_anchor(Anchor& a, void* world) {
    if (a.inactive) return;
    const bool alive = objects_alive(a);
    if (a.st != AState::following || !a.rb) return;
    BodySnap now{};
    const int found = watch_body(world, a.rb, &now);
    if (found < 0) return;
    bool jumped = false;
    if (found == 1 && a.have_last) {
        const double d = std::hypot(now.pos[0] - a.last.pos[0], now.pos[1] - a.last.pos[1], now.pos[2] - a.last.pos[2]);
        jumped = d > 1.5 || off_deg(now.R, a.last.R) > 5;
    }
    if (!found || jumped || !chain_ok(a.rb, a.body, a.vid)) {
        swlog("%s: hull %s; box frozen at (%.1f, %.1f, %.1f)", a.name.c_str(),
              !found ? "left" : (jumped ? "jumped" : "changed"), a.box[12], a.box[13], a.box[14]);
        a.st = AState::frozen, a.rb = nullptr, a.have_last = false;
        a.jumped = found && jumped;
        a.linked_at_freeze = !a.gated && a.links_ok;
        a.gone_scans = a.stay_scans = a.sim_scans = 0;
        return;
    }
    a.last = now, a.have_last = true;
    double m[16];
    memcpy(m, a.box, sizeof m);
    if (!box_from(a, now, m)) return;
    memcpy(a.box, m, sizeof m);
    if (!alive) return; // rebuilt by the next scan
    migrate(a);
    if (!objects_alive(a)) return;
    gate(a, now);
    poke_matrix(a.obj, a.box);
    if (a.con) {
        double cm[16];
        console_from(a, now, a.box, cm);
        clamp_console_cell(a.con, cm, a.cx, a.cz);
        poke_matrix(a.con, cm);
    }
}

void turn_off() {
    size_t back = 0, kept = 0;
    for (size_t i = 0; i < g_anchors.size();) {
        Anchor& a = g_anchors[i];
        int holder = 0;
        const bool named = find_record_named(g_scene, a.name.c_str(), -1, &holder) != nullptr;
        // A frozen box nobody names may be the one you're editing in (the respawn will carry its name): keep it.
        // Not named: nothing to restore (gated, or its ship is gone); keep it only while someone may edit in it.
        // Not named: nothing to restore; retire it only when verifiably nobody is editing (else keep it inactive).
        const bool restored = named ? restore_links(a) : game_in_simulation() && !a.linked_at_freeze;
        if (restored && retire_objects(a)) {
            // origins.txt keeps this entry: a save made earlier may still name the box.
            g_anchors.erase(g_anchors.begin() + i);
            back++;
        } else {
            a.links_ok = false;
            // No original to return to: keep the box live where it is so the ship can still use it; the hooks keep
            // tracking it. Turning back on resumes following.
            a.inactive = true;
            kept++;
            i++;
        }
    }
    g_line_count.store(0);
    g_enabled = false;
    say(Tone::off, "Onboard workbenches off (%zu back to their workbench%s). %s turns them back on.", back,
        kept ? ", some kept: no original workbench known" : "", g_key_name.c_str());
}

bool key_down() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    if (pid != GetCurrentProcessId()) return false;
    auto held = [](int k) { return (GetAsyncKeyState(k) & 0x8000) != 0; };
    if ((g_mods & 1) && !held(VK_CONTROL)) return false;
    if ((g_mods & 2) && !held(VK_SHIFT)) return false;
    if ((g_mods & 4) && !held(VK_MENU)) return false;
    return held(int(g_vk));
}

void tick(const swml_event*, void*) {
    std::lock_guard<std::recursive_mutex> lock(g_mu);
    g_ticks++;
    // Physics must have stepped within the last 2 loop iterations (menus, pauses and loading screens stop it). The
    // destructor hooks handle teardown; this only keeps us from acting on a paused or half-built world.
    const uint64_t steps = g_steps.load(std::memory_order_relaxed);
    if (steps != g_prev_steps) g_prev_steps = steps, g_fresh_tick = g_ticks;
    const bool running = g_ticks - g_fresh_tick <= 2;
    void* world = g_world.load();
    if (running && world != g_scene_world) {
        if (g_scene) {
            // The game-state destructor didn't fire, so the scene and tiles may still be live: retire what is
            // verifiably ours before forgetting it (objects_alive checks tile, ring and identity first).
            for (auto& a : g_anchors) retire_objects(a);
            forget_world("new physics world");
        }
        g_scene_world = world;
    }
    if (!running)
        for (auto& a : g_anchors) a.have_last = false; // re-seed after the gap instead of seeing a "jump"

    const bool down = key_down();
    if (down && !g_key_was_down) {
        if (g_enabled && running && g_scene) {
            if (game_in_simulation() || !g_vt_app || !g_vt_sim) turn_off(); // unknown state: still allow off
            else say(Tone::off, "Leave the editor first; then %s turns onboard workbenches off.", g_key_name.c_str());
        }
        else if (!g_enabled) {
            g_enabled = true;
            for (auto& a : g_anchors)
            {
                a.inactive = false, a.st = AState::frozen, a.rb = nullptr, a.links_ok = false, a.gated = false;
                a.gone_scans = a.stay_scans = a.no_block_scans = a.idle_scans = 0; // jumped kept: may be mid-edit
                a.linked_at_freeze = true; // kept while off: a ship may have been returned into it
            }
            say(Tone::on, "Onboard workbenches on.");
        }
    }
    g_key_was_down = down;

    if (g_scan_state.load(std::memory_order_acquire) == 2) {
        if (running) on_scan_done();
        g_scan_state.store(0, std::memory_order_release);
    }
    if (!running || !g_ok) return;
    // Without the destructor hooks we can't know when the game frees things: do nothing at all.
    static bool warned = false;
    if (!hooks_ok()) {
        if (!warned) warned = true, swlog("destructor hooks missing; ship workbenches stay off");
        return;
    }

    if (g_scene)
        for (auto& a : g_anchors) update_anchor(a, world);

    if (g_enabled && g_ticks % 120 == 0 && g_scan_state.load() == 0) start_scan(!g_scene, g_need_sources);
    if (g_ticks % 600 == 0)
        for (auto& a : g_anchors)
            swlog("%s: vehicle %d %s, box (%.1f, %.1f, %.1f) tile (%d, %d)%s", a.name.c_str(), a.vid,
                  a.st == AState::following ? "following" : "frozen", a.box[12], a.box[13], a.box[14], a.cx, a.cz,
                  a.obj ? "" : " [no box yet]");
}

void present(HDC dc) {
    if (!physics_running()) return;
    std::string msg;
    {
        std::lock_guard<std::mutex> lock(g_text_mu);
        if (GetTickCount64() < g_msg_until) msg = g_msg;
    }
    const int n = g_line_count.load(std::memory_order_relaxed);
    std::string line;
    if (n > 0)
        line = std::to_string(n) + (n == 1 ? " onboard workbench" : " onboard workbenches") + " active (" + g_key_name +
               " = turn off)";
    if (!msg.empty()) gltext::draw_top(dc, msg.c_str(), 24, 70, {1.f, 1.f, 1.f, 1.f});
    if (!line.empty()) gltext::draw_top(dc, line.c_str(), 18, msg.empty() ? 70 : 104, {1.f, 0.85f, 0.35f, 1.f});
}

bool setup() {
    if (!swml2::require(SWML_CAP_GAME_LOOP, "Onboard Workbench")) return false;
    // Before any game address is used (the hooks install after setup).
    const int missing = addr_find::init(game_addrs::kRecipes, game_addrs::kChecks,
                                        [](const char* name) { swlog("game address not found: %s", name); });
    swlog("game build %08x; addresses found at run time (reference build %08x): %d of %zu not found", game_build(),
          game_addrs::kRefBuild, missing, std::size(game_addrs::kRecipes));
    std::wstring key;
    if (swml2::setting(L"workbench", L"hotkey", key) == SWML_OK && !key.empty()) {
        std::string k;
        k.reserve(key.size());
        for (wchar_t wc : key) k += static_cast<char>(wc);
        if (auto b = swml_input::parse(k)) {
            g_vk = b->key, g_mods = b->modifiers;
            g_key_name = k;
            for (auto& ch : g_key_name) ch = char(toupper(static_cast<unsigned char>(ch)));
        } else {
            swlog("hotkey '%s' not understood; using f8", k.c_str());
        }
    }
    const uintptr_t base = game_base();
    const DWORD t0 = GetTickCount();
    g_vt_sign = rtti_vtable(base, ".?AUc_scene_vehicle_component_sign@@");
    for (const char* c : kCompClasses) {
        const std::string n = std::string(".?AUc_scene_vehicle_component_") + c + "@@";
        if (uintptr_t v = rtti_vtable(base, n.c_str())) g_vt_comps.push_back(v);
    }
    std::sort(g_vt_comps.begin(), g_vt_comps.end());
    g_vt_comps.erase(std::unique(g_vt_comps.begin(), g_vt_comps.end()), g_vt_comps.end());
    g_vt_rigid = rtti_vtable(base, ".?AVbtRigidBody@@");
    g_vt_scene = rtti_vtable(base, ".?AUc_scene@@");
    g_vt_grid = rtti_vtable(base, ".?AUc_scene_object_edit_grid@@");
    g_vt_tdef = rtti_vtable(base, ".?AUc_scene_tile_definition@@");
    g_vt_inter = rtti_vtable(base, ".?AUc_scene_object_interactable@@");
    g_vt_char = rtti_vtable(base, ".?AUc_scene_object_character@@"); // optional: without it the gate is off
    g_vt_app = rtti_vtable(base, ".?AUc_application_state_game@@");
    if (!g_vt_app) g_vt_app = rtti_vtable(base, ".?AVc_application_state_game@@");
    g_vt_sim = rtti_vtable(base, ".?AUc_game_state_simulation@@"); // without these, boxes are never auto-retired
    std::wstring reach;
    if (swml2::setting(L"workbench", L"reach", reach) == SWML_OK && !reach.empty()) g_reach = _wtof(reach.c_str());
    std::wstring margin;
    if (swml2::setting(L"workbench", L"margin", margin) == SWML_OK && !margin.empty())
        g_margin = std::fmin(20.0, std::fmax(0.5, _wtof(margin.c_str())));
    static const uint8_t kNew[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0xEB, 0x0F, 0x48, 0x8B, 0xCB, 0xE8,
                                   0, 0, 0, 0, 0x85, 0xC0, 0x74, 0x13, 0x48, 0x8B, 0xCB, 0xE8};
    // Ring grow (rva 0x943d60 on 0x6b1d3ac3, 0x942a80 on 0x6b17ced0): the pattern runs up to its call of the aligned
    // allocator (rva 0xa65e84; 0xa64ba4 on 0x6b17ced0).
    static const uint8_t kGrow[] = {0x40, 0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0xF9, 0x8B, 0xF2, 0x3B, 0x51, 0x08,
                                    0x0F, 0x84, 0, 0, 0, 0, 0x48, 0x89, 0x6C, 0x24, 0x48, 0x85, 0xD2, 0x0F, 0x84, 0, 0,
                                    0, 0, 0x48, 0x89, 0x5C, 0x24, 0x40, 0xBA, 0x10, 0x00, 0x00, 0x00, 0x8B, 0xDE, 0x48,
                                    0xC1, 0xE3, 0x03, 0x48, 0x8B, 0xCB};
    const uintptr_t op_new = find_code(base, kNew, "xxxxxxxxxxxxxxx????xxxxxxxx");
    const uintptr_t grow = find_code(base, kGrow, "xxxxxxxxxxxxxxxxx????xxxxxxxxx????xxxxxxxxxxxxxxxxxxx");
    uintptr_t malloc_fn = 0, aligned = 0;
    if (op_new) malloc_fn = op_new + 0x1a + 5 + *reinterpret_cast<const int32_t*>(op_new + 0x1b);
    if (grow && *reinterpret_cast<const uint8_t*>(grow + sizeof kGrow) == 0xE8)
        aligned = grow + sizeof kGrow + 5 + *reinterpret_cast<const int32_t*>(grow + sizeof kGrow + 1);
    g_fns.base = base;
    g_fns.op_new = reinterpret_cast<void* (*)(size_t)>(op_new);
    g_fns.c_malloc = reinterpret_cast<void* (*)(size_t)>(malloc_fn);
    g_fns.ring_grow = reinterpret_cast<void (*)(void*, uint32_t)>(grow);
    g_fns.aligned_alloc = reinterpret_cast<void* (*)(size_t, size_t)>(aligned);
    // Tile-object lookup by id (rva 0x5cb810 on 0x6b1d3ac3, 0x5ca5d0 on 0x6b17ced0, 0x56adf0 on 0x6b0b0b98; pattern
    // unique in all). Optional:
    // without it boxes still get fresh ids, only the "does the game find our box" check is skipped.
    static const uint8_t kFindId[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x8b, 0x59, 0x20, 0x45,
                                      0x33, 0xdb, 0x45, 0x8b, 0xd3, 0x44, 0x8b, 0xca};
    const uintptr_t find_id = find_code(base, kFindId, "xxxxxxxxxxxxxxxxx");
    g_fns.find_by_id = reinterpret_cast<void* (*)(void*, uint32_t)>(find_id);
    if (!find_id) swlog("tile-object id lookup not found; the box id check is off (boxes still get fresh ids)");
    const bool build_ok = game_build() == kGameBuild;
    if (!build_ok)
        swlog("game build %08x, this version was made for %08x (struct offsets may have moved); staying off",
              game_build(), kGameBuild);
    g_ok = build_ok && g_vt_sign && g_vt_rigid && g_vt_scene && g_vt_grid && g_vt_tdef && g_vt_inter && op_new && grow &&
           aligned;
    auto rva = [base](uintptr_t a) { return static_cast<unsigned long long>(a ? a - base : 0); };
    swlog("lookups (rva): sign %llx rigid %llx scene %llx grid %llx tiledef %llx console %llx new %llx grow %llx "
          "aligned %llx find-id %llx (%lu ms) -> %s",
          rva(g_vt_sign), rva(g_vt_rigid), rva(g_vt_scene), rva(g_vt_grid), rva(g_vt_tdef), rva(g_vt_inter), rva(op_new),
          rva(grow), rva(aligned), rva(find_id), static_cast<unsigned long>(GetTickCount() - t0), g_ok ? "ON" : "OFF");
    load_origs();
    swml_handle handle = 0;
    const bool ok = swml2::on("swml.loop.begin", tick, nullptr, handle) == SWML_OK;
    swlog("component classes: %zu vtables", g_vt_comps.size());
    swlog("return at the block: %s (reach %.1f m); editor state: %s", g_vt_char && g_reach > 0 ? "on" : "off",
          g_reach, g_vt_app && g_vt_sim ? "readable" : "UNKNOWN (gone ships keep their box)");
    swlog("setup: hotkey %s, loop %s, hooks %s", g_key_name.c_str(), ok ? "ok" : "FAILED",
          hooks_ok() ? "ok" : "MISSING (checked again on first tick)");
    if (ok) {
        mod_status(g_ok ? "OK - ready (vehicles with an Onboard Workbench block get their own workbench)"
                        : "Off for this game version (see onboard_workbench.log)");
        present_add_callback(&present);
    }
    return ok;
}
ModSetup registration{setup};
} // namespace
