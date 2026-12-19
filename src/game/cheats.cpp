// The cheats page's god mode, one-hit kill, infinite grenades, speed boost, explosive bullets and grenade spam.
// The rest live where the game already has a hook: infinite ammo, rapid fire, explosive auto fire and no recoil with
// the weapon's, game speed with the frame time
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

#include "common/options.h"
#include "game/layout.h"
#include "game/weapons.h"
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;
using namespace layout;

namespace game {
bool IsEnemy(uint32_t who);  // esp.cpp
void EnemyHit(uint32_t victim, uint32_t attacker, float health_before, bool enemy);  // esp.cpp: ENEMY HEALTH BAR
float RayHitAlong(X86Context& ctx, uint32_t world, const float* eye, const float* to);  // esp.cpp
std::vector<uint32_t> EnemiesNear(const float center[3], float radius, uint32_t exclude);  // esp.cpp
bool AltFireRecent();  // hooks.cpp: M203 under-barrel fire was active recently
void OnPlayerBulletShot(X86Context& ctx, uint32_t world, uint32_t me);  // called from hooks.cpp on bullet fire
}  // namespace game

X86_EXTERN_FUNC(__imp__sub_001E8830);

namespace {

using Clock = std::chrono::steady_clock;

// character: the player is the one in the world container, its kind 2
constexpr uint32_t kCharPosition = 0xA0;   // float[3], feet, Y up
constexpr uint32_t kCharKind = 0xC4;
constexpr uint32_t kPlayerForward = 0xF0;  // float[3], aim forward unit vector
constexpr uint32_t kPlayerEye = 0x100;     // float[3], eye world position
constexpr uint32_t kCharGrenades = 0x286;  // uint16
constexpr uint32_t kPlayerWeapon = 0x29C;  // player's currently held weapon
constexpr uint32_t kCharHealth = 0x2F0;    // float, the difficulty's full at most
constexpr uint32_t kCharDying = 0x384;     // not 0 once it is killed
// byte the scripts set: the player's damage calls (its class's 0x1ED990, 0x1ED700, 0x1ED2B0, 0x1ED5D0, and
// 0x1ED1E0) take nothing while it is
constexpr uint32_t kCharInvulnerable = 0x8F2;
constexpr uint32_t kPlayerKind = 2;

constexpr uint32_t kDifficulty = 0x2014C;  // in the game object, 0 easy to 3 black ops
// full health, as 0x13F10 scales 1.0: easy and normal, then hard and black ops
constexpr float kFullHealth[] = {1200.0f, 750.0f};

uint32_t Player() { return R32(kWorld) ? R32(kWorld) + kWorldPlayer : 0; }

bool HoldingM203(uint32_t me) {
    uint32_t weapon = me ? R32(me + kPlayerWeapon) : 0;
    return weapon && weapons::IsM203Weapon(weapon);
}

bool HoldingPistol(uint32_t me) {
    uint32_t weapon = me ? R32(me + kPlayerWeapon) : 0;
    return weapon && weapons::IsPistolWeapon(weapon);
}

// Verified SpawnExplosion (0x001E0970, ret 0x24):
//   eax = type id (1=prop/barrel, 2=RPG, 3=GRL, 0xD=vehicle/heavy)
//   edx = owner / attacker char ptr
//   xmm2.f[0] = blast radius (float metres)
//   stack (9 DWORDs): world, pos[4]* (16-aligned), dir[4]* (16-aligned),
//                     damage (float bits), fx_lo, fx_hi, ignore_obj, do_damage, flag_b
constexpr uint32_t kSpawnExplosion = 0x001E0970;
constexpr uint32_t kDefaultBlastDir = 0x002AF550;  // game's constant up/identity vector ptr (0x2066C0)

// Verified base-40 explosion VFX hashes from default.xbe callers
constexpr uint32_t kFxGrdLo = 0x5E980000u, kFxGrdHi = 0x6855DD90u;  // EX_G_GRD (0x1E15E3, 0x1E3724)
constexpr uint32_t kFxRpgLo = 0xD0643000u, kFxRpgHi = 0x6855DD9Au;  // EX_G_RPG (0x1E3575, 0x2066B1)
constexpr uint32_t kFxAltLo = 0x39AD6000u, kFxAltHi = 0x6856391Bu;  // alternate heavy RPG/GRL (0x1E3569, 0x1E3718)
constexpr uint32_t kFxWinLo = 0x6B702000u, kFxWinHi = 0x6855DD9Fu;  // EX_G_WIN glass shatter blast (0x169520)

struct BlastSub {
    uint32_t type;
    float radius_scale;
    float damage;
    uint32_t fx_lo;
    uint32_t fx_hi;
    float ox, oy, oz;  // local offset in metres
};

// 7 selectable explosion presets matching menu order:
// Normal, RPG, Fuel, Fuel Tank, Truck (Tivliz), Oil Barrel, Car
struct BlastPreset {
    uint32_t count;
    BlastSub subs[4];
};
constexpr BlastPreset kBlastPresets[] = {
    // 0: NORMAL (grenade blast)
    {1, {{3, 1.00f, 180.0f, kFxGrdLo, kFxGrdHi, 0.0f, 0.0f, 0.0f}}},
    // 1: RPG (authentic RPG rocket blast)
    {1, {{2, 1.35f, 442.0f, kFxRpgLo, kFxRpgHi, 0.0f, 0.0f, 0.0f}}},
    // 2: FUEL (heavy fiery blast + secondary flare)
    {2, {{1, 1.50f, 320.0f, kFxAltLo, kFxAltHi, 0.0f, 0.0f, 0.0f},
         {3, 1.05f, 160.0f, kFxGrdLo, kFxGrdHi, 0.0f, 0.9f, 0.0f}}},
    // 3: FUEL TANK (massive tank eruption + flanking RPG blasts)
    {3, {{0xD, 1.80f, 520.0f, kFxAltLo, kFxAltHi, 0.0f, 0.2f, 0.0f},
         {2, 1.25f, 260.0f, kFxRpgLo, kFxRpgHi, 1.6f, 0.4f, 0.9f},
         {2, 1.25f, 260.0f, kFxRpgLo, kFxRpgHi, -1.5f, 0.4f, -1.0f}}},
    // 4: TRUCK (TIVLIZ) (chain detonation modeled on Tivliz Asylum truck blast)
    {4, {{0xD, 2.10f, 650.0f, kFxAltLo, kFxAltHi, 0.0f, 0.3f, 0.0f},
         {2, 1.45f, 360.0f, kFxRpgLo, kFxRpgHi, 2.2f, 0.5f, 0.6f},
         {2, 1.45f, 360.0f, kFxRpgLo, kFxRpgHi, -2.0f, 0.5f, -0.8f},
         {3, 1.20f, 220.0f, kFxGrdLo, kFxGrdHi, 0.0f, 1.8f, 0.0f}}},
    // 5: OIL BARREL (punchy barrel explosion)
    {2, {{1, 1.40f, 300.0f, kFxRpgLo, kFxRpgHi, 0.0f, 0.2f, 0.0f},
         {3, 1.10f, 180.0f, kFxGrdLo, kFxGrdHi, 0.4f, 0.7f, -0.4f}}},
    // 6: CAR (car blast + shattering window shockwave)
    {2, {{0xD, 1.65f, 420.0f, kFxRpgLo, kFxRpgHi, 0.0f, 0.2f, 0.0f},
         {1, 1.20f, 150.0f, kFxWinLo, kFxWinHi, 0.0f, 1.0f, 0.0f}}},
};
constexpr uint32_t kBlastPresetCount = uint32_t(sizeof(kBlastPresets) / sizeof(kBlastPresets[0]));

float FullHealth() { return kFullHealth[R32(R32(kGame) + kDifficulty) >= 2]; }

// One-hit kill: a hit of the player's on another character starts from a sliver of health, any damage kills.
// A hit that took nothing gives the health back
constexpr float kSliver = 0.001f;

struct Doomed {
    uint32_t who = 0;
    float health = 0;
};

Doomed Doom(uint32_t victim, uint32_t attacker) {
    uint32_t me = Player();
    if (!game::Opt().one_hit_kill || !me || attacker != me || victim == me || R32(victim + kCharDying)) return {};
    float& health = G<float>(victim + kCharHealth);
    if (!(health > kSliver)) return {};
    Doomed kept{victim, health};
    health = kSliver;
    return kept;
}

void Spare(const Doomed& kept) {
    if (!kept.who || R32(kept.who + kCharDying)) return;
    float& health = G<float>(kept.who + kCharHealth);
    if (health > 0) health = kept.health - (kSliver - health);
}

bool g_invulnerable;         // the flag is ours, cleared when god mode goes off
bool g_in_splash;            // re-entrancy guard for explosive bullet / airstrike splash hits
bool g_spawning_explosion;   // re-entrancy guard around CallGuest(kSpawnExplosion)
Clock::time_point g_last_bullet_blast{};

struct AirstrikeBomb {
    Clock::time_point at;
    uint32_t world;
    uint32_t preset;
    float pos[3];
};
std::vector<AirstrikeBomb> g_airstrike_queue;
constexpr size_t kMaxAirstrikeQueue = 28;

void SpawnRealExplosion(X86Context& ctx, uint32_t world, uint32_t owner, const float pos[3],
                        uint32_t type, float radius, float damage, uint32_t fx_lo, uint32_t fx_hi,
                        uint32_t flag_b = 0) {
    if (!world || g_spawning_explosion) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    static const uint32_t exp_buf = mem::AllocSystem(0x4000, 16);
    if (!exp_buf) return;
    uint32_t pos_va = exp_buf + 0x10;  // 16-byte aligned for movaps xmm1, [esi]
    float aligned[4] = {pos[0], pos[1], pos[2], 1.0f};
    std::memcpy(HostPtr(pos_va), aligned, 16);
    uint32_t dmg_bits = 0;
    std::memcpy(&dmg_bits, &damage, 4);
    X86Context call = ctx;
    call.esp = exp_buf + 0x3E00;  // 16-byte aligned stack isolated from caller frame
    call.eax = type;
    call.edx = owner;
    call.xmm[2].f[0] = std::max(1.0f, radius);
    g_spawning_explosion = true;
    CallGuest(call, kSpawnExplosion,
              {world, pos_va, kDefaultBlastDir, dmg_bits, fx_lo, fx_hi, 0, 1, flag_b});
    g_spawning_explosion = false;
}

void SpawnPresetExplosion(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3],
                          uint32_t preset_idx) {
    if (!world || g_spawning_explosion) return;
    bool destruct = game::Opt().realistic_destruction;
    float base_radius = float(std::clamp(game::Opt().explosive_radius, 2u, 12u)) * (destruct ? 1.45f : 1.0f);
    float dmg_scale = destruct ? 2.0f : 1.0f;
    uint32_t flag_b = destruct ? 1u : 0u;
    const BlastPreset& p = kBlastPresets[std::min(preset_idx, kBlastPresetCount - 1)];
    for (uint32_t i = 0; i < p.count; i++) {
        const BlastSub& s = p.subs[i];
        float at[3] = {center[0] + s.ox, center[1] + s.oy, center[2] + s.oz};
        SpawnRealExplosion(ctx, world, owner, at, s.type, base_radius * s.radius_scale,
                           s.damage * dmg_scale, s.fx_lo, s.fx_hi, flag_b);
    }
    if (destruct) {
        // extra glass/structural shockwave so nearby destructible walls & windows shatter realistically
        float up[3] = {center[0], center[1] + 1.3f, center[2]};
        SpawnRealExplosion(ctx, world, owner, up, 1, base_radius * 1.6f, 240.0f, kFxWinLo, kFxWinHi, 1);
    }
}

void QueueAirstrike(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3]) {
    if (!world) return;
    static const float kOffsets[7][2] = {
        {0.0f, 0.0f},   {3.2f, 1.4f},  {-3.0f, 2.0f}, {1.8f, -3.5f},
        {-2.6f, -2.8f}, {0.5f, 4.2f},  {0.0f, -0.6f},
    };
    // cycle through all explosion types (Normal, RPG, Fuel, Fuel Tank, Truck, Oil Barrel, Car)
    static const uint32_t kMix[7] = {0, 1, 5, 2, 6, 3, 4};
    auto now = Clock::now();
    // detonate the first impact right away for instant feedback
    float first_pos[3] = {center[0], center[1], center[2]};
    SpawnPresetExplosion(ctx, world, owner, first_pos, kMix[0]);
    for (int i = 1; i < 7; i++) {
        if (g_airstrike_queue.size() >= kMaxAirstrikeQueue) break;
        AirstrikeBomb b;
        b.at = now + std::chrono::milliseconds(i * 120);
        b.world = world;
        b.preset = kMix[i];
        b.pos[0] = center[0] + kOffsets[i][0];
        b.pos[1] = center[1] + (i == 6 ? 1.2f : 0.1f);
        b.pos[2] = center[2] + kOffsets[i][1];
        g_airstrike_queue.push_back(b);
    }
}

void TickAirstrike(X86Context& ctx, uint32_t world, uint32_t me) {
    if (g_airstrike_queue.empty()) return;
    auto now = Clock::now();
    for (size_t i = 0; i < g_airstrike_queue.size();) {
        if (g_airstrike_queue[i].world != world) {
            g_airstrike_queue.erase(g_airstrike_queue.begin() + long(i));
            continue;
        }
        if (now >= g_airstrike_queue[i].at) {
            AirstrikeBomb b = g_airstrike_queue[i];
            g_airstrike_queue.erase(g_airstrike_queue.begin() + long(i));
            SpawnPresetExplosion(ctx, world, me, b.pos, b.preset);
            continue;
        }
        i++;
    }
}

// Grenade throw replay & spam state: learned on the first real throw in each level (no hardcoded event hash)
std::atomic<bool> g_grenade_held{false};
bool g_grenade_ready = false;
bool g_replaying_grenade = false;
uint32_t g_grenade_world = 0;
uint32_t g_grenade_ret = 0;
uint32_t g_grenade_hash_lo = 0;
uint32_t g_grenade_hash_hi = 0;
X86Context g_grenade_ctx{};
Clock::time_point g_grenade_last{};
constexpr auto kGrenadeInterval = std::chrono::milliseconds(120);

void ReplayGrenades(uint8_t* base, uint32_t me, uint32_t count) {
    if (!g_grenade_ready || !me || !count || g_replaying_grenade) return;
    static const uint32_t buf = mem::AllocSystem(0x4000, 16);
    if (!buf) return;
    uint32_t sp = buf + 0x3E00;
    uint32_t me_slot = buf + 0x3F00;
    g_replaying_grenade = true;
    for (uint32_t i = 0; i < count; i++) {
        // temporary floor so the game's internal throw handler executes; caller restores exact finite/infinite count
        if (G<uint16_t>(me + kCharGrenades) < 2) G<uint16_t>(me + kCharGrenades) = 2;
        W32(me_slot, me);
        W32(sp + 0x0, g_grenade_ret);
        W32(sp + 0x4, g_grenade_hash_lo);
        W32(sp + 0x8, g_grenade_hash_hi);
        W32(sp + 0xC, me_slot);
        X86Context replay = g_grenade_ctx;
        replay.esp = sp;
        __imp__sub_001E8830(replay, base);
    }
    g_replaying_grenade = false;
}

// Horizontal speed boost applied to the player's net displacement between player updates, clamped against walls
void BoostSpeed(X86Context& ctx, uint32_t world, uint32_t me) {
    static uint32_t s_world = 0, s_me = 0;
    static float s_prev[3] = {};
    float* pos = &G<float>(me + kCharPosition);
    bool valid = world && world == s_world && me == s_me && !R32(me + kCharDying);
    uint32_t speed = std::clamp(game::Opt().speed_boost, 100u, 400u);
    if (valid && speed > 100 && std::isfinite(pos[0]) && std::isfinite(pos[1]) && std::isfinite(pos[2])) {
        float dx = pos[0] - s_prev[0];
        float dz = pos[2] - s_prev[2];
        float dist = std::sqrt(dx * dx + dz * dz);
        // ignore tiny jitter and teleports/respawns
        if (dist > 0.0001f && dist < 2.0f) {
            float mult = float(speed) / 100.0f;
            float ex = dx * (mult - 1.0f);
            float ez = dz * (mult - 1.0f);
            float extra = std::sqrt(ex * ex + ez * ez);
            if (extra > 0.0001f && std::isfinite(extra)) {
                constexpr float kPad = 0.35f;
                float dir_x = ex / extra, dir_z = ez / extra;
                float from[3] = {pos[0], pos[1] + 1.0f, pos[2]};
                float end[3] = {from[0] + ex + dir_x * kPad, from[1], from[2] + ez + dir_z * kPad};
                float along = game::RayHitAlong(ctx, world, from, end);
                float allowed = std::clamp(along * (extra + kPad) - kPad, 0.0f, extra);
                if (allowed > 0.0f) {
                    pos[0] += dir_x * allowed;
                    pos[2] += dir_z * allowed;
                }
            }
        }
    }
    s_world = world;
    s_me = me;
    s_prev[0] = pos[0];
    s_prev[1] = pos[1];
    s_prev[2] = pos[2];
}

}  // namespace

namespace game {
void SetGrenadeHeld(bool down) { g_grenade_held.store(down, std::memory_order_relaxed); }
bool GrenadeHeld() { return g_grenade_held.load(std::memory_order_relaxed); }

// Called from hooks.cpp when the player fires a normal bullet round: triggers real SpawnExplosion at wall,
// ground, building, prop, or enemy impact point along the aim ray
void OnPlayerBulletShot(X86Context& ctx, uint32_t world, uint32_t me) {
    if (!world || !me || g_spawning_explosion) return;
    bool do_airstrike = game::Opt().airstrike && HoldingPistol(me);
    bool do_exp = game::Opt().explosive_bullets;
    if (!do_airstrike && !do_exp) return;
    const float* eye = &G<float>(me + kPlayerEye);
    const float* fwd = &G<float>(me + kPlayerForward);
    float len = std::sqrt(fwd[0] * fwd[0] + fwd[1] * fwd[1] + fwd[2] * fwd[2]);
    if (!(len > 0.001f) || !std::isfinite(len)) return;
    float dx = fwd[0] / len, dy = fwd[1] / len, dz = fwd[2] / len;
    constexpr float kMaxRange = 140.0f;
    float end[3] = {eye[0] + dx * kMaxRange, eye[1] + dy * kMaxRange, eye[2] + dz * kMaxRange};
    float along = game::RayHitAlong(ctx, world, eye, end);
    if (along >= 0.999f) return;  // nothing solid within 140m (sky shot)
    float dist = std::max(0.5f, along * kMaxRange - 0.15f);
    float hit[3] = {eye[0] + dx * dist, eye[1] + dy * dist, eye[2] + dz * dist};
    g_last_bullet_blast = Clock::now();
    if (do_airstrike) QueueAirstrike(ctx, world, me, hit);
    else SpawnPresetExplosion(ctx, world, me, hit, game::Opt().explosive_type);
}
}  // namespace game

// The player's update, a frame (ecx the player, its class's own): god mode fills the health and holds the flag
// its damage calls test; speed boost amplifies horizontal movement; grenade no-cooldown repeats throws while held
// without making grenades infinite and without firing when M16A2+M203 shares LT
X86_EXTERN_FUNC(__imp__sub_001E5FA0);
X86_FUNC(sub_001E5FA0) {
    uint32_t me = ctx.ecx;
    uint32_t world = R32(kWorld);
    if (world != g_grenade_world) {
        g_grenade_ready = false;
        g_grenade_world = world;
        g_airstrike_queue.clear();
    }
    bool is_player = me && me == Player() && R32(me + kCharKind) == kPlayerKind;
    if (is_player) {
        if (game::Opt().god_mode && !R32(me + kCharDying)) {
            float& health = G<float>(me + kCharHealth);
            health = std::max(health, FullHealth());
            G<uint8_t>(me + kCharInvulnerable) = 1;
            g_invulnerable = true;
        } else if (g_invulnerable) {
            G<uint8_t>(me + kCharInvulnerable) = 0;
            g_invulnerable = false;
        }
    }
    __imp__sub_001E5FA0(ctx, base);
    if (!is_player) return;
    BoostSpeed(ctx, world, me);
    TickAirstrike(ctx, world, me);
    // do not spam hand grenades while M16A2+M203 uses LT for under-barrel launcher fire
    if (game::Opt().grenade_no_cooldown && g_grenade_held.load(std::memory_order_relaxed) && g_grenade_ready &&
        world == g_grenade_world && !R32(me + kCharDying) && !g_replaying_grenade &&
        !HoldingM203(me) && !game::AltFireRecent()) {
        auto now = Clock::now();
        if (now - g_grenade_last >= kGrenadeInterval) {
            bool keep = game::Opt().infinite_grenades;
            uint16_t kept = G<uint16_t>(me + kCharGrenades);
            if (keep || kept > 0) {
                g_grenade_last = now;
                uint32_t count = std::clamp(game::Opt().grenade_count, 1u, 10u);
                uint32_t throw_n = keep ? count : std::min<uint32_t>(count, kept);
                ReplayGrenades(base, me, throw_n);
                G<uint16_t>(me + kCharGrenades) = keep ? kept : uint16_t(kept - throw_n);
            }
        }
    }
}

// A soldier takes a bullet (ecx the victim, the sixth of seven arguments its attacker, ret 0x1C): the
// characters' class, the player's has its own
X86_EXTERN_FUNC(__imp__sub_001E74B0);
X86_FUNC(sub_001E74B0) {
    uint32_t victim = ctx.ecx, attacker = R32(ctx.esp + 0x18);
    uint32_t me = Player();
    bool was_dead = victim && R32(victim + kCharDying);
    float health_before = victim && !was_dead ? G<float>(victim + kCharHealth) : 0.0f;
    // its side before the bullet: a kill may hand its ai entity (and so its side) back
    bool enemy = victim && !was_dead && game::IsEnemy(victim);
    bool is_player_hit = !g_in_splash && !g_spawning_explosion && me && attacker == me && victim && victim != me;
    bool do_airstrike = is_player_hit && game::Opt().airstrike && HoldingPistol(me);
    bool do_splash = is_player_hit && (game::Opt().explosive_bullets || do_airstrike);
    float blast_pos[3] = {};
    if (do_splash) {
        std::memcpy(blast_pos, &G<float>(victim + kCharPosition), sizeof(blast_pos));
        blast_pos[1] += 1.0f;  // chest height so the explosion VFX clears the floor
    }
    Doomed doomed = Doom(victim, attacker);
    __imp__sub_001E74B0(ctx, base);
    Spare(doomed);
    if (!was_dead) game::EnemyHit(victim, attacker, health_before, enemy);
    if (!do_splash) return;
    // dedup against OnPlayerBulletShot firing on the same round within 60ms
    auto now = Clock::now();
    if (g_last_bullet_blast.time_since_epoch().count() != 0 &&
        now - g_last_bullet_blast < std::chrono::milliseconds(60))
        return;
    g_last_bullet_blast = now;
    uint32_t world = R32(kWorld);
    g_in_splash = true;
    if (do_airstrike) QueueAirstrike(ctx, world, me, blast_pos);
    else SpawnPresetExplosion(ctx, world, me, blast_pos, game::Opt().explosive_type);
    g_in_splash = false;
}

// A character's animation event (64-bit hash, then a pointer to the character): the throw takes a grenade
// (0x1E8934), the cheat puts the player's back only when infinite_grenades is ON, learns the throw event hash
// (never during M203 fire), and replays extra grenades up to the available count
X86_FUNC(sub_001E8830) {
    uint32_t who = R32(ctx.esp + 0xC);
    uint32_t me = who ? R32(who) : 0;
    bool is_player = me && me == Player();
    bool keep = game::Opt().infinite_grenades && is_player;
    uint16_t grenades_before = is_player ? G<uint16_t>(me + kCharGrenades) : 0;
    bool m203_active = is_player && (HoldingM203(me) || game::AltFireRecent());
    X86Context saved_ctx{};
    uint32_t ret = 0, hash_lo = 0, hash_hi = 0;
    if (is_player && !g_replaying_grenade && !m203_active) {
        saved_ctx = ctx;
        ret = R32(ctx.esp + 0x0);
        hash_lo = R32(ctx.esp + 0x4);
        hash_hi = R32(ctx.esp + 0x8);
    }
    __imp__sub_001E8830(ctx, base);
    if (!is_player || g_replaying_grenade) return;
    bool threw = !m203_active && G<uint16_t>(me + kCharGrenades) < grenades_before;
    if (threw) {
        g_grenade_world = R32(kWorld);
        g_grenade_ret = ret;
        g_grenade_hash_lo = hash_lo;
        g_grenade_hash_hi = hash_hi;
        g_grenade_ctx = saved_ctx;
        g_grenade_ready = true;
        g_grenade_last = Clock::now();
        uint16_t after_first = G<uint16_t>(me + kCharGrenades);
        uint32_t count = std::clamp(game::Opt().grenade_count, 1u, 10u);
        uint32_t extra = count > 1 ? (keep ? count - 1 : std::min<uint32_t>(count - 1, after_first)) : 0;
        if (extra > 0) ReplayGrenades(base, me, extra);
        if (!keep) G<uint16_t>(me + kCharGrenades) = uint16_t(after_first - extra);
    }
    if (keep && G<uint16_t>(me + kCharGrenades) < grenades_before) {
        G<uint16_t>(me + kCharGrenades) = grenades_before;
    }
}
