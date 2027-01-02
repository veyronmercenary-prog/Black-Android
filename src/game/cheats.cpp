// The cheats page's god mode, one-hit kill, infinite grenades, speed boost, explosive bullets and grenade spam.
// The rest live where the game already has a hook: infinite ammo, rapid fire, explosive auto fire and no recoil with
// the weapon's, game speed with the frame time
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include "common/options.h"
#include "core/log.h"
#include "game/blast_audio.h"
#include "game/blast_fx.h"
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
void OnPlayerBulletShot(X86Context& ctx, uint32_t world, uint32_t me, bool allow_bullet_cheats = true);  // hooks.cpp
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

// Native Black lingering fire & smoke FX cache resolved from the loaded level's FX dictionary
bool g_fire_smoke_cache_ready = false;
uint32_t g_fire_smoke_world = 0;
std::vector<FxEntry> g_native_fire_fx;
std::vector<FxEntry> g_native_smoke_fx;

bool IsBadAmbientFx(const char* name) {
    static constexpr const char* kReject[] = {
        "WAT", "WIN", "GLS", "BLO", "SPL", "IM_", "M90", "M91",
        "VAP", "RAI", "MUZ", "CAS", "SHL", "BUL", "SND", "DEC",
    };
    for (const char* bad : kReject) {
        if (ContainsStr(name, bad)) return true;
    }
    return false;
}

void EnsureNativeFireSmokeCache(uint32_t world) {
    if (g_fire_smoke_cache_ready && g_fire_smoke_world == world) return;
    g_fire_smoke_world = world;
    g_fire_smoke_cache_ready = true;
    g_native_fire_fx.clear();
    g_native_smoke_fx.clear();

    uint32_t mgr = R32(kFxManager);
    uint32_t holder = IsSafeGuestPtr(mgr) ? R32(mgr + kFxHolderOff) : 0;
    uint32_t dict = IsSafeGuestPtr(holder) ? R32(holder + kFxDictOff) : 0;
    if (!IsSafeGuestPtr(dict)) return;
    int32_t count = G<int32_t>(dict + kFxCountOff);
    uint32_t entries = R32(dict + kFxEntriesOff);
    if (count <= 0 || count > 4096 || !IsSafeGuestPtr(entries)) return;

    std::vector<FxEntry> fire_pref, fire_fb, smoke_pref, smoke_fb;
    for (int32_t i = 0; i < count; i++) {
        uint32_t e = entries + uint32_t(i) * kFxEntryStride;
        uint32_t lo = R32(e);
        uint32_t hi = R32(e + 4);
        uint32_t fx_ptr = R32(e + 8);
        if (!fx_ptr || (!lo && !hi)) continue;
        char name[13];
        DecodeB40(lo, hi, name);
        if (IsBadAmbientFx(name)) continue;
        bool is_exp = (std::strncmp(name, "EX_", 3) == 0 || std::strncmp(name, "EXP", 3) == 0);
        FxEntry item{lo, hi, {}};
        std::memcpy(item.name, name, sizeof(name));

        if (ContainsStr(name, "FIRE") || ContainsStr(name, "FLM") || ContainsStr(name, "FLAME") ||
            ContainsStr(name, "BURN") || std::strncmp(name, "FR_", 3) == 0) {
            if (!is_exp) fire_pref.push_back(item);
            else fire_fb.push_back(item);
        } else if (ContainsStr(name, "SMK") || ContainsStr(name, "SMOKE") || ContainsStr(name, "PLUME") ||
                   ContainsStr(name, "SOOT") || std::strncmp(name, "SM_", 3) == 0) {
            if (!is_exp) smoke_pref.push_back(item);
            else smoke_fb.push_back(item);
        }
    }

    g_native_fire_fx = !fire_pref.empty() ? std::move(fire_pref) : std::move(fire_fb);
    g_native_smoke_fx = !smoke_pref.empty() ? std::move(smoke_pref) : std::move(smoke_fb);
    LOGI("burnfx: cached native fire=%zu smoke=%zu", g_native_fire_fx.size(), g_native_smoke_fx.size());
}

struct NativeBurnSite {
    uint32_t world = 0;
    float pos[3] = {};
    Clock::time_point until{};
    Clock::time_point next_fire{};
    Clock::time_point next_smoke{};
    uint32_t seed = 0;
};
constexpr size_t kMaxNativeBurnSites = 12;
std::vector<NativeBurnSite> g_burn_sites;

void EmitNativeAmbientFx(X86Context& ctx, uint32_t world, const float pos[3], uint32_t fx_lo, uint32_t fx_hi) {
    if (!world || g_spawning_explosion || (!fx_lo && !fx_hi)) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    static const uint32_t fx_buf = mem::AllocSystem(0x4000, 16);
    if (!fx_buf) return;
    uint32_t pos_va = fx_buf + 0x10;
    std::memset(HostPtr(fx_buf + 0x3C00), 0, 0x300);
    float aligned[4] = {pos[0], pos[1], pos[2], 1.0f};
    std::memcpy(HostPtr(pos_va), aligned, 16);
    X86Context call = ctx;
    call.esp = fx_buf + 0x3E00;
    call.eax = 1u;
    call.edx = 0u;
    call.xmm[2].f[0] = 1.0f;
    g_spawning_explosion = true;
    game::SetInNativeBlastCall(true);
    // do_damage = 0, damage = 0.0f, flag_b = 1 -> pure native Black visual FX without blast damage
    CallGuest(call, kSpawnExplosion,
              {world, pos_va, kDefaultBlastDir, 0u, fx_lo, fx_hi, 0u, 0u, 1u});
    game::SetInNativeBlastCall(false);
    g_spawning_explosion = false;
}

void QueueNativeBurnSite(uint32_t world, const float pos[3], float duration_s = 28.0f) {
    if (!world || !pos) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    if (g_burn_sites.size() >= kMaxNativeBurnSites) {
        g_burn_sites.erase(g_burn_sites.begin());
    }
    auto now = Clock::now();
    NativeBurnSite s;
    s.world = world;
    s.pos[0] = pos[0];
    s.pos[1] = pos[1];
    s.pos[2] = pos[2];
    s.until = now + std::chrono::milliseconds(int(std::clamp(duration_s, 10.0f, 60.0f) * 1000.0f));
    s.next_fire = now + std::chrono::milliseconds(150);
    s.next_smoke = now + std::chrono::milliseconds(300);
    s.seed = g_rng_state = g_rng_state * 1664525u + 1013904223u;
    g_burn_sites.push_back(s);
}

void TickNativeBurnSites(X86Context& ctx, uint32_t world) {
    if (g_burn_sites.empty() || !world) return;
    EnsureNativeFireSmokeCache(world);
    if (g_native_fire_fx.empty() && g_native_smoke_fx.empty()) {
        g_burn_sites.clear();
        return;
    }
    auto now = Clock::now();
    for (size_t i = 0; i < g_burn_sites.size();) {
        NativeBurnSite& s = g_burn_sites[i];
        if (s.world != world || now >= s.until) {
            g_burn_sites.erase(g_burn_sites.begin() + long(i));
            continue;
        }
        if (!g_native_fire_fx.empty() && now >= s.next_fire) {
            const FxEntry& fx = g_native_fire_fx[size_t(s.seed + uint32_t(i)) % g_native_fire_fx.size()];
            float jitter[3] = {
                s.pos[0] + (Rand01() - 0.5f) * 0.85f,
                s.pos[1] + Rand01() * 0.45f,
                s.pos[2] + (Rand01() - 0.5f) * 0.85f,
            };
            EmitNativeAmbientFx(ctx, world, jitter, fx.lo, fx.hi);
            s.next_fire = now + std::chrono::milliseconds(1250 + int(Rand01() * 750.0f));
        }
        if (!g_native_smoke_fx.empty() && now >= s.next_smoke) {
            const FxEntry& fx = g_native_smoke_fx[size_t(s.seed + uint32_t(i) + 1u) % g_native_smoke_fx.size()];
            float jitter[3] = {
                s.pos[0] + (Rand01() - 0.5f) * 1.15f,
                s.pos[1] + 0.55f + Rand01() * 0.65f,
                s.pos[2] + (Rand01() - 0.5f) * 1.15f,
            };
            EmitNativeAmbientFx(ctx, world, jitter, fx.lo, fx.hi);
            s.next_smoke = now + std::chrono::milliseconds(1900 + int(Rand01() * 900.0f));
        }
        i++;
    }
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
    bool has_normal = false;
    float normal[3] = {0.0f, 1.0f, 0.0f};
};
std::vector<AirstrikeBomb> g_airstrike_queue;
constexpr size_t kMaxAirstrikeQueue = 96;
Clock::time_point g_last_bomber{};
Clock::time_point g_last_icbm{};

struct ConstructionSpot {
    float pos[3];
    float damage;
    float max_hp;
    uint8_t warn_stage;
    uint8_t hit_count;
    Clock::time_point last;
    Clock::time_point last_warn_fx;
};
std::vector<ConstructionSpot> g_construction_spots;

struct DestroyedBuilding {
    float pos[3];
    float radius_sq;
};
std::vector<DestroyedBuilding> g_destroyed_buildings;

// Verified real Black audio engine (Rounds 8-10):
//   g_sound_mgr = R32(0x002D0D60), db = g_sound_mgr + 0x08, player = g_sound_mgr + 0xB308
//   exp_sys = R32(g_sound_mgr + 0xD3C8), bass_obj = R32(exp_sys + 0x24)
//   bass_cooldown = float(bass_obj + 0x1E48), bass_vol = float(bass_obj + 0x1E4C)
constexpr uint32_t kSoundManager = 0x002D0D60;
constexpr uint32_t kSoundDbOff = 0x08;
constexpr uint32_t kSoundDbCountOff = 0xB2C4;
constexpr uint32_t kSoundPlayerOff = 0xB308;
constexpr uint32_t kSoundFreeVoicesOff = 0x2020;
constexpr uint32_t kSoundExpSysOff = 0xD3C8;
constexpr uint32_t kExpBassObjOff = 0x24;
constexpr uint32_t kExpBassCooldownOff = 0x1E48;
constexpr uint32_t kExpBassVolOff = 0x1E4C;
constexpr uint32_t kFindSoundEvent = 0x000BC260;  // __stdcall(db, id_ptr, flag)
constexpr uint32_t kPlaySound3D = 0x000BD490;     // esi=player, __stdcall(out_handle, params)
constexpr uint32_t kPlayExpBass = 0x0014DF10;     // __stdcall(pos_vec4_aligned16, float_vol)
constexpr uint32_t kSndExpLowqLo = 0x8241B000u, kSndExpLowqHi = 0x684BBB08u;  // EXPLOWQ0

enum SoundGroup : uint32_t { kGrpCar = 0, kGrpTruck = 1, kGrpBuild = 2, kGrpLowq = 3, kGrpCount = 4 };
uint32_t g_snd_cache_world = 0;
uint32_t g_snd_cache_sm = 0;
std::vector<uint32_t> g_snd_events[kGrpCount];
int g_snd_last_idx[kGrpCount] = {-1, -1, -1, -1};
bool g_playing_real_snd = false;

bool EncodeB40(const char* name, uint32_t& lo, uint32_t& hi) {
    static constexpr char kAlpha[41] = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_";
    uint64_t v = 0;
    bool ended = false;
    for (int i = 0; i < 12; ++i) {
        char ch = ' ';
        if (!ended) {
            if (name[i] == '\0') ended = true;
            else ch = name[i];
        }
        const char* p = std::strchr(kAlpha, ch);
        if (!p) return false;
        v = v * 40u + uint64_t(p - kAlpha);
    }
    lo = uint32_t(v & 0xFFFFFFFFull);
    hi = uint32_t(v >> 32);
    return true;
}

uint32_t FindRealSound(X86Context& ctx, uint32_t sm, uint32_t buf_va, uint32_t lo, uint32_t hi) {
    W32(buf_va, lo);
    W32(buf_va + 4, hi);
    X86Context call = ctx;
    call.esp = buf_va + 0x1E00;
    return CallGuest(call, kFindSoundEvent, {sm + kSoundDbOff, buf_va, 0});
}

void ProbeGroup(X86Context& ctx, uint32_t sm, uint32_t buf_va, SoundGroup grp, const char* prefix, int count) {
    auto& out = g_snd_events[grp];
    auto add_unique = [&](uint32_t ev) {
        if (!IsSafeGuestPtr(ev)) return;
        for (uint32_t existing : out) {
            if (existing == ev) return;
        }
        out.push_back(ev);
    };
    auto format_variant = [](char out_name[16], int kind, const char* pfx, int idx) {
        switch (kind) {
            case 0: std::snprintf(out_name, 16, "%s%d", pfx, idx); break;
            case 1: std::snprintf(out_name, 16, "%s_%d", pfx, idx); break;
            case 2: std::snprintf(out_name, 16, "%s%02d", pfx, idx); break;
            default: std::snprintf(out_name, 16, "%s_%02d", pfx, idx); break;
        }
    };
    char name[16];
    for (int kind = 0; kind < 4; ++kind) {
        size_t before = out.size();
        for (int i = 0; i < count; ++i) {
            format_variant(name, kind, prefix, i);
            uint32_t lo = 0, hi = 0;
            if (EncodeB40(name, lo, hi)) add_unique(FindRealSound(ctx, sm, buf_va, lo, hi));
        }
        if (out.size() == before) {
            // also probe 1-based naming when 0-based misses
            for (int i = 1; i <= count; ++i) {
                format_variant(name, kind, prefix, i);
                uint32_t lo = 0, hi = 0;
                if (EncodeB40(name, lo, hi)) add_unique(FindRealSound(ctx, sm, buf_va, lo, hi));
            }
        }
    }
}

void EnsureRealSoundCache(X86Context& ctx, uint32_t world, uint32_t sm, uint32_t buf_va) {
    uint32_t db_count = R32(sm + kSoundDbOff + kSoundDbCountOff);
    if (db_count == 0) return;
    if (g_snd_cache_world == world && g_snd_cache_sm == sm) return;
    g_snd_cache_world = world;
    g_snd_cache_sm = sm;
    for (uint32_t g = 0; g < kGrpCount; ++g) {
        g_snd_events[g].clear();
        g_snd_last_idx[g] = -1;
    }
    ProbeGroup(ctx, sm, buf_va, kGrpCar, "EXP_CAR", 4);
    ProbeGroup(ctx, sm, buf_va, kGrpTruck, "EXP_TRUCK", 4);
    ProbeGroup(ctx, sm, buf_va, kGrpBuild, "EXP_BUILD", 8);
    uint32_t lowq = FindRealSound(ctx, sm, buf_va, kSndExpLowqLo, kSndExpLowqHi);
    if (IsSafeGuestPtr(lowq)) g_snd_events[kGrpLowq].push_back(lowq);
    LOGI("blast_snd: cached car=%zu truck=%zu build=%zu lowq=%zu",
         g_snd_events[kGrpCar].size(), g_snd_events[kGrpTruck].size(),
         g_snd_events[kGrpBuild].size(), g_snd_events[kGrpLowq].size());
}

void PlayRealEvent3D(X86Context& ctx, uint32_t sm, uint32_t buf_va, uint32_t ev, const float pos[3], float volume) {
    if (!IsSafeGuestPtr(ev)) return;
    uint32_t player = sm + kSoundPlayerOff;
    if (R32(player + kSoundFreeVoicesOff) == 0) return;
    // PlayParams layout verified from sub_0014DF10 (EXPBASS):
    //   +0x30 pos[4], +0x40 vel[4], +0x50 event, +0x54 volume, +0xA4 0x80F, +0xA8 8
    uint32_t out_va = buf_va + 0x20;
    uint32_t params_va = buf_va + 0x40;
    std::memset(HostPtr(out_va), 0, 0x10);
    std::memset(HostPtr(params_va), 0, 0xB0);
    float aligned[4] = {pos[0], pos[1], pos[2], 1.0f};
    std::memcpy(HostPtr(params_va + 0x30), aligned, 16);
    W32(params_va + 0x50, ev);
    uint32_t vol_bits = 0;
    std::memcpy(&vol_bits, &volume, 4);
    W32(params_va + 0x54, vol_bits);
    W32(params_va + 0xA4, 0x80Fu);
    G<uint8_t>(params_va + 0xA8) = 8;

    X86Context call = ctx;
    call.esp = buf_va + 0x1E00;
    call.esi = player;
    game::SetInNativeBlastCall(true);
    CallGuest(call, kPlaySound3D, {out_va, params_va});
    game::SetInNativeBlastCall(false);
}

void PlayRealGroupVariant(X86Context& ctx, uint32_t sm, uint32_t buf_va, SoundGroup grp,
                          const float pos[3], float volume) {
    const auto& list = g_snd_events[grp];
    if (list.empty()) return;
    int pick = 0;
    if (list.size() > 1) {
        pick = int(Rand01() * float(list.size()));
        if (pick >= int(list.size())) pick = int(list.size()) - 1;
        if (pick == g_snd_last_idx[grp]) pick = (pick + 1) % int(list.size());
    }
    g_snd_last_idx[grp] = pick;
    PlayRealEvent3D(ctx, sm, buf_va, list[size_t(pick)], pos, volume);
}

void PlayRealPresetSound(X86Context& ctx, uint32_t world, const float pos[3], uint32_t preset_idx, bool force_heavy) {
    if (g_playing_real_snd) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    uint32_t sm = R32(kSoundManager);
    if (!IsSafeGuestPtr(sm)) return;
    uint32_t player = sm + kSoundPlayerOff;
    if (R32(player + kSoundFreeVoicesOff) == 0) return;

    static const uint32_t snd_buf = mem::AllocSystem(0x2000, 16);
    if (!snd_buf) return;

    g_playing_real_snd = true;
    // reset EXPBASS cooldown when blast randomization is active so rapid heavy blasts keep real Black bass
    float bass_vol = 1.0f;
    uint32_t exp_sys = R32(sm + kSoundExpSysOff);
    if (IsSafeGuestPtr(exp_sys)) {
        uint32_t bass_obj = R32(exp_sys + kExpBassObjOff);
        if (IsSafeGuestPtr(bass_obj)) {
            if (game::Opt().blast_sound_rand > 0) W32(bass_obj + kExpBassCooldownOff, 0);
            float v = G<float>(bass_obj + kExpBassVolOff);
            if (std::isfinite(v) && v > 0.05f && v < 4.0f) bass_vol = v;
        }
    }

    bool heavy = force_heavy || preset_idx >= 2;
    if (heavy) {
        uint32_t pos_va = snd_buf + 0x10;  // 16-byte aligned for movaps xmm0, [ecx]
        float aligned[4] = {pos[0], pos[1], pos[2], 1.0f};
        std::memcpy(HostPtr(pos_va), aligned, 16);
        float vol = std::clamp(bass_vol * (preset_idx == 3 || preset_idx == 4 ? 1.25f : 1.0f), 0.55f, 1.6f);
        uint32_t vol_bits = 0;
        std::memcpy(&vol_bits, &vol, 4);
        X86Context call = ctx;
        call.esp = snd_buf + 0x1E00;
        game::SetInNativeBlastCall(true);
        CallGuest(call, kPlayExpBass, {pos_va, vol_bits});
        game::SetInNativeBlastCall(false);
    }

    EnsureRealSoundCache(ctx, world, sm, snd_buf);
    if (preset_idx == 6) {
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpCar, pos, 1.0f);
    } else if (preset_idx == 4) {
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpTruck, pos, 1.15f);
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpLowq, pos, 0.9f);
    } else if (preset_idx == 3 || force_heavy) {
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpBuild, pos, 1.15f);
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpLowq, pos, 1.0f);
    } else if (preset_idx == 2 || preset_idx == 5) {
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpLowq, pos, 1.0f);
        PlayRealGroupVariant(ctx, sm, snd_buf, kGrpBuild, pos, 0.85f);
    }
    g_playing_real_snd = false;
}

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
    // verified in Round 7 (sub_001CD7A0 at 0x001CD8C7..0x001CD8D1):
    // non-zero flag_b skips ALL damage on enemies (kind == 1), leaving only knockback.
    (void)flag_b;
    X86Context call = ctx;
    call.esp = exp_buf + 0x3E00;  // 16-byte aligned stack isolated from caller frame
    call.eax = type;
    call.edx = call_owner;
    call.xmm[2].f[0] = std::max(1.0f, radius);
    g_spawning_explosion = true;
    game::SetInNativeBlastCall(true);
    CallGuest(call, kSpawnExplosion,
              {world, pos_va, kDefaultBlastDir, dmg_bits, fx_lo, fx_hi, 0, 1, 0});
    game::SetInNativeBlastCall(false);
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
        float falloff = std::clamp(1.0f - (dist / (radius * 1.15f)), 0.45f, 1.0f);
        float& hp = G<float>(enemy + kCharHealth);
        float before = hp;
        hp = instakill ? 0.0f : std::max(0.0f, hp - max_damage * falloff);
        game::EnemyHit(enemy, owner, before, game::IsEnemy(enemy));
    }
    LOGI("blast: r=%.1fm max=%.0f near=%zu (direct backup)", radius, max_damage, near.size());
}

void ProbeGroundAndWall(X86Context& ctx, uint32_t world, const float center[3],
                        float& out_ground_y, float out_wall_pt[3], float out_wall_n[3], bool& out_has_wall) {
    float g_from[3] = {center[0], center[1] + 1.5f, center[2]};
    float g_to[3] = {center[0], center[1] - 24.0f, center[2]};
    float g_along = game::RayHitAlong(ctx, world, g_from, g_to);
    out_ground_y = (g_along < 0.999f) ? (g_from[1] + (g_to[1] - g_from[1]) * g_along) : (center[1] - 0.5f);

    out_has_wall = false;
    static const float kDirs[4][2] = {{1.0f, 0.0f}, {-1.0f, 0.0f}, {0.0f, 1.0f}, {0.0f, -1.0f}};
    float best_along = 0.999f;
    for (int d = 0; d < 4; d++) {
        float w_from[3] = {center[0], center[1] + 0.65f, center[2]};
        float w_to[3] = {center[0] + kDirs[d][0] * 5.2f, center[1] + 0.65f, center[2] + kDirs[d][1] * 5.2f};
        float a = game::RayHitAlong(ctx, world, w_from, w_to);
        if (a > 0.04f && a < best_along) {
            best_along = a;
            out_wall_pt[0] = w_from[0] + (w_to[0] - w_from[0]) * a;
            out_wall_pt[1] = w_from[1];
            out_wall_pt[2] = w_from[2] + (w_to[2] - w_from[2]) * a;
            out_wall_n[0] = -kDirs[d][0];
            out_wall_n[1] = 0.0f;
            out_wall_n[2] = -kDirs[d][1];
            out_has_wall = true;
        }
    }
}

bool g_chaining_props = false;
void DetonateNearbyProps(X86Context& ctx, uint32_t world, const float center[3], float radius);
void ApplyExplosionStructuralDamage(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3],
                                    float radius, float blast_damage, const float* wall_normal,
                                    bool allow_explosive);

void SpawnPresetExplosion(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3],
                          uint32_t preset_idx, float radius_mult = 1.0f, bool force_heavy = false,
                          const float* wall_normal = nullptr) {
    if (!world || g_spawning_explosion) return;
    uint32_t idx = std::min(preset_idx, kBlastPresetCount - 1);
    bool real_destruct = game::Opt().realistic_destruction;
    bool exp_const = game::Opt().explosive_construction;
    bool heavy_blast = force_heavy;
    float r_boost = heavy_blast ? 1.55f : (real_destruct ? 1.10f : 1.0f);
    float d_boost = heavy_blast ? 2.6f : (real_destruct ? 1.25f : 1.2f);
    float base_radius = float(std::clamp(game::Opt().explosive_radius, 2u, 12u)) * r_boost * radius_mult;
    const BlastPreset& p = kBlastPresets[idx];
    const BlastSub& primary = p.subs[0];
    float blast_r = base_radius * primary.radius_scale;
    float blast_d = primary.damage * d_boost;

    float ground_y = center[1] - 0.5f;
    float near_wall_pt[3] = {}, near_wall_n[3] = {};
    bool has_near_wall = false;
    ProbeGroundAndWall(ctx, world, center, ground_y, near_wall_pt, near_wall_n, has_near_wall);

    if (idx == 0) {
        // 0: NORMAL keeps 100% pure native Black grenade VFX & native audio untouched
        uint32_t fx_lo = 0, fx_hi = 0;
        ResolveLevelFx(world, 0, primary.heavy_fx, fx_lo, fx_hi);
        SpawnRealExplosion(ctx, world, owner, center, primary.type, blast_r, blast_d, fx_lo, fx_hi, 0);
    } else {
        // 1..6: pure custom 3D sprite-sheet + pyrotechnic jet VFX and blasts.adp audio (ZERO native Black VFX/sound)
        uint32_t phys_type = heavy_blast ? 2u : primary.type;
        SpawnRealExplosion(ctx, world, owner, center, phys_type, blast_r, blast_d, 0, 0, 0);
        float intensity = heavy_blast ? 1.28f : 1.0f;
        if (idx == 3 || idx == 4) intensity *= 1.18f;
        game::PlayCustomBlastSound(center, idx, intensity);
        game::SpawnBlastFx(world, center, blast_r, idx, intensity,
                           wall_normal ? wall_normal : (has_near_wall ? near_wall_n : nullptr), ground_y);
    }

    if (real_destruct) {
        static const float kUpN[3] = {0.0f, 1.0f, 0.0f};
        const float* br_pos = wall_normal ? center : (has_near_wall ? near_wall_pt : center);
        const float* br_nrm = wall_normal ? wall_normal : (has_near_wall ? near_wall_n : kUpN);
        game::SpawnBuildingBreach(world, br_pos, br_nrm, blast_r * 1.05f, 18, ground_y, game::BreachMaterial::Concrete);
        if (!g_chaining_props) {
            DetonateNearbyProps(ctx, world, center, std::max(blast_r * 0.85f, 6.0f));
        }
    }

    if ((real_destruct || exp_const) && !g_chaining_props) {
        ApplyExplosionStructuralDamage(ctx, world, owner, center, std::max(blast_r * 0.85f, 6.0f), blast_d,
                                       wall_normal ? wall_normal : (has_near_wall ? near_wall_n : nullptr),
                                       exp_const);
    }

    // reliable backup enemy HP damage in case engine spatial callback skips custom explosions
    ApplyDirectBlastDamage(owner, center, std::max(blast_r, base_radius * 1.45f), blast_d);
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

bool IsInsideDestroyedBuilding(const float pos[3]) {
    for (const DestroyedBuilding& d : g_destroyed_buildings) {
        float dx = pos[0] - d.pos[0];
        float dy = pos[1] - d.pos[1];
        float dz = pos[2] - d.pos[2];
        if (dx * dx + dy * dy + dz * dz <= d.radius_sq) return true;
    }
    return false;
}

// Probe around a bullet hit to estimate the surface normal and confirm it is a vertical building wall
// (tolerates windows/bevels/columns while rejecting floors, ground, ceilings, and tiny props).
bool DetectBuildingWall(X86Context& ctx, uint32_t world, const float eye[3],
                        float dx, float dy, float dz, const float hit[3], float out_normal[3]) {
    constexpr float kProbeOff = 0.24f;
    constexpr float kRayPad = 5.0f;
    float base_dist = std::sqrt((hit[0] - eye[0]) * (hit[0] - eye[0]) +
                                (hit[1] - eye[1]) * (hit[1] - eye[1]) +
                                (hit[2] - eye[2]) * (hit[2] - eye[2]));
    if (!(base_dist > 0.5f) || base_dist > 135.0f) return false;
    if (std::fabs(dy) > 0.85f) return false;

    float rx = -dz, rz = dx;
    float rlen = std::sqrt(rx * rx + rz * rz);
    if (!(rlen > 0.1f)) return false;
    rx /= rlen;
    rz /= rlen;

    float ux = dy * rz;
    float uy = dz * rx - dx * rz;
    float uz = -dy * rx;
    float ulen = std::sqrt(ux * ux + uy * uy + uz * uz);
    if (!(ulen > 0.1f)) return false;
    ux /= ulen;
    uy /= ulen;
    uz /= ulen;

    auto probe_pt = [&](float off_r, float off_u, float out_p[3]) -> bool {
        float end[3] = {
            hit[0] + rx * off_r + ux * off_u + dx * kRayPad,
            hit[1] + uy * off_u + dy * kRayPad,
            hit[2] + rz * off_r + uz * off_u + dz * kRayPad,
        };
        float from[3] = {
            eye[0] + rx * off_r + ux * off_u,
            eye[1] + uy * off_u,
            eye[2] + rz * off_r + uz * off_u,
        };
        float along = game::RayHitAlong(ctx, world, from, end);
        if (along >= 0.999f) return false;
        out_p[0] = from[0] + (end[0] - from[0]) * along;
        out_p[1] = from[1] + (end[1] - from[1]) * along;
        out_p[2] = from[2] + (end[2] - from[2]) * along;
        return true;
    };

    float nx = -dx / rlen, nz = -dz / rlen;
    bool cross_ok = false;
    float pr[3] = {}, pu[3] = {};
    if (probe_pt(kProbeOff, 0.0f, pr) && probe_pt(0.0f, kProbeOff, pu)) {
        float vr[3] = {pr[0] - hit[0], pr[1] - hit[1], pr[2] - hit[2]};
        float vu[3] = {pu[0] - hit[0], pu[1] - hit[1], pu[2] - hit[2]};
        float cx = vu[1] * vr[2] - vu[2] * vr[1];
        float cy = vu[2] * vr[0] - vu[0] * vr[2];
        float cz = vu[0] * vr[1] - vu[1] * vr[0];
        float clen = std::sqrt(cx * cx + cy * cy + cz * cz);
        if (clen > 0.0005f) {
            cx /= clen;
            cy /= clen;
            cz /= clen;
            if (cx * dx + cy * dy + cz * dz > 0.0f) {
                cx = -cx;
                cy = -cy;
                cz = -cz;
            }
            // Reject ground, flat floors, and ceilings while permitting angled facades & smaller solid objects
            if (std::fabs(cy) > 0.65f) return false;
            float hlen = std::sqrt(cx * cx + cz * cz);
            if (hlen > 0.1f) {
                nx = cx / hlen;
                nz = cz / hlen;
                cross_ok = true;
            }
        }
    } else if (std::fabs(dy) > 0.55f) {
        // Steep downward/upward shot without wall cross-probe: likely ground/roof
        return false;
    }

    float tx = -nz, tz = nx;
    float tlen = std::sqrt(tx * tx + tz * tz);
    if (!(tlen > 0.1f)) return false;
    tx /= tlen;
    tz /= tlen;
    auto wall_solid = [&](float span_t, float span_y) -> bool {
        float target[3] = {hit[0] + tx * span_t, hit[1] + span_y, hit[2] + tz * span_t};
        float start[3] = {target[0] + nx * 1.6f, target[1], target[2] + nz * 1.6f};
        float end[3] = {target[0] - nx * 1.4f, target[1], target[2] - nz * 1.4f};
        float along = game::RayHitAlong(ctx, world, start, end);
        return along > 0.05f && along < 0.95f;
    };
    int solid_checks = 0;
    if (wall_solid(-0.95f, 0.25f)) solid_checks++;
    if (wall_solid(0.95f, 0.25f)) solid_checks++;
    if (wall_solid(0.0f, 1.05f)) solid_checks++;
    // Allow smaller vertical pillars/crates/objects when cross-probe already verified a vertical face
    if (solid_checks < 1 && !cross_ok) return false;

    out_normal[0] = nx;
    out_normal[1] = 0.0f;
    out_normal[2] = nz;
    return true;
}

void QueueConstructionBlast(X86Context& ctx, uint32_t world, uint32_t owner, const float hit[3],
                            const float wall_normal[3]) {
    if (!world) return;
    auto now = Clock::now();
    g_rng_state ^= uint32_t(now.time_since_epoch().count());
    float nx = wall_normal[0], nz = wall_normal[2];
    float nlen = std::sqrt(nx * nx + nz * nz);
    if (!(nlen > 0.001f)) {
        nx = 0.0f;
        nz = 1.0f;
        nlen = 1.0f;
    }
    nx /= nlen;
    nz /= nlen;
    float tx = -nz, tz = nx;
    float n3[3] = {nx, 0.0f, nz};

    // mark this building zone permanently destroyed until level reload
    g_destroyed_buildings.push_back({{hit[0], hit[1], hit[2]}, 12.0f * 12.0f});

    // Find floor level beneath the wall for rubble bounce
    float g_from[3] = {hit[0] + nx * 1.2f, hit[1] + 1.5f, hit[2] + nz * 1.2f};
    float g_to[3] = {hit[0] + nx * 1.2f, hit[1] - 24.0f, hit[2] + nz * 1.2f};
    float g_along = game::RayHitAlong(ctx, world, g_from, g_to);
    float ground_y = (g_along < 0.999f) ? (g_from[1] + (g_to[1] - g_from[1]) * g_along) : (hit[1] - 2.0f);

    // Collect facade demolition points (always starting with main point + left/right/upper wall hits)
    struct WallPoint {
        float pos[3];
    };
    std::vector<WallPoint> spots;
    spots.reserve(10);
    spots.push_back({{hit[0] + nx * 0.42f, hit[1] + 0.1f, hit[2] + nz * 0.42f}});
    for (int attempt = 0; attempt < 28 && spots.size() < 8; attempt++) {
        float spread = (Rand01() * 2.0f - 1.0f) * 6.0f;
        float height = (Rand01() * 1.15f - 0.15f) * 5.2f;
        float cand[3] = {hit[0] + tx * spread, hit[1] + height, hit[2] + tz * spread};
        float start[3] = {cand[0] + nx * 1.5f, cand[1], cand[2] + nz * 1.5f};
        float end[3] = {cand[0] - nx * 1.2f, cand[1], cand[2] - nz * 1.2f};
        float along = game::RayHitAlong(ctx, world, start, end);
        if (along > 0.06f && along < 0.94f) {
            float sx = start[0] + (end[0] - start[0]) * along + nx * 0.42f;
            float sy = start[1] + (end[1] - start[1]) * along;
            float sz = start[2] + (end[2] - start[2]) * along + nz * 0.42f;
            spots.push_back({{sx, sy, sz}});
        }
    }

    // Immediate structural breach debris + collapse dust/smoke clouds + lingering native fire/smoke
    game::SpawnBuildingBreach(world, spots[0].pos, n3, 10.5f, 26, ground_y, game::BreachMaterial::Concrete);
    float left_pt[3] = {hit[0] - tx * 2.6f + nx * 0.25f, hit[1] + 0.6f, hit[2] - tz * 2.6f + nz * 0.25f};
    float right_pt[3] = {hit[0] + tx * 2.6f + nx * 0.25f, hit[1] + 1.1f, hit[2] + tz * 2.6f + nz * 0.25f};
    game::SpawnBuildingBreach(world, left_pt, n3, 8.2f, 16, ground_y, game::BreachMaterial::Concrete);
    game::SpawnBuildingBreach(world, right_pt, n3, 8.2f, 16, ground_y, game::BreachMaterial::Concrete);
    QueueNativeBurnSite(world, spots[0].pos, 32.0f);
    QueueNativeBurnSite(world, left_pt, 26.0f);
    QueueNativeBurnSite(world, right_pt, 26.0f);

    // Trigger Black's native destructible building panels/props right behind the facade
    g_chaining_props = true;
    DetonateNearbyProps(ctx, world, hit, 14.0f);
    g_chaining_props = false;

    constexpr uint32_t kFuelTankPreset = 3;
    constexpr uint32_t kTruckPreset = 4;
    SpawnPresetExplosion(ctx, world, owner, spots[0].pos, kFuelTankPreset, 1.55f, true, n3);
    for (size_t i = 1; i < spots.size(); i++) {
        if (g_airstrike_queue.size() >= kMaxAirstrikeQueue) break;
        AirstrikeBomb b;
        b.at = now + std::chrono::milliseconds(int(i) * 145 + int(Rand01() * 55.0f));
        b.world = world;
        b.preset = (i & 1) ? kTruckPreset : kFuelTankPreset;
        b.pos[0] = spots[i].pos[0];
        b.pos[1] = spots[i].pos[1];
        b.pos[2] = spots[i].pos[2];
        b.radius_mult = 1.40f;
        b.force_heavy = true;
        b.snap_ground = false;
        b.has_normal = true;
        b.normal[0] = nx;
        b.normal[1] = 0.0f;
        b.normal[2] = nz;
        g_airstrike_queue.push_back(b);
    }
    LOGI("construction: demolished building facade (%zu blasts + 58 3D slabs) at (%.1f, %.1f, %.1f)",
         spots.size(), hit[0], hit[1], hit[2]);
}

// Realistic Destruction mode: authentic Black-style structural crumbling into concrete/brick/steel rubble
// + dust curtain + triggering nearby destructible props, WITHOUT spawning a forced mega-explosion.
void QueueStructuralShatter(X86Context& ctx, uint32_t world, const float hit[3], const float wall_normal[3]) {
    if (!world) return;
    float nx = wall_normal[0], nz = wall_normal[2];
    float nlen = std::sqrt(nx * nx + nz * nz);
    if (!(nlen > 0.001f)) {
        nx = 0.0f;
        nz = 1.0f;
        nlen = 1.0f;
    }
    nx /= nlen;
    nz /= nlen;
    float tx = -nz, tz = nx;
    float n3[3] = {nx, 0.0f, nz};

    g_destroyed_buildings.push_back({{hit[0], hit[1], hit[2]}, 6.0f * 6.0f});

    float g_from[3] = {hit[0] + nx * 1.2f, hit[1] + 1.5f, hit[2] + nz * 1.2f};
    float g_to[3] = {hit[0] + nx * 1.2f, hit[1] - 24.0f, hit[2] + nz * 1.2f};
    float g_along = game::RayHitAlong(ctx, world, g_from, g_to);
    float ground_y = (g_along < 0.999f) ? (g_from[1] + (g_to[1] - g_from[1]) * g_along) : (hit[1] - 2.0f);

    float center_pt[3] = {hit[0] + nx * 0.35f, hit[1] + 0.1f, hit[2] + nz * 0.35f};
    float left_pt[3] = {hit[0] - tx * 1.8f + nx * 0.25f, hit[1] + 0.4f, hit[2] - tz * 1.8f + nz * 0.25f};
    float right_pt[3] = {hit[0] + tx * 1.8f + nx * 0.25f, hit[1] + 0.7f, hit[2] + tz * 1.8f + nz * 0.25f};
    game::SpawnBuildingBreach(world, center_pt, n3, 8.8f, 24, ground_y, game::BreachMaterial::Concrete);
    game::SpawnBuildingBreach(world, left_pt, n3, 6.2f, 12, ground_y, game::BreachMaterial::Concrete);
    game::SpawnBuildingBreach(world, right_pt, n3, 6.2f, 12, ground_y, game::BreachMaterial::Concrete);

    g_chaining_props = true;
    DetonateNearbyProps(ctx, world, hit, 8.5f);
    g_chaining_props = false;
    LOGI("destruct: shattered structure/object (48 3D rubble pieces, non-explosive) at (%.1f, %.1f, %.1f)",
         hit[0], hit[1], hit[2]);
}

float BuildingFuelHpAt(const float hit[3], bool explosive_mode) {
    int gx = int(std::floor(hit[0] / 8.0f));
    int gy = int(std::floor(hit[1] / 6.0f));
    int gz = int(std::floor(hit[2] / 8.0f));
    uint32_t h = uint32_t(gx * 73856093) ^ uint32_t(gy * 19349663) ^ uint32_t(gz * 83492791);
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    if (!explosive_mode) {
        return 220.0f + float(h % 160u);  // 220..380 structural crumble HP for Realistic Destruction
    }
    return 480.0f + float(h % 260u);  // 480..740 structural fuel HP for Explosive Construction
}

void PruneConstructionSpots(Clock::time_point now) {
    for (size_t i = 0; i < g_construction_spots.size();) {
        if (now - g_construction_spots[i].last > std::chrono::seconds(18)) {
            g_construction_spots.erase(g_construction_spots.begin() + long(i));
            continue;
        }
        i++;
    }
}

void ApplyExplosionStructuralDamage(X86Context& ctx, uint32_t world, uint32_t owner, const float center[3],
                                    float radius, float blast_damage, const float* wall_normal,
                                    bool allow_explosive) {
    if (!world || !(radius > 1.0f) || !(blast_damage > 1.0f)) return;
    auto now = Clock::now();
    PruneConstructionSpots(now);
    float r2 = radius * radius;
    for (size_t i = 0; i < g_construction_spots.size(); i++) {
        ConstructionSpot& s = g_construction_spots[i];
        float dx = s.pos[0] - center[0];
        float dy = s.pos[1] - center[1];
        float dz = s.pos[2] - center[2];
        float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > r2) continue;
        float dist = std::sqrt(d2);
        float falloff = std::clamp(1.0f - dist / (radius * 1.1f), 0.25f, 1.0f);
        s.damage += blast_damage * 0.42f * falloff;
        s.last = now;
        if (s.damage >= s.max_hp && !IsInsideDestroyedBuilding(s.pos)) {
            float at[3] = {s.pos[0], s.pos[1], s.pos[2]};
            float n[3] = {0.0f, 0.0f, 1.0f};
            if (wall_normal) {
                n[0] = wall_normal[0];
                n[1] = 0.0f;
                n[2] = wall_normal[2];
            } else if (dist > 0.2f) {
                n[0] = -dx / dist;
                n[2] = -dz / dist;
            }
            g_construction_spots.erase(g_construction_spots.begin() + long(i));
            if (allow_explosive) QueueConstructionBlast(ctx, world, owner, at, n);
            else QueueStructuralShatter(ctx, world, at, n);
            return;
        }
    }
}

void RegisterDestructibleHit(X86Context& ctx, uint32_t world, uint32_t owner, const float eye[3],
                             float dx, float dy, float dz, const float hit[3],
                             float weapon_dmg, bool explosive_round, bool allow_explosive) {
    if (IsInsideDestroyedBuilding(hit)) return;
    float normal[3] = {};
    if (!DetectBuildingWall(ctx, world, eye, dx, dy, dz, hit, normal)) return;

    auto now = Clock::now();
    PruneConstructionSpots(now);

    float eff_dmg = std::max(14.0f, weapon_dmg);
    if (explosive_round) eff_dmg *= 1.35f;

    constexpr float kClusterR2 = 4.2f * 4.2f;
    for (size_t i = 0; i < g_construction_spots.size(); i++) {
        ConstructionSpot& s = g_construction_spots[i];
        float sx = hit[0] - s.pos[0], sy = hit[1] - s.pos[1], sz = hit[2] - s.pos[2];
        if (sx * sx + sy * sy + sz * sz <= kClusterR2) {
            s.damage += eff_dmg;
            s.hit_count++;
            s.last = now;
            if (s.damage >= s.max_hp) {
                float at[3] = {s.pos[0], s.pos[1], s.pos[2]};
                g_construction_spots.erase(g_construction_spots.begin() + long(i));
                if (allow_explosive) QueueConstructionBlast(ctx, world, owner, at, normal);
                else QueueStructuralShatter(ctx, world, at, normal);
                return;
            }
            float frac = s.damage / std::max(1.0f, s.max_hp);
            int target_stage = allow_explosive
                                   ? ((frac >= 0.68f) ? 2 : (frac >= 0.32f ? 1 : 0))
                                   : ((frac >= 0.25f) ? 1 : 0);
            if (target_stage > s.warn_stage ||
                (target_stage >= 1 && now - s.last_warn_fx >= std::chrono::milliseconds(160))) {
                s.warn_stage = uint8_t(std::max<int>(s.warn_stage, target_stage));
                s.last_warn_fx = now;
                game::SpawnFuelWarningFx(world, hit, normal, allow_explosive ? std::max(1, target_stage) : 1);
            }
            return;
        }
    }

    float hp = BuildingFuelHpAt(hit, allow_explosive);
    if (eff_dmg >= hp) {
        if (allow_explosive) QueueConstructionBlast(ctx, world, owner, hit, normal);
        else QueueStructuralShatter(ctx, world, hit, normal);
        return;
    }
    if (g_construction_spots.size() >= 16) g_construction_spots.erase(g_construction_spots.begin());
    ConstructionSpot created{};
    created.pos[0] = hit[0];
    created.pos[1] = hit[1];
    created.pos[2] = hit[2];
    created.damage = eff_dmg;
    created.max_hp = hp;
    created.hit_count = 1;
    created.last = now;
    float init_frac = eff_dmg / hp;
    created.warn_stage = allow_explosive
                             ? uint8_t(init_frac >= 0.68f ? 2 : (init_frac >= 0.32f ? 1 : 0))
                             : uint8_t(init_frac >= 0.25f ? 1 : 0);
    created.last_warn_fx = now;
    if (created.warn_stage >= 1) {
        game::SpawnFuelWarningFx(world, hit, normal, allow_explosive ? created.warn_stage : 1);
    }
    g_construction_spots.push_back(created);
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
            SpawnPresetExplosion(ctx, world, me, b.pos, b.preset, b.radius_mult, b.force_heavy,
                                 b.has_normal ? b.normal : nullptr);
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

void DetonateNearbyProps(X86Context& ctx, uint32_t world, const float center[3], float radius) {
    if (!IsSafeGuestPtr(world) || g_chaining_props || !(radius > 0.5f)) return;
    g_chaining_props = true;
    PropScanState st;
    st.player_pos = center;
    st.visited.reserve(256);
    WalkSpatialList(world + kWorldSpatialList1, st, 0);
    WalkSpatialList(world + kWorldSpatialList2, st, 0);
    uint32_t node = R32(world + kWorldPropList);
    for (int i = 0; i < 512 && IsSafeGuestPtr(node); i++) {
        st.Consider(node, 0);
        uint32_t next = R32(node + kObjNext);
        if (next == node) break;
        node = next;
    }

    float r2 = radius * radius;
    int triggered = 0;
    for (uint32_t entity : st.visited) {
        if (triggered >= 3) break;
        if (!IsSafeGuestPtr(entity)) continue;
        uint32_t vt = R32(entity);
        if (vt != kVtableExpProp && vt != kVtablePropB && vt != kVtablePropC) continue;
        if (G<uint8_t>(entity + kObjStateA) != 0 && G<uint8_t>(entity + kObjStateB) != 0) continue;
        const float* p = &G<float>(entity + kObjPos);
        if (!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])) continue;
        float dx = p[0] - center[0];
        float dy = p[1] - center[1];
        float dz = p[2] - center[2];
        if (dx * dx + dy * dy + dz * dz > r2) continue;
        // Skip props sitting directly at center so we don't recursively zero-offset re-blast
        if (dx * dx + dy * dy + dz * dz < 0.35f) continue;
        G<uint8_t>(entity + kObjStateA) = 1;
        G<uint8_t>(entity + kObjStateB) = 1;
        float p_copy[3] = {p[0], p[1] + 0.15f, p[2]};
        SpawnRealExplosion(ctx, world, 0, p_copy, 2 /*RPG*/, std::max(radius * 0.65f, 6.0f), 460.0f, 0, 0, 0);
        triggered++;
    }
    g_chaining_props = false;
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
void OnPlayerBulletShot(X86Context& ctx, uint32_t world, uint32_t me, bool allow_bullet_cheats) {
    if (!world || !me || g_spawning_explosion) return;
    bool do_icbm = allow_bullet_cheats && game::Opt().icbm && HoldingGlock(me);
    bool do_bomber = allow_bullet_cheats && !do_icbm && game::Opt().bomber && HoldingPistol(me);
    bool do_airstrike = allow_bullet_cheats && !do_icbm && !do_bomber && game::Opt().airstrike && HoldingPistol(me);
    bool do_exp = allow_bullet_cheats && game::Opt().explosive_bullets;
    bool do_exp_const = game::Opt().explosive_construction;
    bool do_real_dest = game::Opt().realistic_destruction;
    if (!do_icbm && !do_bomber && !do_airstrike && !do_exp && !do_exp_const && !do_real_dest) return;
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
    if (do_exp_const || do_real_dest) {
        uint32_t w = me ? R32(me + kPlayerWeapon) : 0;
        bool is_m203 = false;
        bool is_exp_w = w && weapons::IsExplosiveWeapon(w, is_m203);
        bool alt_round = is_m203 && game::AltFireRecent();
        float wdmg = weapons::WeaponClassDamage(w, alt_round);
        bool exp_round = do_exp || (is_exp_w && (!is_m203 || alt_round));
        RegisterDestructibleHit(ctx, world, me, eye, dx, dy, dz, hit, wdmg, exp_round, do_exp_const);
    }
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
        g_destroyed_buildings.clear();
        g_burn_sites.clear();
        game::ClearBlastFx();
        g_preset_fx_ready = false;
        g_fire_smoke_cache_ready = false;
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
    TickNativeBurnSites(ctx, world);
    struct RayUd {
        X86Context* ctx;
        uint32_t world;
    } ray_ud{&ctx, world};
    game::TickBlastFx(
        world, me,
        [](void* ud, const float* from, const float* to) -> float {
            auto* r = static_cast<RayUd*>(ud);
            return game::RayHitAlong(*r->ctx, r->world, from, to);
        },
        &ray_ud);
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

// Intercept native SpawnExplosion (0x001E0970) so Realistic Destruction cleanly breaches nearby walls/objects
// into 3D concrete/steel rubble + dust without inflating native grenade radius/damage into mega-explosions.
X86_EXTERN_FUNC(__imp__sub_001E0970);
X86_FUNC(sub_001E0970) {
    if (!g_spawning_explosion) {
        uint32_t world = R32(ctx.esp + 0x04);
        uint32_t pos_va = R32(ctx.esp + 0x08);
        auto valid_ptr = [](uint32_t va) {
            return (va >= 0x00010000u && va < 0x20000000u) || (va >= 0x80000000u && va < 0x83FFFF00u);
        };
        bool destruct = game::Opt().realistic_destruction && valid_ptr(world) && valid_ptr(pos_va);
        bool exp_const = game::Opt().explosive_construction && valid_ptr(world) && valid_ptr(pos_va);
        float radius = ctx.xmm[2].f[0];
        float dmg = G<float>(ctx.esp + 0x10);
        float bpos[3] = {};
        if (destruct || exp_const) {
            std::memcpy(bpos, HostPtr(pos_va), sizeof(bpos));
            if (std::isfinite(bpos[0]) && std::isfinite(bpos[1]) && std::isfinite(bpos[2])) {
                if (destruct) {
                    radius = std::clamp(radius * 1.10f, 3.0f, 24.0f);
                    ctx.xmm[2].f[0] = radius;
                    if (std::isfinite(dmg) && dmg > 0.0f) {
                        dmg *= 1.25f;
                        G<float>(ctx.esp + 0x10) = dmg;
                    }
                }
            } else {
                destruct = false;
                exp_const = false;
            }
        }
        game::SetInNativeBlastCall(true);
        __imp__sub_001E0970(ctx, base);
        game::SetInNativeBlastCall(false);
        if (destruct || exp_const) {
            float ground_y = bpos[1] - 0.5f;
            float wall_pt[3] = {}, wall_n[3] = {};
            bool has_wall = false;
            ProbeGroundAndWall(ctx, world, bpos, ground_y, wall_pt, wall_n, has_wall);
            static const float kUpN[3] = {0.0f, 1.0f, 0.0f};
            if (destruct) {
                const float* bp = has_wall ? wall_pt : bpos;
                const float* bn = has_wall ? wall_n : kUpN;
                game::SpawnBuildingBreach(world, bp, bn, radius * 1.05f, 18, ground_y, game::BreachMaterial::Concrete);
                if (!g_chaining_props) {
                    DetonateNearbyProps(ctx, world, bpos, std::max(radius * 0.85f, 6.0f));
                }
            }
            if (exp_const && has_wall && !g_chaining_props) {
                QueueNativeBurnSite(world, wall_pt, 28.0f);
            }
            if (!g_chaining_props) {
                ApplyExplosionStructuralDamage(ctx, world, Player(), bpos, std::max(radius * 0.85f, 6.0f),
                                               std::max(dmg, 180.0f), has_wall ? wall_n : nullptr, exp_const);
            }
        }
        return;
    }
    __imp__sub_001E0970(ctx, base);
}
