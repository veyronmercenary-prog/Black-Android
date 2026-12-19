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
#include "kernel/memory.h"
#include "xdk/hle.h"

using namespace kernel;
using namespace layout;

namespace game {
bool IsEnemy(uint32_t who);  // esp.cpp
void EnemyHit(uint32_t victim, uint32_t attacker, float health_before, bool enemy);  // esp.cpp: ENEMY HEALTH BAR
float RayHitAlong(X86Context& ctx, uint32_t world, const float* eye, const float* to);  // esp.cpp
std::vector<uint32_t> EnemiesNear(const float center[3], float radius, uint32_t exclude);  // esp.cpp
}  // namespace game

X86_EXTERN_FUNC(__imp__sub_001E8830);

namespace {

using Clock = std::chrono::steady_clock;

// character: the player is the one in the world container, its kind 2
constexpr uint32_t kCharPosition = 0xA0;   // float[3], feet, Y up
constexpr uint32_t kCharKind = 0xC4;
constexpr uint32_t kCharGrenades = 0x286;  // uint16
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

bool g_invulnerable;  // the flag is ours, cleared when god mode goes off
bool g_in_splash;     // re-entrancy guard for explosive bullet splash hits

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
}  // namespace game

// The player's update, a frame (ecx the player, its class's own): god mode fills the health and holds the flag
// its damage calls test; speed boost amplifies horizontal movement; grenade no-cooldown repeats throws while held
X86_EXTERN_FUNC(__imp__sub_001E5FA0);
X86_FUNC(sub_001E5FA0) {
    uint32_t me = ctx.ecx;
    uint32_t world = R32(kWorld);
    if (world != g_grenade_world) {
        g_grenade_ready = false;
        g_grenade_world = world;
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
    if (game::Opt().grenade_no_cooldown && g_grenade_held.load(std::memory_order_relaxed) && g_grenade_ready &&
        world == g_grenade_world && !R32(me + kCharDying) && !g_replaying_grenade) {
        auto now = Clock::now();
        if (now - g_grenade_last >= kGrenadeInterval) {
            g_grenade_last = now;
            uint16_t kept = G<uint16_t>(me + kCharGrenades);
            uint32_t count = std::clamp(game::Opt().grenade_count, 1u, 10u);
            ReplayGrenades(base, me, count);
            G<uint16_t>(me + kCharGrenades) = std::max<uint16_t>(kept, 1);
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
    bool do_splash = !g_in_splash && game::Opt().explosive_bullets && me && attacker == me && victim && victim != me;
    X86Context saved_ctx{};
    uint8_t saved_stack[0x20] = {};
    float blast_pos[3] = {};
    if (do_splash) {
        saved_ctx = ctx;
        std::memcpy(saved_stack, HostPtr(ctx.esp), sizeof(saved_stack));
        std::memcpy(blast_pos, &G<float>(victim + kCharPosition), sizeof(blast_pos));
    }
    Doomed doomed = Doom(victim, attacker);
    __imp__sub_001E74B0(ctx, base);
    Spare(doomed);
    if (!was_dead) game::EnemyHit(victim, attacker, health_before, enemy);
    if (!do_splash) return;
    float radius = float(std::clamp(game::Opt().explosive_radius, 2u, 12u));
    auto nearby = game::EnemiesNear(blast_pos, radius, victim);
    if (nearby.empty()) return;
    static const uint32_t splash_buf = mem::AllocSystem(0x4000, 16);
    if (!splash_buf) return;
    g_in_splash = true;
    for (uint32_t foe : nearby) {
        if (foe == me || R32(foe + kCharDying)) continue;
        bool foe_enemy = game::IsEnemy(foe);
        float foe_hp = G<float>(foe + kCharHealth);
        Doomed foe_doomed = Doom(foe, attacker);
        X86Context blast = saved_ctx;
        uint32_t sp = splash_buf + 0x3E00;
        std::memcpy(HostPtr(sp), saved_stack, sizeof(saved_stack));
        blast.esp = sp;
        blast.ecx = foe;
        __imp__sub_001E74B0(blast, base);
        Spare(foe_doomed);
        game::EnemyHit(foe, attacker, foe_hp, foe_enemy);
    }
    g_in_splash = false;
}

// A character's animation event (64-bit hash, then a pointer to the character): the throw takes a grenade
// (0x1E8934), the cheat puts the player's back, learns the throw event hash, and replays extra grenades
X86_FUNC(sub_001E8830) {
    uint32_t who = R32(ctx.esp + 0xC);
    uint32_t me = who ? R32(who) : 0;
    bool is_player = me && me == Player();
    bool keep = (game::Opt().infinite_grenades || game::Opt().grenade_no_cooldown) && is_player;
    uint16_t grenades_before = is_player ? G<uint16_t>(me + kCharGrenades) : 0;
    X86Context saved_ctx{};
    uint32_t ret = 0, hash_lo = 0, hash_hi = 0;
    if (is_player && !g_replaying_grenade) {
        saved_ctx = ctx;
        ret = R32(ctx.esp + 0x0);
        hash_lo = R32(ctx.esp + 0x4);
        hash_hi = R32(ctx.esp + 0x8);
    }
    __imp__sub_001E8830(ctx, base);
    if (!is_player || g_replaying_grenade) return;
    bool threw = G<uint16_t>(me + kCharGrenades) < grenades_before;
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
        if (count > 1) ReplayGrenades(base, me, count - 1);
        if (!keep) G<uint16_t>(me + kCharGrenades) = after_first;
    }
    if (keep && G<uint16_t>(me + kCharGrenades) < grenades_before) {
        G<uint16_t>(me + kCharGrenades) = grenades_before;
    }
}
