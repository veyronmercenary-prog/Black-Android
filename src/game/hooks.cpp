// Hooks for default.xbe
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <thread>

#include "app/app.h"
#include "common/mouse_keyboard.h"
#include "common/options.h"
#include "core/input.h"
#include "core/log.h"
#include "game/effects.h"
#include "game/layout.h"
#include "game/weapons.h"
#include "xdk/d3d8.h"
#include "xdk/hle.h"
#include "xdk/layout.h"

using namespace kernel;
using namespace layout;

namespace d3d {
void ViewScale(float xy);
}

namespace touch {
bool Firing();  // native/touch.cpp: a fire button of the touch controls, or a controller's right trigger, is held
}

namespace game {
void EspCamera();             // esp.cpp
void EspTick(X86Context& ctx);  // esp.cpp: the enemy health bars, a frame
bool GrenadeHeld();           // cheats.cpp: LT / throw grenade button is held
bool AltFireRecent();         // defined below: M203 under-barrel fire was active recently
void OnPlayerBulletShot(X86Context& ctx, uint32_t world, uint32_t me, bool allow_bullet_cheats = true);  // cheats.cpp
}

namespace {

constexpr uint32_t kDevice = SYM(D3D_Device);
constexpr uint32_t kInitDefaultState = 0x271710;

void WriteFloat(uint32_t va, float f) { std::memcpy(HostPtr(va), &f, 4); }

// what the library's vertical blank interrupt does that the game sees: count, event, callback
void VerticalBlank(X86Context& ctx) {
    uint32_t info = mem::AllocSystem(12);
    auto next = std::chrono::steady_clock::now();
    for (;;) {
        // the film decoder paces on the count: it stands still through a focus pause
        while (game::g_focus_paused) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            next = std::chrono::steady_clock::now();
        }
        next += std::chrono::microseconds(16667);
        std::this_thread::sleep_until(next);
        uint32_t count = R32(kDevice + XDK_CDevice_VBlankCount) + 1;
        W32(kDevice + XDK_CDevice_VBlankCount, count);
        ObjectRef event = FromPointer(kDevice + XDK_CDevice_VBlankEvent);
        SetEvent(*event);
        if (uint32_t callback = R32(kDevice + XDK_CDevice_VBlankCallback)) {
            W32(info, count);
            W32(info + 4, R32(kDevice + XDK_CDevice_SwapCount));
            W32(info + 8, 0);
            CallGuest(ctx, callback, {info});
        }
        // the game clears the event itself before each wait, which the host object does not see
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        ResetEvent(*event);
    }
}

}  // namespace

// the viewport as D3DDevice_SetViewport stores it, for the game's own readers
void StoreViewport(X86Context&, uint8_t*) {
    std::lock_guard<std::recursive_mutex> lock(d3d::Lock());
    const gpu::Viewport& v = d3d::State().viewport;
    uint32_t p = kDevice + XDK_CDevice_Viewport;
    W32(p, v.x);
    W32(p + 4, v.y);
    W32(p + 8, v.w);
    W32(p + 12, v.h);
    WriteFloat(p + 16, v.min_z);
    WriteFloat(p + 20, v.max_z);
}

// D3DDevice_GetViewportOffsetAndScale
X86_EXTERN_FUNC(__imp__sub_0026E9C0);
X86_FUNC(sub_0026E9C0) {
    StoreViewport(ctx, base);
    __imp__sub_0026E9C0(ctx, base);
}

// device fields the library's init sets and the game or its inlined library code reads, then the default states
void AfterCreateDevice(X86Context& ctx, uint8_t* base) {
    if (ctx.eax) return;
    W32(kDevice + XDK_CDevice_VertexShader, SYM(D3D_FvfShader));
    W32(kDevice + XDK_CDevice_AutoDepth, R32(kDevice + XDK_CDevice_Depth));
    WriteFloat(kDevice + XDK_CDevice_BackBufferScale, 1.0f);
    WriteFloat(kDevice + XDK_CDevice_BackBufferScale + 4, 1.0f);
    W32(kDevice + XDK_CDevice_DisplayFlags, 0x400000 | (app::Widescreen() ? 0x10000 : 0));  // 60 Hz, widescreen
    W32(kDevice + XDK_CDevice_VBlankEvent, 0x00040000);  // notification event
    W32(kDevice + XDK_CDevice_VBlankEvent + 4, 1);
    StoreViewport(ctx, base);
    uint32_t ecx = ctx.ecx;
    uint32_t edx = ctx.edx;
    CallGuest(ctx, kInitDefaultState, {});
    ctx.eax = 0;
    ctx.ecx = ecx;
    ctx.edx = edx;
    static bool started = false;
    if (!started) StartHostThread("vertical blank", VerticalBlank);
    started = true;
}

constexpr uint32_t kFrameCount = 0x2F4368;

// the game speed cheat: the game's steps take this share of the real time
static float Speed() { return float(std::clamp(game::Opt().game_speed, 25u, 200u)) / 100.0f; }

// seconds the last frame took, the frame time the game was made for at most, at the game speed
static float FrameTime() {
    using clock = std::chrono::steady_clock;
    static clock::time_point last;
    static uint32_t frame;
    static float dt = G<float>(kGameFrameTime);
    if (uint32_t f = R32(kFrameCount); f != frame) {
        auto now = clock::now();
        dt = std::min(std::chrono::duration<float>(now - last).count(), G<float>(kGameFrameTime));
        frame = f;
        last = now;
    }
    return dt * Speed();
}

// The game's timers step one fixed frame time a frame: they step the real one, so any frame rate plays at speed
X86_EXTERN_FUNC(__imp__sub_000BE3F0);
X86_FUNC(sub_000BE3F0) {
    uint32_t t = ctx.ecx;
    auto steps = [t] {
        double parts = double(R32(t + kTimerPartSteps)) / std::max(R32(t + kTimerDivisor), 1u);
        return R32(t + kTimerWholeSteps) + parts;
    };
    double before = steps();
    float time = G<float>(t + kTimerTime);
    __imp__sub_000BE3F0(ctx, base);
    float dt = FrameTime();
    G<float>(t + kTimerDt) = dt / std::max(R32(t + kTimerDivisor), 1u);
    G<float>(t + kTimerTime) = time + float((steps() - before) * dt);
}

// frame throttle: sleeps that gave the console's one CPU to the loader
X86_FUNC(sub_001F9130) { Return(ctx, ctx.eax, 1); }

// The Flash menus and HUD tick in milliseconds, 33 a call: the real ones, the part of one carried over
void WeaponsTick(X86Context& ctx);  // weapons.cpp: the weapons page's requests
void MenuTick(X86Context& ctx, uint8_t*) {
    WeaponsTick(ctx);
    game::EspTick(ctx);
    using clock = std::chrono::steady_clock;
    static clock::time_point last;
    static float carry;
    auto now = clock::now();
    carry += std::min(std::chrono::duration<float>(now - last).count(), G<float>(kGameFrameTime)) * 1000.0f;
    last = now;
    ctx.eax = uint32_t(carry);
    carry -= float(ctx.eax);
}

// what a step made once a frame at 30 becomes over the real frame: factor to the power of this
static float FrameShare() { return FrameTime() / G<float>(kGameFrameTime); }

static uint32_t Player() { return R32(kWorld) + kWorldPlayer; }

// weapon and its data
constexpr uint32_t kWeaponData = 0xEC;
constexpr uint32_t kWeaponOwner = 0xF0;
constexpr uint32_t kDataAimZoom = 0xB4;
// player
constexpr uint32_t kPlayerForward = 0xF0;
constexpr uint32_t kPlayerEye = 0x100;
constexpr uint32_t kPlayerWeapon = 0x29C;
constexpr uint32_t kPlayerZoom = 0x2A4;
constexpr uint32_t kPlayerFireRequest = 0x32C;

// The zoom of the aim grows or shrinks by a fixed share a frame
void ZoomStep(X86Context& ctx, uint8_t*) {
    float old = G<float>(R32(ctx.ecx + kWeaponOwner) + kPlayerZoom);
    float now = ctx.xmm[0].f[0];
    if (now == old || old <= 0) return;
    bool out = !G<uint8_t>(ctx.ecx + 0x105) && old > 1;  // back towards 1
    ctx.xmm[0].f[0] = out ? 1 + (old - 1) * std::pow((now - 1) / (old - 1), FrameShare())
                          : old * std::pow(now / old, FrameShare());
}

constexpr float kHalf = 3.14159265f / 360.0f;

// tangent of a setting's half angle over that of the game's 70 degrees
static float Widen(uint32_t degrees) {
    return std::tan(std::clamp(degrees, 45u, 140u) * kHalf) / std::tan(70 * kHalf);
}

static float g_gun = 1.0f;  // the gun's picture over the view's

// The view of play, 70 over the zoom: the setting from the hip, the game's own once the aim is in.
// ecx the weapon, xmm0 its zoom. Scripted cameras write theirs after this
void FieldOfView(X86Context& ctx, uint8_t*) {
    uint32_t data = R32(ctx.ecx + kWeaponData);
    float aim = data ? G<float>(data + kDataAimZoom) : 1;
    float zoom = ctx.xmm[0].f[0];
    float hip = aim > 1 ? std::clamp((aim - zoom) / (aim - 1), 0.0f, 1.0f) : 1.0f;
    float view = 1 + (Widen(game::Opt().fov) - 1) * hip;
    g_gun = view / (1 + (Widen(game::Opt().viewmodel_fov) - 1) * hip);
    float& fov = ctx.xmm[1].f[0];
    if (view != 1) fov = std::atan(std::tan(fov * kHalf) * view) / kHalf;
}

// The list of the first person models, gun, arms and muzzle mesh: drawn at the viewmodel setting
X86_EXTERN_FUNC(__imp__sub_00176F60);
X86_FUNC(sub_00176F60) {
    if (ctx.esi == R32(kDisplay) + kDisplayDrawLists + kAlphaDrawList * kDrawListSize) game::EspCamera();
    bool gun = g_gun != 1 && ctx.esi == R32(kDisplay) + kDisplayDrawLists + kGunDrawList * kDrawListSize;
    if (gun) d3d::ViewScale(g_gun);
    __imp__sub_00176F60(ctx, base);
    if (gun) d3d::ViewScale(1);
}

// What sits on the gun follows its picture: across the player's view a point or an axis grows by the same share,
// its depth stays
static void OnGun(uint32_t at, bool point) {
    float* v = &G<float>(at);
    const float* forward = &G<float>(Player() + kPlayerForward);
    const float* eye = &G<float>(Player() + kPlayerEye);
    float d[3];
    float depth = 0;
    for (int i = 0; i < 3; i++) {
        d[i] = v[i] - (point ? eye[i] : 0);
        depth += d[i] * forward[i];
    }
    for (int i = 0; i < 3; i++) v[i] += (g_gun - 1) * (d[i] - forward[i] * depth);
}

constexpr uint32_t kMatrixPosition = 48;  // the last of a matrix's four rows

// A locator's matrix moved onto the gun's picture, as a copy: the game's own stays where bullets start
static uint32_t Follow(uint32_t matrix, uint32_t owner, bool axes) {
    if (g_gun == 1 || matrix == 0x5655C0 || owner != Player()) return matrix;
    static uint32_t copy = mem::AllocSystem(64, 16);
    std::memcpy(HostPtr(copy), HostPtr(matrix), 64);
    for (uint32_t row = axes ? 0 : kMatrixPosition; row < 64; row += 16) OnGun(copy + row, row == kMatrixPosition);
    return copy;
}

constexpr uint32_t kEffectOwner = 0x44;

// VISUAL EFFECTS' MUZZLE FLASH: a matrix that puts what is drawn with it far below the level, out of every view
static uint32_t Nowhere() {
    static uint32_t zero = [] {
        uint32_t m = mem::AllocSystem(64, 16);
        std::memset(HostPtr(m), 0, 64);
        G<float>(m + 60) = 1;
        return m;
    }();
    return zero;
}
// an effect that follows or starts at a gun's muzzle, its locator 5 (ecx at both hooks). Not locator 0 as well: that
// is any object's root, a prop's fire's too
constexpr uint32_t kMuzzleLocator = 5;
static bool MuzzleCut(uint32_t locator) {
    return locator == kMuzzleLocator && effects::Prune(effects::kMuzzleFlash);
}

// the muzzle flash sprite, drawn with the matrix
void FlashSprite(X86Context& ctx, uint8_t*) {
    if (effects::Prune(effects::kMuzzleFlash)) {
        ctx.eax = Nowhere();
        return;
    }
    ctx.eax = Follow(ctx.eax, Player(), true);
}
// effects that follow a locator of their owner (edi)
void GunEffect(X86Context& ctx, uint8_t*) {
    if (MuzzleCut(ctx.ecx)) {
        ctx.eax = Nowhere();
        return;
    }
    ctx.eax = Follow(ctx.eax, ctx.edi, false);
}
// effects that start at one
void GunEffectStart(X86Context& ctx, uint8_t*) {
    if (MuzzleCut(ctx.ecx)) {
        ctx.edx = Nowhere();
        return;
    }
    ctx.edx = Follow(ctx.edx, R32(ctx.ebx + kEffectOwner), false);
}

// the player's muzzle flash mesh (no stack arguments): left out with the sprite
X86_EXTERN_FUNC(__imp__sub_0016B1E0);
X86_FUNC(sub_0016B1E0) {
    if (effects::Prune(effects::kMuzzleFlash)) {
        ctx.esp += 4;  // the return address: it takes nothing on the stack
        return;
    }
    __imp__sub_0016B1E0(ctx, base);
}

// VISUAL EFFECTS' BULLET TRACERS: a missed bullet's tracer (eax and the stack where it starts and ends), not drawn
X86_EXTERN_FUNC(__imp__sub_00168E20);
X86_FUNC(sub_00168E20) {
    if (effects::Prune(effects::kBulletFx)) {
        ctx.esp += 12;  // the return address and the two points
        return;
    }
    __imp__sub_00168E20(ctx, base);
}

// bullet and its shot
constexpr uint32_t kBulletShot = 0x70;
constexpr uint32_t kShotWeapon = 4;

// esi a bullet that missed, eax where its tracer starts
void TracerStart(X86Context& ctx, uint8_t*) {
    uint32_t shot = R32(ctx.esi + kBulletShot);
    uint32_t weapon = shot ? R32(shot + kShotWeapon) : 0;
    if (g_gun == 1 || !weapon || R32(weapon + kWeaponOwner) != Player()) return;
    static uint32_t copy = mem::AllocSystem(16, 16);
    std::memcpy(HostPtr(copy), HostPtr(ctx.eax), 16);
    ctx.eax = copy;
    OnGun(copy, true);
}

constexpr uint32_t kFromTracerA = 0x1DBAAB;  // return addresses of the two tracers
constexpr uint32_t kFromTracerB = 0x1DC4D4;

// The player's muzzle matrix: moved for the two tracers that start from it
X86_EXTERN_FUNC(__imp__sub_001D2860);
X86_FUNC(sub_001D2860) {
    uint32_t from = R32(ctx.esp);
    uint32_t out = R32(ctx.esp + 4);
    __imp__sub_001D2860(ctx, base);
    if (g_gun != 1 && (from == kFromTracerA || from == kFromTracerB)) OnGun(out + kMatrixPosition, true);
}

// Recoil dies away by a factor a frame. ebx the player: the kick a shot leaves (0x1EFE58) is spent here before
// it reaches the view, the cheat makes it nothing
void RecoilDecay(X86Context& ctx, uint8_t*) {
    bool none = game::Opt().no_recoil && ctx.ebx == Player();
    ctx.xmm[0].f[0] = none ? 0.0f : std::pow(ctx.xmm[0].f[0], FrameShare());
}

constexpr uint32_t kDataSwayShares = 0x104;

// The gun trails the stick by two shares a frame, read from the weapon's data: scaled for the four blends
static uint32_t g_sway;
static float g_sway_share[2];
void SwayBegin(X86Context& ctx, uint8_t*) {
    g_sway = ctx.eax + kDataSwayShares;
    for (int i = 0; i < 2; i++) {
        float& k = G<float>(g_sway + i * 4);
        g_sway_share[i] = k;
        k = 1 - std::pow(1 - k, FrameShare());
    }
}
void SwayEnd(X86Context&, uint8_t*) {
    if (!g_sway) return;
    for (int i = 0; i < 2; i++) G<float>(g_sway + i * 4) = g_sway_share[i];
    g_sway = 0;
}

// The player's move speed eases to the stick's by at most a fixed step a frame: the step of a frame at 30
void MoveEase(X86Context& ctx, uint8_t*) { ctx.xmm[1].f[0] *= FrameShare(); }

static float Dt() { return G<float>(R32(kWorld) + kTimerDt); }

// A wait set and tested once a frame lasts whole frames of the game's frame time: as many at any frame rate.
// rest is added, what the last wait ran over by
static float WholeFrames(float wait, float rest) {
    float step = G<float>(kGameFrameTime) / std::max(R32(R32(kWorld) + kTimerDivisor), 1u);
    if (!(Dt() < step)) return wait;
    int frames = 0;
    for (float left = wait; left > 0 && frames < 4096; left -= step) frames++;
    return std::max(frames, 1) * step + rest;
}

static bool g_idle_early;

// explosive weapon pacing and M203 conflict guard state
using ExpClock = std::chrono::steady_clock;
static ExpClock::time_point g_last_alt_fire{};
static ExpClock::time_point g_exp_next_fire{};
static ExpClock::time_point g_exp_last_log{};
static uint32_t g_exp_weapon = 0;
static uint32_t g_exp_last_state = 0;
static bool g_exp_we_set_req = false;
static bool IsSuppressorAnim(uint32_t state) { return state == 0x19 || state == 0x1A; }

namespace game {
bool AltFireRecent() {
    auto last = g_last_alt_fire;
    if (last.time_since_epoch().count() == 0) return false;
    return ExpClock::now() - last < std::chrono::milliseconds(350);
}
}  // namespace game

// weapon
constexpr uint32_t kWeaponState = 0xD8;
constexpr uint32_t kWeaponWait = 0xDC;
constexpr uint32_t kWeaponAmmo = 0xF4;
constexpr uint32_t kWeaponAltAmmo = 0xF8;  // the grenades under the barrel
constexpr uint32_t kWeaponBusy = 0x105;    // cleared by sub_001EEF50 once animation completes
constexpr uint32_t kWeaponEmptyA = 0x106;  // empty/fire-lock byte
constexpr uint32_t kWeaponEmptyB = 0x107;  // chamber/reload-lock byte
constexpr uint32_t kWeaponSemiLock = 0x109;  // forces trigger=0 at 0x1EF02D for clip==1 (RPG) or semi-auto (GRL)
constexpr uint32_t kWeaponReloadFlag = 0x10B;
// ammo: a shot takes one from each (0x1EFBBB)
constexpr uint32_t kAmmoTotal = 0x14;
constexpr uint32_t kAmmoClip = 0x18;

// the cheat: what the player's weapon had before its update, put back where it went down. A reload moves rounds
// from the reserve to the magazine, the reserve is put back too (both barrels: main and under-barrel M203)
struct KeptSlot {
    uint32_t ammo = 0;
    uint32_t total = 0;
    uint16_t clip = 0;
};
struct KeptAmmo {
    KeptSlot slots[2];
};

static uint32_t RoundsAt(uint32_t weapon, uint32_t offset) {
    uint32_t ammo = R32(weapon + offset);
    return ammo ? R32(ammo + kAmmoTotal) : 0;
}

static KeptAmmo KeepAmmo(uint32_t weapon, bool keep_main, bool keep_alt) {
    KeptAmmo kept{};
    if (R32(weapon + kWeaponOwner) != Player()) return kept;
    const uint32_t offsets[2] = {kWeaponAmmo, kWeaponAltAmmo};
    const bool keep[2] = {keep_main, keep_alt};
    for (int i = 0; i < 2; i++) {
        if (!keep[i]) continue;
        uint32_t ammo = R32(weapon + offsets[i]);
        if (!ammo) continue;
        kept.slots[i] = {ammo, R32(ammo + kAmmoTotal), G<uint16_t>(ammo + kAmmoClip)};
    }
    return kept;
}

static void RestoreAmmo(uint32_t weapon, const KeptAmmo& kept) {
    const uint32_t offsets[2] = {kWeaponAmmo, kWeaponAltAmmo};
    for (int i = 0; i < 2; i++) {
        const KeptSlot& s = kept.slots[i];
        if (!s.ammo || R32(weapon + offsets[i]) != s.ammo) continue;
        if (R32(s.ammo + kAmmoTotal) < s.total) W32(s.ammo + kAmmoTotal, s.total);
        if (G<uint16_t>(s.ammo + kAmmoClip) < s.clip) G<uint16_t>(s.ammo + kAmmoClip) = s.clip;
    }
}

// the wait between a weapon's shots. The frame of a first shot is part of it: the fire clip runs that frame too
// and holds its next shot where the wait ends
X86_EXTERN_FUNC(__imp__sub_001EEFD0);
X86_FUNC(sub_001EEFD0) {
    uint32_t weapon = R32(ctx.esp + 4);
    float& wait = G<float>(weapon + kWeaponWait);
    float rest = wait;
    float dt = Dt();
    uint32_t owner = R32(weapon + kWeaponOwner);
    bool is_player = owner == Player();
    bool is_m203 = false;
    bool is_exp_weapon = is_player && weapons::IsExplosiveWeapon(weapon, is_m203);
    bool is_explosive = is_exp_weapon && game::Opt().explosive_auto;
    bool inf_ammo = game::Opt().infinite_ammo;
    bool keep_main = inf_ammo || (is_explosive && !is_m203);
    bool keep_alt = inf_ammo || (is_explosive && is_m203);
    KeptAmmo kept = KeepAmmo(weapon, keep_main, keep_alt);
    uint32_t state_before = is_player ? R32(weapon + kWeaponState) : 0;
    auto now = ExpClock::now();
    // Verified stack args of sub_001EEFD0 (ret 0x20):
    //   +0x04 weapon, +0x08 main_trigger (RT), +0x0C alt_trigger (LT / M203), +0x10 grenade throw
    bool arg_main = is_player && G<uint8_t>(ctx.esp + 0x08) != 0;
    bool arg_alt = is_player && G<uint8_t>(ctx.esp + 0x0C) != 0;
    bool grenade_held = is_player && (game::GrenadeHeld() || arg_alt);
    // For explosive RPM, trust physical input only (reading kPlayerFireRequest back self-latches nonstop fire!)
    bool fire_held = is_player && (is_explosive ? (arg_main || touch::Firing())
                                                : (arg_main || R32(owner + kPlayerFireRequest) != 0 || touch::Firing()));
    bool exp_trigger = is_m203 ? grenade_held : fire_held;
    if (is_player && is_m203 && grenade_held) {
        g_last_alt_fire = now;
        // prevent M16A2+M203 LT from also throwing a hand grenade (0x1EF452 reads [esp+0x10])
        G<uint8_t>(ctx.esp + 0x10) = 0;
    }
    // keep explosive barrel chambered and clear verified semi-auto/busy locks once host RPM timer expires
    if (is_explosive) {
        if (weapon != g_exp_weapon) {
            if (g_exp_we_set_req && owner) W32(owner + kPlayerFireRequest, 0);
            g_exp_we_set_req = false;
            g_exp_weapon = weapon;
            g_exp_next_fire = {};
            g_exp_last_state = state_before;
        }
        int slot = is_m203 ? 1 : 0;
        KeptSlot& s = kept.slots[slot];
        if (s.ammo) {
            if (s.total < 2) s.total = 2;
            if (s.clip < 1) s.clip = 1;
            if (R32(s.ammo + kAmmoTotal) < 2) W32(s.ammo + kAmmoTotal, 2);
            if (G<uint16_t>(s.ammo + kAmmoClip) < 1) G<uint16_t>(s.ammo + kAmmoClip) = 1;
        }
        if (!exp_trigger) {
            if (g_exp_we_set_req) {
                W32(owner + kPlayerFireRequest, 0);
                g_exp_we_set_req = false;
            }
        } else if (now >= g_exp_next_fire) {
            if (wait > 0.0f) wait = 0.0f;
            if (state_before != 0 && !IsSuppressorAnim(state_before)) W32(weapon + kWeaponState, 0);
            // 0x1EF004..0x1EF02D zeroes trigger while semi-auto lock byte 0x109 is set for RPG/GRL
            G<uint8_t>(weapon + kWeaponBusy) = 0;
            G<uint8_t>(weapon + kWeaponEmptyA) = 0;
            G<uint8_t>(weapon + kWeaponEmptyB) = 0;
            G<uint8_t>(weapon + kWeaponSemiLock) = 0;
            G<uint8_t>(weapon + kWeaponReloadFlag) = 0;
            if (is_m203) {
                G<uint8_t>(ctx.esp + 0x0C) = 1;
            } else {
                G<uint8_t>(ctx.esp + 0x08) = 1;
                if (R32(owner + kPlayerFireRequest) == 0) {
                    W32(owner + kPlayerFireRequest, 1);
                    g_exp_we_set_req = true;
                }
            }
            g_idle_early = false;
        }
    }
    uint32_t main_rounds = RoundsAt(weapon, kWeaponAmmo);
    uint32_t alt_rounds = RoundsAt(weapon, kWeaponAltAmmo);
    __imp__sub_001EEFD0(ctx, base);
    bool main_shot = RoundsAt(weapon, kWeaponAmmo) < main_rounds;
    bool alt_shot = RoundsAt(weapon, kWeaponAltAmmo) < alt_rounds;
    bool shot = main_shot || alt_shot;
    uint32_t state_after = is_player ? R32(weapon + kWeaponState) : 0;
    if (is_player && is_m203 && (alt_shot || (grenade_held && state_after != 0 && !IsSuppressorAnim(state_after))))
        g_last_alt_fire = now;
    RestoreAmmo(weapon, kept);
    uint32_t me = R32(weapon + kWeaponOwner);
    // real explosions on wall/building/prop hits for normal bullet weapons, plus building/object
    // destruction detection for Realistic Destruction & Explosive Construction across any weapon shot
    bool normal_bullet = main_shot && !is_exp_weapon && !is_m203;
    bool exp_shot_for_const =
        (game::Opt().realistic_destruction || game::Opt().explosive_construction) &&
        (main_shot || (is_m203 && alt_shot));
    if (me == Player() && (normal_bullet || exp_shot_for_const)) {
        game::OnPlayerBulletShot(ctx, R32(kWorld), me, normal_bullet);
    }
    bool exp_fired = is_explosive && (is_m203 ? alt_shot : main_shot);
    bool state_fired = is_explosive && exp_trigger && state_after != 0 && !IsSuppressorAnim(state_after) &&
                       (g_exp_last_state == 0 || wait > rest);
    if (is_explosive && me == Player()) {
        float target_wait = 60.0f / float(std::clamp(game::Opt().explosive_rpm, 60u, 1800u));
        auto period = std::chrono::duration_cast<ExpClock::duration>(std::chrono::duration<float>(target_wait));
        if (exp_fired || state_fired) {
            g_exp_next_fire = now + period;
            if (wait > target_wait) wait = target_wait;
            G<uint8_t>(weapon + kWeaponSemiLock) = 0;
        } else if (exp_trigger) {
            if (now >= g_exp_next_fire) {
                wait = 0.0f;
                if (state_after != 0 && !IsSuppressorAnim(state_after)) W32(weapon + kWeaponState, 0);
                G<uint8_t>(weapon + kWeaponBusy) = 0;
                G<uint8_t>(weapon + kWeaponEmptyA) = 0;
                G<uint8_t>(weapon + kWeaponEmptyB) = 0;
                G<uint8_t>(weapon + kWeaponSemiLock) = 0;
                G<uint8_t>(weapon + kWeaponReloadFlag) = 0;
            } else {
                float remain = std::max(0.0f, std::chrono::duration<float>(g_exp_next_fire - now).count());
                if (wait > remain) wait = remain;
            }
        }
        g_exp_last_state = R32(weapon + kWeaponState);
        g_idle_early = false;
        if ((exp_fired || state_fired || exp_trigger) && now - g_exp_last_log > std::chrono::seconds(1)) {
            g_exp_last_log = now;
            LOGI("explosive: m203=%d st=%u->%u wait=%.3f->%.3f main=%u alt=%u fired=%d/%d arg=%d/%d hold=%d rpm=%u",
                 is_m203 ? 1 : 0, state_before, g_exp_last_state, rest, wait,
                 RoundsAt(weapon, kWeaponAmmo), RoundsAt(weapon, kWeaponAltAmmo),
                 exp_fired ? 1 : 0, state_fired ? 1 : 0,
                 arg_main ? 1 : 0, arg_alt ? 1 : 0,
                 exp_trigger ? 1 : 0, game::Opt().explosive_rpm);
        }
    }
    // the rapid fire cheat: a shot's wait, its fire mode's +0x20, is that many times shorter (up to 20x)
    uint32_t faster = std::clamp(game::Opt().rapid_fire, 1u, 20u);
    if (!exp_fired && !(is_explosive && !is_m203) && shot && me == Player() && wait > 0) wait /= float(faster);
    if (me == Player() && !(is_explosive && exp_trigger)) {
        if (R32(weapon + kWeaponState) != 1 || wait != rest) g_idle_early = false;
        else if (g_idle_early) W32(me + kPlayerFireRequest, 0);  // the fire request is spent, as on the console
    }
    if (wait == rest) return;
    // do not snap a cleared explosive wait or high rapid-fire wait back up to a full 30 Hz step
    if ((is_explosive && wait <= 0.0f) || (faster > 1 && shot && wait < dt)) return;
    wait = WholeFrames(wait, rest <= 0 && rest > -dt ? rest : -dt);
}

// animation controller
constexpr uint32_t kAnimOwner = 0;
constexpr uint32_t kAnimClip = 0x54;
constexpr uint32_t kAnimName = 0x5C;
constexpr uint32_t kAnimFrom = 0x90;
// animation clip
constexpr uint32_t kAnimClipHash = 0x18;
constexpr uint32_t kAnimClipFades = 0x88;
constexpr uint32_t kFadeSize = 0x28;
constexpr uint32_t kAnimClipFadeSlot = 0x1C8;  // the current fade
constexpr uint32_t kFireLoopHash = 0x6D9D2AC0;

static bool IsFireClip(const std::string& name) {
    static const char* fire[] = {"S_100", "S_110", "S_114", "S_130", "S_170", "S_176"};
    bool fired = false;
    for (auto f : fire) fired |= name.size() >= 5 && name.compare(name.size() - 5, 5, f) == 0;
    return fired;
}

// A fire clip that ends before the wait does hands over to the idle early: the request would start it again.
// An idle fading in over a looping fire clip holds it still instead of running it into its next shot
X86_EXTERN_FUNC(__imp__sub_0017B130);
X86_FUNC(sub_0017B130) {
    uint32_t ac = R32(ctx.esp + 4);
    uint32_t from = R32(ac + kAnimFrom);
    uint32_t clip = R32(ac + kAnimClip);
    if (R32(ac + kAnimOwner) != Player() || !clip) return __imp__sub_0017B130(ctx, base);
    int16_t slot = G<int16_t>(clip + kAnimClipFadeSlot);
    uint32_t fade = clip + kAnimClipFades + slot * kFadeSize;
    __imp__sub_0017B130(ctx, base);
    if (G<int16_t>(clip + kAnimClipFadeSlot) == slot || FrameShare() >= 1) return;
    uint32_t weapon = R32(R32(ac + kAnimOwner) + kPlayerWeapon);
    bool dummy_m203 = false;
    bool exp_auto = game::Opt().explosive_auto && weapon && weapons::IsExplosiveWeapon(weapon, dummy_m203);
    if (!exp_auto && weapon && R32(weapon + kWeaponState) == 1) {
        if (!IsFireClip(ReadCString(ac + kAnimName, 13))) g_idle_early = true;
    }
    // from +0x10 3 and its hash: the looping fire clip
    bool fire = from && R32(from + 0x10) == 3 && R32(from + kAnimClipHash) == kFireLoopHash;
    if (fire && G<uint16_t>(fade + 0x24)) W32(fade + 0x18, 2);
}

// how long a shot holds an enemy's gun sound: past the wait
X86_EXTERN_FUNC(__imp__sub_0013FC20);
X86_FUNC(sub_0013FC20) {
    float& hold = G<float>(ctx.esp + 8);
    hold = WholeFrames(hold, Dt());
    __imp__sub_0013FC20(ctx, base);
}

// physics [kPhysics]: +0 the solver
constexpr uint32_t kPhysics = 0x2D45F4;
constexpr uint32_t kSolverWorld = 0x18;
// physics world
constexpr uint32_t kPhysicsBodyEnd = 0x270;
constexpr uint32_t kPhysicsBodies = 0x29C;
constexpr uint32_t kPhysicsGravity = 0x360;
constexpr uint32_t kPhysicsGravityStep = 0x370;  // gravity a step squared
constexpr uint32_t kPhysicsStep = 0x380;
constexpr uint32_t kPhysicsRate = 0x384;
constexpr uint32_t kPhysicsRestLimit = 0x390;
// body
constexpr uint32_t kBodyNext = 0x2C;
constexpr uint32_t kBodyImpulse = 0x90;

// bodies stepped by the old step move by the new one
static void ScaleBodies(uint32_t world, float by) {
    static const uint32_t kMove[] = {0x20, 0x24, 0x28, 0x30, 0x34, 0x38, 0xA0, 0xA4, 0xA8};
    uint32_t body = R32(world + kPhysicsBodies);
    for (int left = 4096; body && body != world + kPhysicsBodyEnd && left; left--, body = R32(body + kBodyNext)) {
        for (uint32_t at : kMove) G<float>(body + at) *= by;
        // gravity a step squared, an impulse on top of it a step
        for (int i = 0; i < 12; i += 4) {
            float g = G<float>(world + kPhysicsGravityStep + i);
            float& impulse = G<float>(body + kBodyImpulse + i);
            impulse = (impulse - g) * by + g * by * by;
        }
        G<float>(body + 0x9C) *= by * by;
    }
}

// realistic ragdoll & physics preset (0 off, 1 realistic, 2 cinematic): scales only verified physics/ragdoll hooks
static uint32_t PhysicsMode() { return std::min(game::Opt().realistic_physics, 2u); }
static float Pick(float off, float realistic, float cinematic) {
    uint32_t m = PhysicsMode();
    return m == 1 ? realistic : m == 2 ? cinematic : off;
}

// The physics world steps once a frame by the frame time of the level's start and bodies hold their move a step:
// both follow the real frame time, before the characters write theirs
static bool g_rest_tick;
void PhysicsTime(X86Context&, uint8_t*) {
    uint32_t physics = R32(kPhysics);
    uint32_t solver = physics ? R32(physics) : 0;
    uint32_t world = solver ? R32(solver + kSolverWorld) : 0;
    float dt = FrameTime();
    float share = FrameShare();
    if (!world || !(dt > 0)) return;
    // keep the level's original gravity vector so toggling realistic_physics restores it cleanly
    static uint32_t g_grav_world = 0;
    static float g_base_gravity[4] = {};
    static float g_written_gravity[4] = {};
    if (world != g_grav_world) {
        g_grav_world = world;
        for (int i = 0; i < 4; i++) {
            float v = G<float>(world + kPhysicsGravity + i * 4);
            g_base_gravity[i] = g_written_gravity[i] = std::isfinite(v) ? v : 0.0f;
        }
    } else {
        for (int i = 0; i < 4; i++) {
            float v = G<float>(world + kPhysicsGravity + i * 4);
            if (std::isfinite(v) && v != g_written_gravity[i]) g_base_gravity[i] = v;
        }
    }
    float gscale = Pick(1.0f, 1.18f, 0.78f);
    for (int i = 0; i < 4; i++) {
        float g = g_base_gravity[i] * gscale;
        g_written_gravity[i] = g;
        G<float>(world + kPhysicsGravity + i * 4) = g;
    }
    float& step = G<float>(world + kPhysicsStep);
    if (step > 0 && step != dt) ScaleBodies(world, dt / step);
    step = dt;
    G<float>(world + kPhysicsRate) = 1 / dt;
    for (int i = 0; i < 16; i += 4) {
        G<float>(world + kPhysicsGravityStep + i) = G<float>(world + kPhysicsGravity + i) * dt * dt;
    }
    // a body rests once its move a step stays under a limit for a count of steps: the limit shrinks with the
    // step, the count runs at the game's frame rate
    static float limit;
    static float written;
    static float ticks;
    float& now = G<float>(world + kPhysicsRestLimit);
    if (now != written) limit = now;
    // VISUAL EFFECTS' FULL PHYSICS off: a body slower than three times the limit rests, the solver idle sooner;
    // realistic_physics lowers the rest threshold so bodies and debris settle naturally
    float sleep = (effects::Prune(effects::kFastPhysicsSleep) ? 3.0f : 1.0f) * Pick(1.0f, 0.55f, 0.35f);
    now = written = limit * share * share * sleep;
    ticks += share;
    g_rest_tick = ticks >= 1;
    if (g_rest_tick) ticks -= 1;
}
bool BodyRestTick(X86Context&, uint8_t*) { return g_rest_tick; }

// a body's damping is a factor a step, its top speed a move a step
void BodyDamping(X86Context& ctx, uint8_t*) {
    float drag = Pick(1.0f, 0.72f, 0.45f);
    for (int i = 0; i < 2; i++) {
        if (float& keep = ctx.xmm[i].f[0]; keep > 0 && std::isfinite(keep))
            keep = std::clamp(std::pow(keep, FrameShare() * drag), 0.0f, 0.999f);
    }
}
void BodyTopSpeed(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] *= FrameShare() * Pick(1.0f, 1.45f, 2.35f);
}

// a joint lets its bodies turn apart by at most a set angle a step
void JointTurnCap(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] *= FrameShare() * Pick(1.0f, 1.25f, 1.65f);
}
void JointTurnCapNext(X86Context& ctx, uint8_t*) {
    ctx.xmm[6].f[0] *= FrameShare() * Pick(1.0f, 1.25f, 1.65f);
}

// contacts are searched this far ahead at least: twice the fall of a step at the game's frame rate
void ContactReach(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] = (1 / G<float>(kGameFrameTime)) * Pick(1.0f, 1.25f, 1.60f);
}

// a ragdoll brakes for a wall within 8 frames of its speed: frames of the game's frame rate
void RagdollLookAhead(X86Context& ctx, uint8_t*) {
    if (float share = FrameShare(); share > 0) ctx.xmm[0].f[0] = (ctx.xmm[0].f[0] / share) * Pick(1.0f, 0.65f, 0.35f);
}

// A joint's error, its anchors apart or a turn past its limit or lock, is put right within one step and that push
// stays on as speed: put right within a frame of the game's frame rate instead.
// xmm1 the gap of the anchors after the step, xmm2 the part of it the bodies' own motion makes
void JointAnchorGap(X86Context& ctx, uint8_t*) {
    float share = std::min(FrameShare() * Pick(1.0f, 1.25f, 1.40f), 1.0f);
    for (int i = 0; i < 4; i++) {
        float motion = ctx.xmm[2].f[i];
        ctx.xmm[1].f[i] = motion + (ctx.xmm[1].f[i] - motion) * share;
    }
}

// the turn a step may make on each of three axes, from [esp+0x60] to [esp+0x80]: a lock, or a limit already
// passed, asks for a turn back
constexpr uint32_t kJointTurnLow = 0x60;
constexpr uint32_t kJointTurnHigh = 0x80;
void JointTurnBack(X86Context& ctx, uint8_t*) {
    float share = std::min(FrameShare() * Pick(1.0f, 1.20f, 1.35f), 1.0f);
    for (uint32_t axis = 0; axis < 12; axis += 4) {
        float& low = G<float>(ctx.esp + kJointTurnLow + axis);
        float& high = G<float>(ctx.esp + kJointTurnHigh + axis);
        bool locked = low == high;
        if (locked || high < 0) high *= share;
        if (locked || low > 0) low *= share;
    }
}

constexpr uint32_t kShardAngle = 0xF4;

// Glass shards (0x1690D0, 0x110 bytes each) move, turn and count down once a frame of the game's frame rate
static bool g_shard_tick;
X86_EXTERN_FUNC(__imp__sub_001690D0);
X86_FUNC(sub_001690D0) {
    static float ticks;
    ticks += FrameShare();
    g_shard_tick = ticks >= 1;
    if (g_shard_tick) ticks -= 1;
    __imp__sub_001690D0(ctx, base);
}
bool ShardTick(X86Context&, uint8_t*) { return g_shard_tick; }

// The sound manager counts its glass shard sound slots (0x2AB27C) and four timers down once a call, made for 30 calls
// a second: they count once a game frame, or shard sounds pile up at high frame rates
bool SoundCountdownTick(X86Context&, uint8_t*) {
    static float ticks;
    ticks += FrameShare();
    if (ticks < 1) return false;
    ticks -= 1;
    return true;
}

// xmm1 the gain of a shard's turn a frame
void ShardSpinGain(X86Context& ctx, uint8_t*) {
    ctx.xmm[1].f[0] *= FrameShare() * Pick(1.0f, 1.35f, 2.0f);
}

// xmm1 the new turn a frame: the angle takes a share of it
void ShardTurn(X86Context& ctx, uint8_t*) {
    ctx.xmm[0].f[0] = G<float>(ctx.ebx + kShardAngle) + ctx.xmm[1].f[0] * FrameShare() * Pick(1.0f, 1.35f, 2.0f);
}

// xmm0 the gain of a shard's move a frame, then the new move
void ShardStep(X86Context& ctx, uint8_t*) {
    float share = FrameShare() * Pick(1.0f, 1.20f, 1.65f);
    for (int i = 0; i < 4; i++) ctx.xmm[0].f[i] *= share;
}

// LOD and draw distances reach this many times farther: each compare sees a distance that much shorter or a
// limit that much longer. Characters, props, pickups, ground cover, particles and bullet holes
static float Reach() { return float(std::clamp(game::Opt().draw_distance, 1u, 8u)); }
// VISUAL EFFECTS' FULL DETAIL LOD off: far props and bullet-hole decals cut under the game's reach. Characters keep
// Reach(), so an enemy is never culled early
static float LodReach(float lod) { return effects::Prune(effects::kAggressiveLod) ? lod : Reach(); }
void DistanceShorter(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] /= Reach(); }
void DistanceShorterSquared(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] /= LodReach(0.6f) * LodReach(0.6f); }
void LimitLonger(X86Context& ctx, uint8_t*) { ctx.xmm[0].f[0] *= Reach(); }
void CharacterDetail(X86Context& ctx, uint8_t*) { ctx.xmm[1].f[0] /= Reach(); }
void PropLimit(X86Context& ctx, uint8_t*) { ctx.xmm[2].f[0] *= LodReach(0.55f) * LodReach(0.55f); }
constexpr uint32_t kParticleFarCut = 0xC4;
constexpr uint32_t kCameraFarCut = 0x88;

// edi a particle type, xmm1 the view's scale, xmm2 its far cut under the camera's (edx): the fade before
// it starts as much farther as the cut got
void ParticleFade(X86Context& ctx, uint8_t*) {
    float cut = std::min(G<float>(ctx.edi + kParticleFarCut) * ctx.xmm[1].f[0], G<float>(ctx.edx + kCameraFarCut));
    if (Reach() > 1 && cut > 0) ctx.xmm[3].f[0] *= ctx.xmm[2].f[0] / cut;
}

// ground cover and its patches
constexpr uint32_t kCoverPatches = 0x28;
constexpr uint32_t kPatchCount = 63;
constexpr uint32_t kPatchSize = 16;
constexpr uint32_t kPatchDistance = 4;

// ebx the ground cover, 63 patches a frame: full, a nearer patch replaces the farthest
void GroundCoverFull(X86Context& ctx, uint8_t*) {
    // VISUAL EFFECTS' GRASS AND BUSHES: the list always full (the cmp eax, 63 after), no patch goes in
    if (effects::Prune(effects::kGroundCover)) {
        ctx.eax = kPatchCount;
        return;
    }
    if (ctx.eax < kPatchCount || game::Opt().draw_distance <= 1) return;
    uint32_t list = ctx.ebx + kCoverPatches;
    uint32_t last = list;
    for (uint32_t at = list + kPatchSize; at < list + kPatchCount * kPatchSize; at += kPatchSize)
        if (G<float>(at + kPatchDistance) > G<float>(last + kPatchDistance)) last = at;
    if (!(ctx.xmm[2].f[0] < G<float>(last + kPatchDistance))) return;
    W32(last, R32(ctx.ebp + 8));
    G<float>(last + kPatchDistance) = ctx.xmm[2].f[0];
    G<float>(last + 8) = ctx.xmm[1].f[0];
    G<uint8_t>(last + 0xC) = uint8_t(ctx.ecx);
    G<uint8_t>(last + 0xD) = ctx.edx == 2;
}

// draw lists 0, 2 and 3 hold every mesh in reach: a full list drops the rest
void DrawListRoom(X86Context&, uint8_t*) {
    static const uint32_t caps[] = {4096, 0, 2048, 512};
    static uint32_t room[4];
    uint32_t list = R32(kDisplay) + kDisplayDrawLists;
    for (int i = 0; i < 4; i++, list += kDrawListSize) {
        if (!caps[i]) continue;
        if (!room[i]) room[i] = mem::AllocSystem(caps[i] * 28);
        W32(list + kDrawListRoom, room[i]);
        if (R32(list + 4)) W32(list + 4, room[i] + caps[i] * 20);
        W32(list + kDrawListCap, caps[i]);
    }
}

// reload animations start the screen blur
bool ReloadBlur(X86Context&, uint8_t*) {
    return game::Opt().reload_blur && !effects::Prune(effects::kScreenBlur);
}

// the blur holds for the animation's frames times the last frame's time: frames of the game's frame rate instead
constexpr uint32_t kAnimationFrames = 0x1C;
void ReloadBlurHold(X86Context& ctx, uint8_t*) {
    float frames = G<float>(ctx.ecx + kAnimationFrames);
    ctx.xmm[0].f[0] = frames * G<float>(kGameFrameTime);
}

// A or Start on any pad, or the left mouse button, on the press
static bool SkipPressed() {
    static bool held = true;
    bool down = input::LeftButton();
    for (int port = 0; port < 4; port++) {
        input::Pad pad = input::Poll(port);
        down |= pad.analog[0] || (pad.buttons & 0x10);
    }
    bool pressed = down && !held;
    held = down;
    return pressed;
}

// film player: +0 the movie
constexpr uint32_t kFilmName = 0x84;
constexpr uint32_t kFilmFlags = 0x198;
constexpr uint32_t kFilmState = 0x1A8;
constexpr uint32_t kFilmStop = 0x1B9;
constexpr uint32_t kFilmPlaying = 0x1C;  // the last state
// movie
constexpr uint32_t kMovieFrameLength = 0x54;
constexpr uint32_t kMovieClockStep = 0x5C;

// The film player, one for every film: a film ends on a press unless the film table marks it as menu background,
// the logos (LO_) and the film after pressing start (02_) as they begin when intros are skipped
void SkipVideo(X86Context&, uint8_t*) {
    bool pressed = SkipPressed();
    uint32_t game_object = R32(kGame);
    uint32_t player = game_object + kFrontEnd + kFilmPlayer;
    uint32_t film = R32(game_object + kCurrentFilm);
    uint32_t state = R32(player + kFilmState);
    bool background = film < kFilms && G<uint8_t>(kFilmTable + film * kFilmEntry + kFilmBehindMenu);
    if (pressed) LOGI("film %u: press in state %X, flags %X", film, state, R32(player + kFilmFlags));
    // a film keeps the frame time of its start: its frame length, and its clock's step
    if (uint32_t movie = R32(player); movie && state >= 4 && state <= kFilmPlaying) {
        G<float>(movie + kMovieFrameLength) = G<float>(kGameFrameTime);
        G<float>(movie + kMovieClockStep) = G<float>(game_object + kGameClockStep);
    }
    if (background || state < 2 || state > kFilmPlaying) return;
    std::string name = ReadCString(player + kFilmName, 8);
    bool intro = name.rfind("LO_", 0) == 0 || name.rfind("02_", 0) == 0;
    if (pressed || (game::Opt().skip_intros && intro)) G<uint8_t>(player + kFilmStop) = 1;
}
