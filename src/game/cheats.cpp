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
#include "core/log.h"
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
void RequestSpawn();  // menu.cpp: queues one spawn in front of the player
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

bool HoldingGlock(uint32_t me) {
    uint32_t weapon = me ? R32(me + kPlayerWeapon) : 0;
    return weapon && weapons::IsGlockWeapon(weapon);
}

// Verified SpawnExplosion (0x001E0970, ret 0x24):
//   eax = type id (1=prop/barrel, 2=RPG, 3=GRL, 0xD=vehicle/heavy)
//   edx = owner / attacker char ptr
//   xmm2.f[0] = blast radius (float metres)
//   stack (9 DWORDs): world, pos[4]* (16-aligned), dir[4]* (16-aligned),
//                     damage (float bits), fx_lo, fx_hi, ignore_obj, do_damage, flag_b
constexpr uint32_t kSpawnExplosion = 0x001E0970;
constexpr uint32_t kDefaultBlastDir = 0x002AF550;  // game's constant up/identity vector ptr (0x2066C0)

// Verified FX manager / dictionary chain (0x001E0BFB & 0x00017FC0):
//   fx_mgr = R32(0x002D1990), holder = R32(fx_mgr + 0x82B00), dict = R32(holder + 0x08)
//   count = int32(dict + 0x08), entries = R32(dict + 0x0C), stride 16: {lo, hi, fx_ptr, _}
constexpr uint32_t kFxManager = 0x002D1990;
constexpr uint32_t kFxHolderOff = 0x82B00;
constexpr uint32_t kFxDictOff = 0x08;
constexpr uint32_t kFxCountOff = 0x08;
constexpr uint32_t kFxEntriesOff = 0x0C;
constexpr uint32_t kFxEntryStride = 16;

// Verified base-40 explosion VFX hashes from default.xbe callers
// NOTE: 0x6856391B39AD6000 is EX_WAT_GRD (water splash) and 0x6855DD9F6B702000 is EX_G_WIN (glass)
// - NEVER use either for fire explosions.
constexpr uint32_t kFxGrdLo = 0x5E980000u, kFxGrdHi = 0x6855DD90u;  // EX_G_GRD (0x1E15E3, 0x1E3724)
constexpr uint32_t kFxRpgLo = 0xD0643000u, kFxRpgHi = 0x6855DD9Au;  // EX_G_RPG (0x1E3575, 0x2066B1)

struct BlastSub {
    uint32_t type;
    float radius_scale;
    float damage;
    bool heavy_fx;  // true = prefer heavy/preset FX, false = prefer secondary/normal FX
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
    {1, {{3, 1.00f, 180.0f, false, 0.0f, 0.0f, 0.0f}}},
    // 1: RPG (authentic RPG rocket blast)
    {1, {{2, 1.35f, 442.0f, true, 0.0f, 0.0f, 0.0f}}},
    // 2: FUEL (fiery layered blast)
    {2, {{1, 1.50f, 340.0f, true, 0.0f, 0.0f, 0.0f},
         {3, 1.15f, 200.0f, false, 0.0f, 0.9f, 0.0f}}},
    // 3: FUEL TANK (massive tank eruption + flanking blasts)
    {3, {{2, 1.85f, 520.0f, true, 0.0f, 0.2f, 0.0f},
         {2, 1.35f, 280.0f, true, 1.8f, 0.4f, 1.0f},
         {3, 1.30f, 260.0f, false, -1.6f, 0.4f, -1.1f}}},
    // 4: TRUCK (TIVLIZ) (chain detonation modeled on Tivliz Asylum truck blast)
    {4, {{2, 2.15f, 650.0f, true, 0.0f, 0.3f, 0.0f},
         {2, 1.50f, 360.0f, true, 2.3f, 0.5f, 0.7f},
         {2, 1.50f, 360.0f, true, -2.1f, 0.5f, -0.9f},
         {3, 1.35f, 240.0f, false, 0.0f, 1.9f, 0.0f}}},
    // 5: OIL BARREL (punchy barrel explosion)
    {2, {{1, 1.40f, 320.0f, true, 0.0f, 0.2f, 0.0f},
         {3, 1.15f, 190.0f, false, 0.5f, 0.7f, -0.5f}}},
    // 6: CAR (vehicle blast)
    {2, {{2, 1.70f, 440.0f, true, 0.0f, 0.2f, 0.0f},
         {3, 1.30f, 240.0f, false, 0.0f, 1.1f, 0.0f}}},
};
constexpr uint32_t kBlastPresetCount = uint32_t(sizeof(kBlastPresets) / sizeof(kBlastPresets[0]));

struct FxEntry {
    uint32_t lo;
    uint32_t hi;
    char name[13];
};

bool IsSafeGuestPtr(uint32_t va) {
    return va >= 0x00010000u && va < 0x20000000u && (va & 3u) == 0;
}

void DecodeB40(uint32_t lo, uint32_t hi, char out[13]) {
    static constexpr char kAlpha[41] = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    uint64_t v = (uint64_t(hi) << 32) | uint64_t(lo);
    for (int i = 11; i >= 0; --i) {
        out[i] = kAlpha[v % 40u];
        v /= 40u;
    }
    int len = 12;
    while (len > 0 && out[len - 1] == ' ') --len;
    out[len] = '\0';
}

bool ContainsStr(const char* hay, const char* needle) {
    return std::strstr(hay, needle) != nullptr;
}

bool IsBadExplosionFx(const char* name) {
    // reject water splashes, glass shatters, blood, bullet impacts, decals, smoke/rain/vapour
    static constexpr const char* kReject[] = {
        "WAT", "WIN", "GLS", "BLO", "SPL", "IM_", "M90", "M91",
        "VAP", "RAI", "DUST", "MUZ", "CAS", "SHL", "BUL", "DIR",
        "SND", "DEC",
    };
    for (const char* bad : kReject) {
        if (ContainsStr(name, bad)) return true;
    }
    return false;
}

int ScoreFxForPreset(const char* name, uint32_t preset_idx) {
    int score = 0;
    if (std::strncmp(name, "EX_", 3) == 0) score += 2;
    else if (std::strncmp(name, "EXP", 3) == 0) score += 1;
    switch (preset_idx) {
        case 0:  // NORMAL
            if (ContainsStr(name, "G_GRD")) score += 40;
            if (ContainsStr(name, "GRD") || ContainsStr(name, "GRN") || ContainsStr(name, "FRAG")) score += 20;
            break;
        case 1:  // RPG
            if (ContainsStr(name, "G_RPG")) score += 40;
            if (ContainsStr(name, "RPG") || ContainsStr(name, "RCK") || ContainsStr(name, "ROC") ||
                ContainsStr(name, "MIS"))
                score += 20;
            break;
        case 2:  // FUEL
            if (ContainsStr(name, "FUEL")) score += 40;
            if (ContainsStr(name, "FLM") || ContainsStr(name, "FIRE") || ContainsStr(name, "PET") ||
                ContainsStr(name, "GAS") || ContainsStr(name, "OIL"))
                score += 25;
            break;
        case 3:  // FUEL TANK (prioritize Nazran Foundry horizontal fuel tank FX)
            if (ContainsStr(name, "TANK") || ContainsStr(name, "TNK")) score += 45;
            if (ContainsStr(name, "NAZ") || ContainsStr(name, "FND") || ContainsStr(name, "FOU") ||
                ContainsStr(name, "HOR") || ContainsStr(name, "CYL"))
                score += 40;
            if (ContainsStr(name, "FUEL") || ContainsStr(name, "SILO") || ContainsStr(name, "CIST")) score += 30;
            if (ContainsStr(name, "HUGE") || ContainsStr(name, "BIG") || ContainsStr(name, "LRG") ||
                ContainsStr(name, "MEGA"))
                score += 18;
            break;
        case 4:  // TRUCK (TIVLIZ)
            if (ContainsStr(name, "TRUCK") || ContainsStr(name, "TRK") || ContainsStr(name, "TIV")) score += 45;
            if (ContainsStr(name, "CRAN") || ContainsStr(name, "CRN") || ContainsStr(name, "BUILD") ||
                ContainsStr(name, "BLD") || ContainsStr(name, "VEH") || ContainsStr(name, "HVY"))
                score += 28;
            if (ContainsStr(name, "BIG") || ContainsStr(name, "HUGE") || ContainsStr(name, "LRG")) score += 15;
            break;
        case 5:  // OIL BARREL
            if (ContainsStr(name, "BAR") || ContainsStr(name, "BRL") || ContainsStr(name, "DRUM")) score += 45;
            if (ContainsStr(name, "OIL") || ContainsStr(name, "CAN") || ContainsStr(name, "PROP")) score += 25;
            break;
        case 6:  // CAR
            if (ContainsStr(name, "CAR")) score += 45;
            if (ContainsStr(name, "VEH") || ContainsStr(name, "AUTO") || ContainsStr(name, "VAN") ||
                ContainsStr(name, "JEEP"))
                score += 28;
            break;
        default:
            break;
    }
    return score;
}

uint32_t g_fx_world = 0;
FxEntry g_preset_fx[kBlastPresetCount]{};
bool g_preset_fx_ready = false;

void EnsureLevelFxCache(uint32_t world) {
    if (g_preset_fx_ready && g_fx_world == world) return;
    g_fx_world = world;
    g_preset_fx_ready = true;
    for (uint32_t i = 0; i < kBlastPresetCount; i++) {
        bool use_rpg = (i != 0);
        g_preset_fx[i].lo = use_rpg ? kFxRpgLo : kFxGrdLo;
        g_preset_fx[i].hi = use_rpg ? kFxRpgHi : kFxGrdHi;
        std::strcpy(g_preset_fx[i].name, use_rpg ? "EX_G_RPG" : "EX_G_GRD");
    }

    uint32_t mgr = R32(kFxManager);
    uint32_t holder = IsSafeGuestPtr(mgr) ? R32(mgr + kFxHolderOff) : 0;
    uint32_t dict = IsSafeGuestPtr(holder) ? R32(holder + kFxDictOff) : 0;
    if (!IsSafeGuestPtr(dict)) {
        LOGI("fxdict: unavailable mgr=0x%X holder=0x%X dict=0x%X", mgr, holder, dict);
        return;
    }
    int32_t count = G<int32_t>(dict + kFxCountOff);
    uint32_t entries = R32(dict + kFxEntriesOff);
    if (count <= 0 || count > 4096 || !IsSafeGuestPtr(entries)) {
        LOGI("fxdict: invalid dict=0x%X count=%d entries=0x%X", dict, count, entries);
        return;
    }

    std::vector<FxEntry> pool;
    pool.reserve(64);
    for (int32_t i = 0; i < count; i++) {
        uint32_t e = entries + uint32_t(i) * kFxEntryStride;
        uint32_t lo = R32(e);
        uint32_t hi = R32(e + 4);
        uint32_t fx_ptr = R32(e + 8);
        if (!fx_ptr || (!lo && !hi)) continue;
        char name[13];
        DecodeB40(lo, hi, name);
        if (std::strncmp(name, "EX_", 3) != 0 && std::strncmp(name, "EXP", 3) != 0) continue;
        if (IsBadExplosionFx(name)) {
            LOGI("fxdict: skip '%s' (0x%08X%08X)", name, hi, lo);
            continue;
        }
        FxEntry item{lo, hi, {}};
        std::memcpy(item.name, name, sizeof(name));
        pool.push_back(item);
        LOGI("fxdict: found '%s' (0x%08X%08X)", name, hi, lo);
    }

    if (pool.empty()) {
        LOGI("fxdict: no EX_*/EXP* entries in %d total, using EX_G_GRD/EX_G_RPG", count);
        return;
    }

    std::vector<bool> used(pool.size(), false);
    bool preset_matched[kBlastPresetCount] = {};
    // pass 1: strong keyword matches
    for (uint32_t p = 0; p < kBlastPresetCount; p++) {
        int best_idx = -1;
        int best_score = 10;
        for (size_t j = 0; j < pool.size(); j++) {
            if (used[j]) continue;
            int sc = ScoreFxForPreset(pool[j].name, p);
            if (sc > best_score) {
                best_score = sc;
                best_idx = int(j);
            }
        }
        if (best_idx >= 0) {
            g_preset_fx[p] = pool[size_t(best_idx)];
            used[size_t(best_idx)] = true;
            preset_matched[p] = true;
        }
    }
    // pass 2: assign distinct remaining loaded FX to unmatched presets
    for (uint32_t p = 0; p < kBlastPresetCount; p++) {
        if (preset_matched[p]) continue;
        int pick = -1;
        for (size_t j = 0; j < pool.size(); j++) {
            if (used[j]) continue;
            if (p != 0 && ContainsStr(pool[j].name, "G_GRD")) continue;
            pick = int(j);
            break;
        }
        if (pick < 0) {
            for (size_t j = 0; j < pool.size(); j++) {
                if (!used[j]) {
                    pick = int(j);
                    break;
                }
            }
        }
        if (pick >= 0) {
            g_preset_fx[p] = pool[size_t(pick)];
            used[size_t(pick)] = true;
            preset_matched[p] = true;
        }
    }
    for (uint32_t p = 0; p < kBlastPresetCount; p++) {
        LOGI("fxdict: preset[%u] -> '%s' (0x%08X%08X)", p, g_preset_fx[p].name, g_preset_fx[p].hi,
             g_preset_fx[p].lo);
    }
}

void ResolveLevelFx(uint32_t world, uint32_t preset_idx, bool heavy_fx, uint32_t& out_lo, uint32_t& out_hi) {
    EnsureLevelFxCache(world);
    uint32_t idx = std::min(preset_idx, kBlastPresetCount - 1);
    if (!heavy_fx && idx != 0) {
        // secondary puff uses a distinct base explosion if available
        out_lo = g_preset_fx[0].lo;
        out_hi = g_preset_fx[0].hi;
        return;
    }
    out_lo = g_preset_fx[idx].lo;
    out_hi = g_preset_fx[idx].hi;
}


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

uint32_t g_rng_state = 0x9E3779B9u;
float Rand01() {
    uint32_t x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x;
    return float(x & 0x00FFFFFFu) / float(0x01000000u);
}

constexpr float kTwoPi = 6.2831853f;

struct AirstrikeBomb {
    Clock::time_point at;
    uint32_t world;
    uint32_t preset;
    float pos[3];
    float radius_mult = 1.0f;
    bool force_heavy = false;
    bool snap_ground = false;
};
std::vector<AirstrikeBomb> g_airstrike_queue;
constexpr size_t kMaxAirstrikeQueue = 96;
Clock::time_point g_last_bomber{};
Clock::time_point g_last_icbm{};

struct ConstructionSpot {
    float pos[3];
    uint32_t hits;
    Clock::time_point last;
};
std::vector<ConstructionSpot> g_construction_spots;

void SpawnRealExplosion(X86Context& ctx, uint32_t world, uint32_t owner, const float pos[3],
                        uint32_t type, float radius, float damage, uint32_t fx_lo, uint32_t fx_hi,
                        uint32_t flag_b = 0) {
    if (!world || g_spawning_explosion) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    static const uint32_t exp_buf = mem::AllocSystem(0x4000, 16);
    if (!exp_buf) return;
    uint32_t pos_va = exp_buf + 0x10;  // 16-byte aligned for movaps xmm1, [esi]
    std::memset(HostPtr(exp_buf + 0x3C00), 0, 0x300);  // clear stack frame so exp_info padding is zero
    float aligned[4] = {pos[0], pos[1], pos[2], 1.0f};
    std::memcpy(HostPtr(pos_va), aligned, 16);
    uint32_t dmg_bits = 0;
    std::memcpy(&dmg_bits, &damage, 4);
    uint32_t call_owner = owner;
    if (owner) {
        if (game::Opt().god_mode) {
            // match 6/10 native callers (barrels/tanks/vehicles) so engine triggers full damage & physics
            call_owner = 0;
        } else {
            const float* ppos = &G<float>(owner + kCharPosition);
            float dx = pos[0] - ppos[0];
            float dy = pos[1] - (ppos[1] + 1.0f);
            float dz = pos[2] - ppos[2];
            if (dx * dx + dy * dy + dz * dz >= 6.25f) call_owner = 0;  // >= 2.5m safe distance
        }
    }
    X86Context call = ctx;
    call.esp = exp_buf + 0x3E00;  // 16-byte aligned stack isolated from caller frame
    call.eax = type;
    call.edx = call_owner;
    call.xmm[2].f[0] = std::max(1.0f, radius);
    g_spawning_explosion = true;
    CallGuest(call, kSpawnExplosion,
              {world, pos_va, kDefaultBlastDir, dmg_bits, fx_lo, fx_hi, 0, 1, flag_b});
    g_spawning_explosion = false;
}

void ApplyDirectBlastDamage(uint32_t owner, const float center[3], float radius, float max_damage) {
    if (!(radius > 0.1f) || !(max_damage > 0.0f)) return;
    auto near = game::EnemiesNear(center, radius, owner);
    bool instakill = game::Opt().one_hit_kill;
    for (uint32_t enemy : near) {
        if (!enemy || enemy == owner || R32(enemy + kCharDying)) continue;
        const float* at = &G<float>(enemy + kCharPosition);
        float dx = at[0] - center[0];
        float dy = (at[1] + 1.0f) - center[1];
        float dz = at[2] - center[2];
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        float falloff = std::clamp(1.0f - (dist / (radius * 1.15f)), 0.35f, 1.0f);
        float& hp = G<float>(enemy + kCharHealth);
        float before = hp;
        hp = instakill ? 0.0f : std::max(0.0f, hp - max_damage * falloff);
        game::EnemyHit(enemy, owner, before, game::IsEnemy(enemy));
    }
    if (!near.empty()) {
        LOGI("blast: damaged %zu enemies within %.1fm (max=%.0f)", near.size(), radius, max_damage);
    }
}

void SpawnPresetExplosion(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3],
                          uint32_t preset_idx, float radius_mult = 1.0f, bool force_heavy = false) {
    if (!world || g_spawning_explosion) return;
    bool destruct = game::Opt().realistic_destruction || force_heavy;
    float base_radius =
        float(std::clamp(game::Opt().explosive_radius, 2u, 12u)) * (destruct ? 1.45f : 1.0f) * radius_mult;
    float dmg_scale = destruct ? 2.0f : 1.0f;
    uint32_t flag_b = destruct ? 1u : 0u;
    const BlastPreset& p = kBlastPresets[std::min(preset_idx, kBlastPresetCount - 1)];
    float max_r = base_radius;
    float max_d = 0.0f;
    for (uint32_t i = 0; i < p.count; i++) {
        const BlastSub& s = p.subs[i];
        float at[3] = {center[0] + s.ox, center[1] + s.oy, center[2] + s.oz};
        float r = base_radius * s.radius_scale;
        float d = s.damage * dmg_scale;
        uint32_t fx_lo = 0, fx_hi = 0;
        ResolveLevelFx(world, preset_idx, s.heavy_fx, fx_lo, fx_hi);
        max_r = std::max(max_r, r);
        max_d = std::max(max_d, d);
        SpawnRealExplosion(ctx, world, owner, at, s.type, r, d, fx_lo, fx_hi, flag_b);
    }
    if (destruct) {
        // secondary heavy shockwave using the level's resolved FX (no glass/water FX)
        float up[3] = {center[0], center[1] + 1.3f, center[2]};
        uint32_t fx_lo = 0, fx_hi = 0;
        ResolveLevelFx(world, preset_idx, true, fx_lo, fx_hi);
        SpawnRealExplosion(ctx, world, owner, up, 2, base_radius * 1.6f, 360.0f, fx_lo, fx_hi, 1);
        max_r = std::max(max_r, base_radius * 1.6f);
    }
    // ensure real enemy blast damage even when SpawnExplosion's callback skips custom owners
    ApplyDirectBlastDamage(owner, center, max_r, max_d);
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

void QueueBomber(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3]) {
    if (!world) return;
    auto now = Clock::now();
    if (g_last_bomber.time_since_epoch().count() != 0 &&
        now - g_last_bomber < std::chrono::milliseconds(900))
        return;
    g_last_bomber = now;
    g_rng_state ^= uint32_t(now.time_since_epoch().count());
    static const uint32_t kWeighted[] = {2, 3, 4, 5, 6, 3, 4, 2, 1, 6, 5, 0};
    constexpr int kBombCount = 20;
    constexpr float kBomberRadius = 34.0f;
    // immediate center blast for instant feedback
    uint32_t first_preset = kWeighted[size_t(Rand01() * 12.0f) % 12];
    SpawnPresetExplosion(ctx, world, owner, center, first_preset, 1.35f, true);
    for (int i = 1; i < kBombCount; i++) {
        if (g_airstrike_queue.size() >= kMaxAirstrikeQueue) break;
        float angle = Rand01() * kTwoPi;
        float r = std::sqrt(Rand01()) * kBomberRadius;
        AirstrikeBomb b;
        b.at = now + std::chrono::milliseconds(i * 145 + int(Rand01() * 75.0f));
        b.world = world;
        b.preset = kWeighted[size_t(Rand01() * 12.0f) % 12];
        b.pos[0] = center[0] + std::cos(angle) * r;
        b.pos[1] = center[1] + 0.3f + Rand01() * 1.4f;
        b.pos[2] = center[2] + std::sin(angle) * r;
        b.radius_mult = 1.35f;
        b.force_heavy = true;
        b.snap_ground = true;
        g_airstrike_queue.push_back(b);
    }
    LOGI("bomber: queued %d wide-area random blasts (r=%.0fm)", kBombCount, kBomberRadius);
}

void QueueIcbm(uint32_t world, const float center[3]) {
    if (!world) return;
    auto now = Clock::now();
    if (g_last_icbm.time_since_epoch().count() != 0 &&
        now - g_last_icbm < std::chrono::milliseconds(1100))
        return;
    g_last_icbm = now;
    g_rng_state ^= uint32_t(now.time_since_epoch().count());
    float radius = float(std::clamp(game::Opt().icbm_radius, 10u, 80u));
    uint32_t count = std::clamp(game::Opt().icbm_count, 10u, 60u);
    uint32_t preset = std::min(game::Opt().icbm_type, kBlastPresetCount - 1);
    // simulate 1 km long-range incoming rocket flight (~0.9s travel) then rapid salvo saturation
    constexpr int kFlightDelayMs = 900;
    for (uint32_t i = 0; i < count; i++) {
        if (g_airstrike_queue.size() >= kMaxAirstrikeQueue) break;
        float angle = Rand01() * kTwoPi;
        float r = (i == 0) ? 0.0f : std::sqrt(Rand01()) * radius;
        AirstrikeBomb b;
        b.at = now + std::chrono::milliseconds(kFlightDelayMs + int(i) * 65 + int(Rand01() * 45.0f));
        b.world = world;
        b.preset = preset;
        b.pos[0] = center[0] + std::cos(angle) * r;
        b.pos[1] = center[1] + 0.2f + Rand01() * 0.8f;
        b.pos[2] = center[2] + std::sin(angle) * r;
        b.radius_mult = 1.25f;
        b.force_heavy = true;
        b.snap_ground = true;
        g_airstrike_queue.push_back(b);
    }
    LOGI("icbm: launched %u rockets (preset=%u radius=%.0fm dist=1000m)", count, preset, radius);
}

void QueueConstructionBlast(X86Context& ctx, uint32_t world, uint32_t owner, const float hit[3],
                            const float aim_dx, const float aim_dz) {
    if (!world) return;
    auto now = Clock::now();
    g_rng_state ^= uint32_t(now.time_since_epoch().count());
    float hx = aim_dx, hz = aim_dz;
    float hlen = std::sqrt(hx * hx + hz * hz);
    if (!(hlen > 0.001f)) {
        hx = 0.0f;
        hz = 1.0f;
        hlen = 1.0f;
    }
    hx /= hlen;
    hz /= hlen;
    // tangent across building face
    float tx = -hz, tz = hx;
    constexpr int kCount = 14;
    constexpr uint32_t kFuelTankPreset = 3;  // Nazran Foundry horizontal fuel tank explosion
    SpawnPresetExplosion(ctx, world, owner, hit, kFuelTankPreset, 1.75f, true);
    for (int i = 1; i < kCount; i++) {
        if (g_airstrike_queue.size() >= kMaxAirstrikeQueue) break;
        float spread = (Rand01() * 2.0f - 1.0f) * 10.5f;
        float height = float(i % 5) * 2.4f + Rand01() * 1.6f;
        float depth = (Rand01() * 2.0f - 1.0f) * 2.2f;
        AirstrikeBomb b;
        b.at = now + std::chrono::milliseconds(i * 110 + int(Rand01() * 60.0f));
        b.world = world;
        b.preset = kFuelTankPreset;
        b.pos[0] = hit[0] + tx * spread + hx * depth;
        b.pos[1] = hit[1] + height;
        b.pos[2] = hit[2] + tz * spread + hz * depth;
        b.radius_mult = 1.75f;
        b.force_heavy = true;
        b.snap_ground = false;
        g_airstrike_queue.push_back(b);
    }
    LOGI("construction: triggered %d chained fuel-tank blasts at (%.1f, %.1f, %.1f)",
         kCount, hit[0], hit[1], hit[2]);
}

void RegisterConstructionHit(X86Context& ctx, uint32_t world, uint32_t owner, const float hit[3],
                             float aim_dx, float aim_dz) {
    auto now = Clock::now();
    // prune stale spots
    for (size_t i = 0; i < g_construction_spots.size();) {
        if (now - g_construction_spots[i].last > std::chrono::seconds(8)) {
            g_construction_spots.erase(g_construction_spots.begin() + long(i));
            continue;
        }
        i++;
    }
    constexpr float kClusterR2 = 6.5f * 6.5f;
    for (size_t i = 0; i < g_construction_spots.size(); i++) {
        ConstructionSpot& s = g_construction_spots[i];
        float dx = hit[0] - s.pos[0], dy = hit[1] - s.pos[1], dz = hit[2] - s.pos[2];
        if (dx * dx + dy * dy + dz * dz <= kClusterR2) {
            s.hits++;
            s.last = now;
            if (s.hits >= 5) {
                float at[3] = {s.pos[0], s.pos[1], s.pos[2]};
                g_construction_spots.erase(g_construction_spots.begin() + long(i));
                QueueConstructionBlast(ctx, world, owner, at, aim_dx, aim_dz);
            }
            return;
        }
    }
    if (g_construction_spots.size() >= 12) g_construction_spots.erase(g_construction_spots.begin());
    g_construction_spots.push_back({{hit[0], hit[1], hit[2]}, 1, now});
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
            if (b.snap_ground) {
                float from[3] = {b.pos[0], b.pos[1] + 5.0f, b.pos[2]};
                float to[3] = {b.pos[0], b.pos[1] - 18.0f, b.pos[2]};
                float along = game::RayHitAlong(ctx, world, from, to);
                if (along < 0.999f) {
                    b.pos[1] = from[1] + (to[1] - from[1]) * along + 0.25f;
                }
            }
            SpawnPresetExplosion(ctx, world, me, b.pos, b.preset, b.radius_mult, b.force_heavy);
            continue;
        }
        i++;
    }
}

// Verified Round 5/6 spatial & prop list constants from default.xbe:
//   world + 0x4960: spatial list 1 sentinel (elem = cur - 0x14; child list at elem+0x28 if elem+0x24!=0; entity=elem+0x34)
//   world + 0x4968: spatial list 2 sentinel (same layout; inserted by sub_001CE1F0)
//   world + 0x5CB4: singly-linked dynamic list head (next at obj+0xB0, inserted by sub_001CE1F0)
//   obj + 0x60: blast origin float[3] (sub_001E17E1), obj + 0xA0: world pos, obj + 0x180: backup pos
//   obj + 0x194 / 0x195: state bytes cleared on reset (sub_001C97B0)
//   vtables created in 0x001D84C0..0x001D8586 (all size 0x1A0, base sub_001C8450):
constexpr uint32_t kWorldSpatialList1 = 0x4960;
constexpr uint32_t kWorldSpatialList2 = 0x4968;
constexpr uint32_t kWorldPropList = 0x5CB4;
constexpr uint32_t kElemLinkOff = 0x14;
constexpr uint32_t kElemIsContainerOff = 0x24;
constexpr uint32_t kElemChildHeadOff = 0x28;
constexpr uint32_t kElemEntityOff = 0x34;
constexpr uint32_t kObjNext = 0xB0;
constexpr uint32_t kObjBlastPos = 0x60;
constexpr uint32_t kObjPos = 0xA0;
constexpr uint32_t kObjBackupPos = 0x180;
constexpr uint32_t kObjStateA = 0x194;
constexpr uint32_t kObjStateB = 0x195;
constexpr uint32_t kVtableExpProp = 0x0028EE28;  // explosive prop (slot 112 -> sub_001E1790)
constexpr uint32_t kVtablePropB = 0x0028ED40;    // sibling destructible prop
constexpr uint32_t kVtablePropC = 0x0028EC50;    // sibling destructible prop

std::atomic<uint32_t> g_spawn_requests{0};

uint32_t SpawnerItemToPreset(uint32_t item) {
    // menu order: 0 Oil Barrel, 1 Fuel Tank, 2 Car, 3 Truck (Tivliz), 4 Fuel, 5 RPG, 6 Normal
    static const uint32_t kMap[7] = {5, 3, 6, 4, 2, 1, 0};
    return kMap[std::min(item, 6u)];
}

struct VtableStat {
    uint32_t vt;
    uint32_t count;
};

struct PropScanState {
    uint32_t best = 0;
    uint32_t best_elem = 0;
    int best_rank = -1;
    float best_dist_sq = -1.0f;
    uint32_t seen_count = 0;
    uint32_t exp_count = 0;
    uint32_t sib_count = 0;
    const float* player_pos = nullptr;
    std::vector<uint32_t> visited;
    std::vector<VtableStat> vtables;

    void Consider(uint32_t entity, uint32_t elem) {
        if (!IsSafeGuestPtr(entity)) return;
        for (uint32_t v : visited) {
            if (v == entity) return;
        }
        if (visited.size() < 1024) visited.push_back(entity);
        uint32_t vt = R32(entity);
        seen_count++;
        bool found_vt = false;
        for (auto& st : vtables) {
            if (st.vt == vt) {
                st.count++;
                found_vt = true;
                break;
            }
        }
        if (!found_vt && vtables.size() < 64) vtables.push_back({vt, 1});
        int rank = -1;
        if (vt == kVtableExpProp) {
            rank = 2;
            exp_count++;
        } else if (vt == kVtablePropB || vt == kVtablePropC) {
            rank = 1;
            sib_count++;
        }
        if (rank <= 0) return;
        const float* p = &G<float>(entity + kObjPos);
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) return;
        float dx = p[0] - player_pos[0];
        float dy = p[1] - player_pos[1];
        float dz = p[2] - player_pos[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (rank > best_rank || (rank == best_rank && d2 > best_dist_sq)) {
            best = entity;
            best_elem = elem;
            best_rank = rank;
            best_dist_sq = d2;
        }
    }
};

void WalkSpatialList(uint32_t head, PropScanState& st, int depth) {
    if (!IsSafeGuestPtr(head) || depth > 2) return;
    uint32_t cur = R32(head);
    for (int i = 0; i < 1024 && IsSafeGuestPtr(cur) && cur != head; i++) {
        uint32_t elem = cur - kElemLinkOff;
        if (!IsSafeGuestPtr(elem)) break;
        if (R32(elem + kElemIsContainerOff) != 0) {
            WalkSpatialList(elem + kElemChildHeadOff, st, depth + 1);
        } else {
            uint32_t entity = R32(elem + kElemEntityOff);
            st.Consider(entity, elem);
        }
        uint32_t next = R32(cur);
        if (next == cur) break;
        cur = next;
    }
}

bool NearPos(const float a[3], const float b[3], float max_dist) {
    if (!std::isfinite(a[0]) || !std::isfinite(a[1]) || !std::isfinite(a[2])) return false;
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return dx * dx + dy * dy + dz * dz <= max_dist * max_dist;
}

bool TryRelocateLevelProp(uint32_t world, const float target[3], const float player_pos[3]) {
    if (!IsSafeGuestPtr(world)) return false;
    PropScanState st;
    st.player_pos = player_pos;
    st.visited.reserve(256);

    // walk verified spatial lists (world+0x4960 with child containers, world+0x4968)
    WalkSpatialList(world + kWorldSpatialList1, st, 0);
    WalkSpatialList(world + kWorldSpatialList2, st, 0);

    // also walk dynamic singly-linked list (world+0x5CB4)
    uint32_t node = R32(world + kWorldPropList);
    for (int i = 0; i < 512 && IsSafeGuestPtr(node); i++) {
        st.Consider(node, 0);
        uint32_t next = R32(node + kObjNext);
        if (next == node) break;
        node = next;
    }

    if (!st.best) {
        std::sort(st.vtables.begin(), st.vtables.end(),
                  [](const VtableStat& a, const VtableStat& b) { return a.count > b.count; });
        LOGI("spawner: scanned %u objs (0x4960/0x4968/0x5CB4, exp=%u sib=%u), none matched prop vtables",
             st.seen_count, st.exp_count, st.sib_count);
        for (size_t i = 0; i < std::min<size_t>(st.vtables.size(), 8); i++) {
            LOGI("spawner: top vt[%zu]=0x%08X count=%u", i, st.vtables[i].vt, st.vtables[i].count);
        }
        return false;
    }

    float* pos = &G<float>(st.best + kObjPos);
    float old_pos[3] = {pos[0], pos[1], pos[2]};
    pos[0] = target[0];
    pos[1] = target[1];
    pos[2] = target[2];

    float* bpos = &G<float>(st.best + kObjBackupPos);
    if (std::isfinite(bpos[0]) && std::isfinite(bpos[1]) && std::isfinite(bpos[2])) {
        bpos[0] = target[0];
        bpos[1] = target[1];
        bpos[2] = target[2];
    }
    // update blast origin (+0x60) if it sits near the prop's previous world position
    float* exp_pos = &G<float>(st.best + kObjBlastPos);
    if (NearPos(exp_pos, old_pos, 3.0f)) {
        exp_pos[0] = target[0];
        exp_pos[1] = target[1];
        exp_pos[2] = target[2];
    }
    // keep spatial node bounding sphere center in sync so rays & explosions hit the moved prop
    if (st.best_elem) {
        float* sphere = &G<float>(st.best_elem);
        if (NearPos(sphere, old_pos, 4.0f)) {
            sphere[0] = target[0];
            sphere[1] = target[1];
            sphere[2] = target[2];
        }
    }
    G<uint8_t>(st.best + kObjStateA) = 0;
    G<uint8_t>(st.best + kObjStateB) = 0;
    LOGI("spawner: moved prop 0x%X (vt=0x%X rank=%d elem=0x%X) -> (%.2f, %.2f, %.2f)",
         st.best, R32(st.best), st.best_rank, st.best_elem, target[0], target[1], target[2]);
    return true;
}

void ProcessSpawnQueue(X86Context& ctx, uint32_t world, uint32_t me) {
    uint32_t n = g_spawn_requests.exchange(0, std::memory_order_relaxed);
    if (!n || !world || !me || R32(me + kCharDying)) return;
    if (n > 5) n = 5;
    const float* eye = &G<float>(me + kPlayerEye);
    const float* fwd = &G<float>(me + kPlayerForward);
    const float* feet = &G<float>(me + kCharPosition);
    if (!std::isfinite(eye[0]) || !std::isfinite(fwd[0])) return;
    float hx = fwd[0], hz = fwd[2];
    float hlen = std::sqrt(hx * hx + hz * hz);
    if (!(hlen > 0.001f)) {
        hx = 0.0f;
        hz = 1.0f;
        hlen = 1.0f;
    }
    hx /= hlen;
    hz /= hlen;
    constexpr float kAhead = 5.5f;
    float wall_end[3] = {eye[0] + hx * kAhead, eye[1], eye[2] + hz * kAhead};
    float along = game::RayHitAlong(ctx, world, eye, wall_end);
    float dist = std::clamp(along * kAhead - 0.9f, 1.8f, kAhead);
    float spot[3] = {eye[0] + hx * dist, eye[1], eye[2] + hz * dist};
    // drop onto floor directly underneath the spawn point
    float drop_from[3] = {spot[0], spot[1] + 1.5f, spot[2]};
    float drop_to[3] = {spot[0], spot[1] - 8.0f, spot[2]};
    float g_along = game::RayHitAlong(ctx, world, drop_from, drop_to);
    spot[1] = (g_along < 0.999f) ? (drop_from[1] + (drop_to[1] - drop_from[1]) * g_along + 0.1f) : feet[1];

    uint32_t item = std::min(game::Opt().spawner_item, 6u);
    uint32_t mode = std::min(game::Opt().spawner_mode, 2u);
    uint32_t preset = SpawnerItemToPreset(item);
    for (uint32_t i = 0; i < n; i++) {
        float at[3] = {spot[0] + float(i) * 1.1f * hz, spot[1], spot[2] - float(i) * 1.1f * hx};
        if (mode == 2) {
            SpawnPresetExplosion(ctx, world, me, at, preset);
            LOGI("spawner: blast item=%u preset=%u at (%.2f, %.2f, %.2f)", item, preset, at[0], at[1], at[2]);
        } else {
            bool moved = TryRelocateLevelProp(world, at, feet);
            if (!moved) {
                LOGI("spawner: no movable prop found for item=%u mode=%u (use BLAST ONLY for explosion)", item,
                     mode);
            }
        }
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
    bool do_icbm = game::Opt().icbm && HoldingGlock(me);
    bool do_bomber = !do_icbm && game::Opt().bomber && HoldingPistol(me);
    bool do_airstrike = !do_icbm && !do_bomber && game::Opt().airstrike && HoldingPistol(me);
    bool do_exp = game::Opt().explosive_bullets;
    bool do_const = game::Opt().explosive_construction;
    if (!do_icbm && !do_bomber && !do_airstrike && !do_exp && !do_const) return;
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
    if (do_const) RegisterConstructionHit(ctx, world, me, hit, dx, dz);
    if (!do_icbm && !do_bomber && !do_airstrike && !do_exp) return;
    g_last_bullet_blast = Clock::now();
    if (do_icbm) QueueIcbm(world, hit);
    else if (do_bomber) QueueBomber(ctx, world, me, hit);
    else if (do_airstrike) QueueAirstrike(ctx, world, me, hit);
    else SpawnPresetExplosion(ctx, world, me, hit, game::Opt().explosive_type);
}
void RequestSpawn() { g_spawn_requests.fetch_add(1, std::memory_order_relaxed); }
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
        g_construction_spots.clear();
        g_preset_fx_ready = false;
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
    ProcessSpawnQueue(ctx, world, me);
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
    bool do_icbm = is_player_hit && game::Opt().icbm && HoldingGlock(me);
    bool do_bomber = is_player_hit && !do_icbm && game::Opt().bomber && HoldingPistol(me);
    bool do_airstrike = is_player_hit && !do_icbm && !do_bomber && game::Opt().airstrike && HoldingPistol(me);
    bool do_splash = is_player_hit && (game::Opt().explosive_bullets || do_icbm || do_bomber || do_airstrike);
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
    if (do_icbm) QueueIcbm(world, blast_pos);
    else if (do_bomber) QueueBomber(ctx, world, me, blast_pos);
    else if (do_airstrike) QueueAirstrike(ctx, world, me, blast_pos);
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
