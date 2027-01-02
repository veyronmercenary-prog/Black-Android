// 3D world-space explosion particles, upright sprite-sheet animation, 3D PBR volumetric smoke,
// HDR flash/bloom & shockwave rings, molten sparks, long-range ballistic tendrils, and fractured
// PBR building slabs.
#include "game/blast_fx.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

namespace game {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kTwoPi = 6.2831853f;
constexpr float kMaxSpriteFrame = 238.0f;
constexpr size_t kMaxActiveSprites = 2400;
constexpr size_t kMaxActiveJets = 56;
constexpr size_t kMaxActiveDebris = 240;
constexpr size_t kMaxActiveLights = 12;
constexpr size_t kMaxScheduledBursts = 32;

struct SpriteParticle {
    uint32_t world = 0;
    float pos[3] = {};
    float vel[3] = {};
    float gravity = 0.0f;
    float drag = 1.6f;
    float size0 = 1.0f;
    float size1 = 3.0f;
    float rot = 0.0f;
    float rot_vel = 0.0f;
    float frame0 = 0.0f;
    float frame1 = 238.0f;
    float frame_pow = 0.85f;
    float tint[3] = {1.0f, 1.0f, 1.0f};
    float alpha = 1.0f;
    float additive = 0.0f;
    float role = 0.0f;    // 0=sheet, 1=PBR smoke, 2=HDR flash/bloom, 3=shockwave ring, 4=molten spark/ember, 5=debris trail ribbon
    float preset = 1.0f;  // 1..6
    float dir[3] = {0.0f, 1.0f, 0.0f};
    float seed = 1.0f;
    float bounce = 0.0f;
    float ground_y = -1e6f;
    float age = 0.0f;
    float dur = 1.0f;
    bool slow_linger = false;
};

struct FireJet {
    uint32_t world = 0;
    float pos[3] = {};
    float vel[3] = {};
    float gravity = 9.8f;
    float drag = 0.20f;
    float ground_y = -1e6f;
    float size_scale = 1.0f;
    float delay = 0.0f;
    float age = 0.0f;
    float dur = 2.0f;
    float emit_accum = 0.0f;
    float emit_step = 0.020f;
    float intensity = 1.0f;
    uint32_t preset = 2;
    bool heavy_smoke = true;
};

struct DebrisChunk {
    uint32_t world = 0;
    float pos[3] = {};
    float prev_pos[3] = {};
    float vel[3] = {};
    float half_ext[3] = {0.35f, 0.22f, 0.45f};
    float rot[3] = {};
    float rot_vel[3] = {};
    float shade[3] = {0.86f, 0.85f, 0.83f};
    float ground_y = -1e6f;
    float age = 0.0f;
    float dur = 5.5f;
    float hot = 0.0f;
    float seed = 1.0f;
    float trail_dist = 0.0f;
    uint8_t kind = 0;
    uint8_t bounces = 0;
};

struct FlashLight {
    uint32_t world = 0;
    float pos[3] = {};
    float color[3] = {1.0f, 0.65f, 0.25f};
    float radius = 14.0f;
    float peak = 3.5f;
    float age = 0.0f;
    float dur = 0.85f;
    float seed = 1.0f;
};

struct ScheduledBurst {
    uint32_t world = 0;
    float delay = 0.0f;
    float pos[3] = {};
    float radius = 4.0f;
    uint32_t preset = 2;
    float intensity = 1.0f;
    float ground_y = -1e6f;
    bool has_normal = false;
    float normal[3] = {0.0f, 1.0f, 0.0f};
};

std::mutex g_mutex;
std::vector<SpriteParticle> g_sprites;
std::vector<FireJet> g_jets;
std::vector<DebrisChunk> g_debris;
std::vector<FlashLight> g_lights;
std::vector<ScheduledBurst> g_bursts;
Clock::time_point g_last_tick{};
uint32_t g_rng = 0x517CC1B7u;

float Rand01() {
    uint32_t x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x;
    return float(x & 0x00FFFFFFu) / float(0x01000000u);
}

float RandRange(float lo, float hi) { return lo + (hi - lo) * Rand01(); }

void Normalize3(float v[3], const float fallback[3]) {
    float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-4f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    } else {
        v[0] = fallback[0];
        v[1] = fallback[1];
        v[2] = fallback[2];
    }
}

void PushSpriteLocked(const SpriteParticle& p) {
    if (g_sprites.size() >= kMaxActiveSprites) {
        // Strongly protect main upright fireballs (role 0), flashes (2), and shockwaves (3) so a 2nd/3rd blast
        // NEVER wipes out an earlier explosion's primary blast VFX. Rotate excess old smoke/trails/spent sparks first.
        size_t best = 0;
        float best_score = -10.0f;
        for (size_t i = 0; i < g_sprites.size(); i++) {
            const SpriteParticle& s = g_sprites[i];
            float r = s.age / std::max(s.dur, 0.01f);
            float priority_bias = 0.0f;
            if (s.role < 0.5f) priority_bias = s.slow_linger ? -2.2f : -1.1f;
            else if (s.role >= 1.5f && s.role < 2.5f) priority_bias = -1.6f;
            else if (s.role >= 2.5f && s.role < 3.5f) priority_bias = -1.4f;
            else if (s.role >= 4.5f) priority_bias = (s.age < 1.2f) ? -0.65f : 0.75f;
            else if (s.role >= 3.5f && s.role < 4.5f) priority_bias = (s.age < 0.8f) ? -0.25f : 0.45f;
            else priority_bias = (s.age > 2.0f) ? 0.85f : 0.25f;
            if (r + priority_bias > best_score) {
                best_score = r + priority_bias;
                best = i;
            }
        }
        g_sprites.erase(g_sprites.begin() + long(best));
    }
    g_sprites.push_back(p);
}

void PushJetLocked(const FireJet& j) {
    if (g_jets.size() >= kMaxActiveJets) g_jets.erase(g_jets.begin());
    g_jets.push_back(j);
}

void PushDebrisLocked(const DebrisChunk& d) {
    if (g_debris.size() >= kMaxActiveDebris) g_debris.erase(g_debris.begin());
    g_debris.push_back(d);
}

void PushLightLocked(const FlashLight& l) {
    if (g_lights.size() >= kMaxActiveLights) {
        size_t best = 0;
        float best_r = -1.0f;
        for (size_t i = 0; i < g_lights.size(); i++) {
            float r = g_lights[i].age / std::max(g_lights[i].dur, 0.01f);
            if (r > best_r) {
                best_r = r;
                best = i;
            }
        }
        g_lights.erase(g_lights.begin() + long(best));
    }
    g_lights.push_back(l);
}

void OrthonormalBasis(const float n_in[3], float n_out[3], float right[3], float up[3]) {
    float nx = n_in ? n_in[0] : 0.0f;
    float ny = n_in ? n_in[1] : 1.0f;
    float nz = n_in ? n_in[2] : 0.0f;
    float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (nl > 0.001f) {
        nx /= nl;
        ny /= nl;
        nz /= nl;
    } else {
        nx = 0.0f;
        ny = 1.0f;
        nz = 0.0f;
    }
    n_out[0] = nx;
    n_out[1] = ny;
    n_out[2] = nz;

    float ref[3] = {0.0f, 1.0f, 0.0f};
    if (std::fabs(ny) > 0.85f) {
        ref[0] = 0.0f;
        ref[1] = 0.0f;
        ref[2] = 1.0f;
    }
    right[0] = ref[1] * nz - ref[2] * ny;
    right[1] = ref[2] * nx - ref[0] * nz;
    right[2] = ref[0] * ny - ref[1] * nx;
    float rl = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (rl > 0.001f) {
        right[0] /= rl;
        right[1] /= rl;
        right[2] /= rl;
    } else {
        right[0] = 1.0f;
        right[1] = 0.0f;
        right[2] = 0.0f;
    }
    up[0] = ny * right[2] - nz * right[1];
    up[1] = nz * right[0] - nx * right[2];
    up[2] = nx * right[1] - ny * right[0];
}

struct PresetProfile {
    float sheet_scale;
    float sheet_dur;
    float flash_size;
    float flash_dur;
    float shock_size;
    float shock_dur;
    float smoke_scale;
    float smoke_dur;
    float soot;
    float flash_col[3];
    float flame_col[3];
    int lobes;
    int smoke_puffs;
    int sparks;
    int jets;
    float jet_spd_min;
    float jet_spd_max;
    float jet_drag;
    float jet_dur_min;
    float jet_dur_max;
    float vertical_bias;
};

PresetProfile GetPresetProfile(uint32_t preset) {
    // 1 = RPG, 2 = Fuel, 3 = Fuel Tank, 4 = Truck (Tivliz), 5 = Oil Barrel, 6 = Car
    // Compact round fireball silhouette + natural 7-11.5s smoke fade (stops on frame 238, never drags for 1 minute)
    switch (preset) {
        case 1:  // RPG: crisp tactical HE warhead, tight hot flash, compact grey exhaust puff
            return {1.05f, 7.2f, 3.3f, 0.22f, 6.2f, 0.30f, 0.98f, 5.6f, 0.78f,
                    {2.45f, 2.05f, 1.45f}, {1.25f, 1.05f, 0.88f}, 5, 10, 28, 4,
                    16.0f, 26.0f, 0.30f, 1.05f, 1.65f, 1.18f};
        case 2:  // Fuel: rich orange-crimson hydrocarbon fireball, rolling secondary burst
            return {1.26f, 9.2f, 4.1f, 0.28f, 7.8f, 0.36f, 1.16f, 7.2f, 0.64f,
                    {2.35f, 1.55f, 0.72f}, {1.35f, 0.86f, 0.50f}, 7, 13, 34, 6,
                    17.5f, 29.0f, 0.26f, 1.20f, 1.95f, 1.02f};
        case 3:  // Fuel Tank: massive industrial BLEVE round dome + sweeping tendrils
            return {1.46f, 11.5f, 5.1f, 0.34f, 10.6f, 0.44f, 1.38f, 9.2f, 0.58f,
                    {2.65f, 1.92f, 1.05f}, {1.42f, 0.96f, 0.60f}, 8, 16, 44, 8,
                    19.5f, 33.0f, 0.23f, 1.35f, 2.25f, 1.08f};
        case 4:  // Truck (Tivliz): blinding spark shower, tight greasy soot, max tendrils
            return {1.40f, 10.8f, 4.8f, 0.32f, 9.8f, 0.40f, 1.32f, 8.6f, 0.54f,
                    {2.55f, 1.75f, 0.88f}, {1.38f, 0.92f, 0.52f}, 8, 15, 52, 9,
                    19.0f, 32.0f, 0.23f, 1.30f, 2.15f, 1.04f};
        case 5:  // Oil Barrel: pressurized vertical plume with tight billowing smoke
            return {1.16f, 8.8f, 3.7f, 0.26f, 6.8f, 0.32f, 1.08f, 6.8f, 0.56f,
                    {2.30f, 1.60f, 0.74f}, {1.32f, 0.90f, 0.50f}, 6, 12, 32, 5,
                    18.5f, 29.0f, 0.26f, 1.20f, 1.90f, 1.45f};
        case 6:  // Car: compact gasoline pop, brisk embers & warm smoke plume
        default:
            return {1.20f, 8.4f, 3.9f, 0.26f, 7.2f, 0.34f, 1.12f, 6.4f, 0.62f,
                    {2.30f, 1.65f, 0.82f}, {1.30f, 0.92f, 0.54f}, 6, 12, 36, 5,
                    16.5f, 27.0f, 0.28f, 1.10f, 1.75f, 0.94f};
    }
}

void SpawnCoreBlastLocked(uint32_t world, const float pos[3], const float normal[3],
                          float scale, float radius, uint32_t preset, float intensity,
                          float ground_y, bool primary) {
    PresetProfile prof = GetPresetProfile(preset);
    float pf = float(preset);

    // 1. High-output Dynamic 3D Explosion Flash Light (illuminates surrounding Black world geometry, walls, debris & smoke)
    {
        FlashLight lt;
        lt.world = world;
        lt.pos[0] = pos[0];
        lt.pos[1] = pos[1] + scale * 0.72f;
        lt.pos[2] = pos[2];
        lt.color[0] = prof.flash_col[0];
        lt.color[1] = prof.flash_col[1];
        lt.color[2] = prof.flash_col[2];
        lt.radius = std::clamp(radius * 3.4f, 18.0f, 56.0f);
        lt.peak = (primary ? 4.4f : 2.6f) * intensity;
        lt.dur = prof.flash_dur * (primary ? 3.2f : 2.0f);
        lt.seed = RandRange(1.0f, 99.0f);
        PushLightLocked(lt);
    }

    // 2. Dual-Layer HDR Optical Flash & Balanced Core Pulse (role = 2)
    {
        // Inner hot core flash (illuminates cleanly without blinding screen whiteout)
        SpriteParticle coreFlash;
        coreFlash.world = world;
        coreFlash.pos[0] = pos[0];
        coreFlash.pos[1] = pos[1] + scale * 0.36f;
        coreFlash.pos[2] = pos[2];
        coreFlash.vel[1] = 0.35f;
        coreFlash.drag = 4.2f;
        coreFlash.size0 = scale * prof.flash_size * 0.30f;
        coreFlash.size1 = scale * prof.flash_size * 0.58f;
        coreFlash.rot = RandRange(0.0f, kTwoPi);
        coreFlash.tint[0] = prof.flash_col[0] * intensity * 0.72f;
        coreFlash.tint[1] = prof.flash_col[1] * intensity * 0.56f;
        coreFlash.tint[2] = prof.flash_col[2] * intensity * 0.34f;
        coreFlash.alpha = primary ? 0.76f : 0.60f;
        coreFlash.additive = 1.0f;
        coreFlash.role = 2.0f;
        coreFlash.preset = pf;
        coreFlash.seed = RandRange(0.0f, 100.0f);
        coreFlash.dur = prof.flash_dur * 0.42f;
        PushSpriteLocked(coreFlash);

        // Warm compact atmospheric bloom halo
        SpriteParticle halo;
        halo.world = world;
        halo.pos[0] = pos[0];
        halo.pos[1] = pos[1] + scale * 0.40f;
        halo.pos[2] = pos[2];
        halo.vel[1] = 0.28f;
        halo.drag = 3.4f;
        halo.size0 = scale * prof.flash_size * 0.52f;
        halo.size1 = scale * prof.flash_size * 0.86f;
        halo.rot = RandRange(0.0f, kTwoPi);
        halo.tint[0] = prof.flash_col[0] * intensity * 0.42f;
        halo.tint[1] = prof.flash_col[1] * intensity * 0.32f;
        halo.tint[2] = prof.flash_col[2] * intensity * 0.18f;
        halo.alpha = primary ? 0.48f : 0.36f;
        halo.additive = 1.0f;
        halo.role = 2.0f;
        halo.preset = pf;
        halo.seed = RandRange(0.0f, 100.0f);
        halo.dur = prof.flash_dur * 1.05f;
        PushSpriteLocked(halo);
    }

    // 3. Expanding 3D Concussion Shockwave Ring + Ground Dust Compression Wave (role = 3)
    if (primary) {
        static const float kUp[3] = {0.0f, 1.0f, 0.0f};
        SpriteParticle ring;
        ring.world = world;
        ring.pos[0] = pos[0] + (normal ? normal[0] * 0.16f : 0.0f);
        ring.pos[1] = std::max(pos[1], ground_y + 0.18f) + (normal ? normal[1] * 0.16f : 0.0f);
        ring.pos[2] = pos[2] + (normal ? normal[2] * 0.16f : 0.0f);
        ring.size0 = scale * 0.75f;
        ring.size1 = scale * prof.shock_size;
        ring.rot = RandRange(0.0f, kTwoPi);
        if (normal) {
            ring.dir[0] = normal[0];
            ring.dir[1] = normal[1];
            ring.dir[2] = normal[2];
        } else {
            ring.dir[0] = 0.0f;
            ring.dir[1] = 1.0f;
            ring.dir[2] = 0.0f;
        }
        Normalize3(ring.dir, kUp);
        ring.tint[0] = 1.15f;
        ring.tint[1] = 0.85f;
        ring.tint[2] = 0.52f;
        ring.alpha = 0.52f;
        ring.additive = 1.0f;
        ring.role = 3.0f;
        ring.preset = pf;
        ring.seed = RandRange(0.0f, 100.0f);
        ring.dur = prof.shock_dur;
        PushSpriteLocked(ring);

        // Secondary sweeping ground dust shockwave skirt (non-additive dusty pressure wave)
        SpriteParticle dustWave = ring;
        dustWave.pos[1] = ground_y + 0.14f;
        dustWave.dir[0] = 0.0f;
        dustWave.dir[1] = 1.0f;
        dustWave.dir[2] = 0.0f;
        dustWave.size0 = scale * 0.95f;
        dustWave.size1 = scale * prof.shock_size * 1.28f;
        dustWave.tint[0] = 0.85f;
        dustWave.tint[1] = 0.78f;
        dustWave.tint[2] = 0.68f;
        dustWave.alpha = 0.48f;
        dustWave.additive = 0.0f;
        dustWave.dur = prof.shock_dur * 1.75f;
        PushSpriteLocked(dustWave);
    }

    // 4. Upright Crisp Animated Sprite-Sheet Fireballs (role = 0, rot = 0, stays compact & round, two-phase UV decel -> stop at 238 + crisp 7-11.5s fade)
    {
        SpriteParticle main_sheet;
        main_sheet.world = world;
        main_sheet.pos[0] = pos[0];
        main_sheet.pos[1] = pos[1] + scale * 0.62f;
        main_sheet.pos[2] = pos[2];
        main_sheet.vel[1] = scale * 0.48f * prof.vertical_bias;
        main_sheet.gravity = -0.14f;
        main_sheet.drag = 1.45f;
        main_sheet.size0 = scale * prof.sheet_scale * 1.45f;
        main_sheet.size1 = scale * prof.sheet_scale * 2.02f;  // compact round expansion (1.39x instead of 2.33x)
        main_sheet.rot = 0.0f;
        main_sheet.rot_vel = 0.0f;
        main_sheet.frame0 = 0.0f;
        main_sheet.frame1 = kMaxSpriteFrame;
        main_sheet.frame_pow = 0.78f;
        main_sheet.tint[0] = prof.flame_col[0] * intensity;
        main_sheet.tint[1] = prof.flame_col[1] * intensity;
        main_sheet.tint[2] = prof.flame_col[2];
        main_sheet.alpha = 0.96f;
        main_sheet.additive = 0.0f;
        main_sheet.role = 0.0f;
        main_sheet.preset = pf;
        main_sheet.seed = RandRange(0.0f, 100.0f);
        main_sheet.dur = prof.sheet_dur * (primary ? 1.02f : 0.82f);
        main_sheet.slow_linger = true;
        PushSpriteLocked(main_sheet);
    }

    int n_lobes = primary ? prof.lobes : std::max(3, prof.lobes / 2);
    for (int i = 0; i < n_lobes; i++) {
        // Spherical lobe clustering around blast center so explosion always reads as a cohesive round fireball
        float az = (float(i) / float(n_lobes)) * kTwoPi + RandRange(-0.34f, 0.34f);
        float elev = RandRange(-0.22f, 0.95f);
        float ce = std::cos(elev), se = std::sin(elev);
        float rad = scale * RandRange(0.20f, 0.68f);

        SpriteParticle lobe;
        lobe.world = world;
        lobe.pos[0] = pos[0] + std::cos(az) * ce * rad;
        lobe.pos[1] = pos[1] + scale * 0.52f + se * rad * prof.vertical_bias * 0.85f;
        lobe.pos[2] = pos[2] + std::sin(az) * ce * rad;
        float out_spd = scale * RandRange(0.55f, 1.25f);
        lobe.vel[0] = std::cos(az) * ce * out_spd;
        lobe.vel[1] = std::max(0.20f, se * out_spd * 1.1f + 0.35f) * prof.vertical_bias;
        lobe.vel[2] = std::sin(az) * ce * out_spd;
        lobe.gravity = RandRange(-0.18f, -0.09f);
        lobe.drag = RandRange(1.55f, 2.05f);  // high drag freezes round fireball silhouette instead of sprawling wide
        lobe.size0 = scale * prof.sheet_scale * RandRange(0.92f, 1.22f);
        lobe.size1 = lobe.size0 * RandRange(1.26f, 1.48f);
        lobe.rot = 0.0f;
        lobe.rot_vel = 0.0f;
        lobe.frame0 = RandRange(0.0f, 5.0f);
        lobe.frame1 = RandRange(228.0f, kMaxSpriteFrame);
        lobe.frame_pow = RandRange(0.72f, 0.90f);
        lobe.tint[0] = prof.flame_col[0] * intensity;
        lobe.tint[1] = prof.flame_col[1] * intensity;
        lobe.tint[2] = prof.flame_col[2];
        lobe.alpha = 0.90f;
        lobe.additive = 0.0f;
        lobe.role = 0.0f;
        lobe.preset = pf;
        lobe.seed = RandRange(0.0f, 100.0f);
        lobe.dur = prof.sheet_dur * RandRange(0.74f, 1.04f);
        lobe.slow_linger = true;
        PushSpriteLocked(lobe);
    }

    // 5. 3D PBR Lit Volumetric Curl Smoke Plumes & Compact Ground Dust Collar (role = 1)
    int n_smoke = primary ? prof.smoke_puffs : std::max(5, prof.smoke_puffs / 2);
    for (int i = 0; i < n_smoke; i++) {
        float ang = RandRange(0.0f, kTwoPi);
        bool ground_collar = (i < (n_smoke * 2) / 5);
        SpriteParticle sm;
        sm.world = world;
        sm.pos[0] = pos[0] + std::cos(ang) * scale * RandRange(0.18f, ground_collar ? 0.92f : 0.56f);
        sm.pos[1] = (ground_collar ? ground_y + scale * RandRange(0.18f, 0.52f)
                                   : pos[1] + scale * RandRange(0.55f, 1.38f * prof.vertical_bias));
        sm.pos[2] = pos[2] + std::sin(ang) * scale * RandRange(0.18f, ground_collar ? 0.92f : 0.56f);
        sm.vel[0] = std::cos(ang) * scale * (ground_collar ? RandRange(1.5f, 2.9f) : RandRange(0.25f, 0.85f));
        sm.vel[1] = ground_collar ? RandRange(0.22f, 0.72f)
                                  : scale * RandRange(0.75f, 1.55f) * prof.vertical_bias;
        sm.vel[2] = std::sin(ang) * scale * (ground_collar ? RandRange(1.5f, 2.9f) : RandRange(0.25f, 0.85f));
        sm.gravity = ground_collar ? -0.05f : -0.22f;
        sm.drag = ground_collar ? 1.85f : 1.55f;
        sm.size0 = scale * prof.smoke_scale * RandRange(0.90f, 1.32f);
        sm.size1 = sm.size0 * RandRange(1.38f, 1.72f);  // retains crisp rounded smoke ball volume
        sm.rot = RandRange(0.0f, kTwoPi);
        sm.rot_vel = RandRange(-0.32f, 0.32f);
        float soot_factor = (preset == 1) ? 0.48f : (preset == 6 ? 0.40f : 0.34f);
        float shade = std::clamp(prof.soot * soot_factor * RandRange(0.82f, 1.18f), 0.16f, 0.38f);
        if (ground_collar) shade = std::min(shade + 0.10f, 0.46f);  // dark gritty blast dust skirt
        sm.tint[0] = shade * 1.06f;
        sm.tint[1] = shade * 0.97f;
        sm.tint[2] = shade * 0.88f;
        sm.alpha = ground_collar ? 0.72f : 0.84f;
        sm.additive = 0.0f;
        sm.role = 1.0f;
        sm.preset = pf;
        sm.seed = RandRange(0.0f, 100.0f);
        sm.dur = prof.smoke_dur * (ground_collar ? RandRange(0.42f, 0.68f) : RandRange(0.74f, 1.12f));
        PushSpriteLocked(sm);
    }

    // 6. Fast Ballistic Molten Sparks + Slow Rising Floating Thermal Embers (role = 4)
    int n_sparks = primary ? prof.sparks : std::max(10, prof.sparks / 2);
    int n_embers = primary ? std::max(10, prof.sparks / 2) : 4;
    for (int i = 0; i < n_sparks; i++) {
        float az = RandRange(0.0f, kTwoPi);
        float elev = RandRange(0.08f, 1.22f);
        float ce = std::cos(elev), se = std::sin(elev);
        float dir[3] = {std::cos(az) * ce, se, std::sin(az) * ce};
        if (normal && (normal[0] * dir[0] + normal[2] * dir[2] < -0.15f)) {
            dir[0] = normal[0] * 0.65f + dir[0] * 0.35f;
            dir[2] = normal[2] * 0.65f + dir[2] * 0.35f;
            static const float kFallback[3] = {0.0f, 1.0f, 0.0f};
            Normalize3(dir, kFallback);
        }
        float spd = RandRange(14.0f, (preset == 4 || preset == 3) ? 44.0f : 32.0f);
        SpriteParticle sp;
        sp.world = world;
        sp.pos[0] = pos[0] + dir[0] * 0.25f;
        sp.pos[1] = pos[1] + RandRange(0.15f, 0.65f);
        sp.pos[2] = pos[2] + dir[2] * 0.25f;
        sp.vel[0] = dir[0] * spd;
        sp.vel[1] = dir[1] * spd;
        sp.vel[2] = dir[2] * spd;
        sp.dir[0] = dir[0];
        sp.dir[1] = dir[1];
        sp.dir[2] = dir[2];
        sp.gravity = 13.5f;
        sp.drag = 0.72f;
        sp.size0 = RandRange(0.24f, 0.50f);
        sp.size1 = sp.size0 * 0.55f;
        sp.tint[0] = prof.flash_col[0] * 1.18f;
        sp.tint[1] = prof.flash_col[1] * 0.96f;
        sp.tint[2] = prof.flash_col[2] * 0.68f;
        sp.alpha = 0.98f;
        sp.additive = 1.0f;
        sp.role = 4.0f;
        sp.preset = pf;
        sp.bounce = 0.44f;
        sp.ground_y = ground_y;
        sp.seed = RandRange(0.0f, 100.0f);
        sp.dur = RandRange(0.55f, 1.45f);
        PushSpriteLocked(sp);
    }
    for (int i = 0; i < n_embers; i++) {
        float az = RandRange(0.0f, kTwoPi);
        float r_off = scale * RandRange(0.2f, 1.5f);
        SpriteParticle em;
        em.world = world;
        em.pos[0] = pos[0] + std::cos(az) * r_off;
        em.pos[1] = pos[1] + scale * RandRange(0.2f, 1.6f);
        em.pos[2] = pos[2] + std::sin(az) * r_off;
        em.vel[0] = std::cos(az) * RandRange(0.6f, 2.2f);
        em.vel[1] = RandRange(1.4f, 3.8f);
        em.vel[2] = std::sin(az) * RandRange(0.6f, 2.2f);
        em.dir[0] = 0.0f; em.dir[1] = 1.0f; em.dir[2] = 0.0f;
        em.gravity = -0.65f;  // buoyant upward thermal ember drift inside smoke column
        em.drag = 0.55f;
        em.size0 = RandRange(0.14f, 0.28f);
        em.size1 = em.size0 * 0.65f;
        em.tint[0] = 2.6f;
        em.tint[1] = 1.25f;
        em.tint[2] = 0.35f;
        em.alpha = 0.90f;
        em.additive = 1.0f;
        em.role = 4.0f;
        em.preset = pf;
        em.seed = RandRange(0.0f, 100.0f);
        em.dur = RandRange(3.2f, 7.8f);
        PushSpriteLocked(em);
    }
}

void SpawnPyroJetsLocked(uint32_t world, const float pos[3], const float normal[3],
                         float radius, uint32_t preset, float intensity, float ground_y) {
    PresetProfile prof = GetPresetProfile(preset);
    float up_bias[3] = {0.0f, 1.0f, 0.0f};
    if (normal && (normal[0] * normal[0] + normal[2] * normal[2] > 0.25f)) {
        up_bias[0] = normal[0] * 0.58f;
        up_bias[1] = 0.81f;
        up_bias[2] = normal[2] * 0.58f;
        static const float kUp[3] = {0.0f, 1.0f, 0.0f};
        Normalize3(up_bias, kUp);
    }

    float n_norm[3], tangent[3], bitangent[3];
    OrthonormalBasis(up_bias, n_norm, tangent, bitangent);

    float prev_az[12] = {};
    int used_az = 0;
    for (int i = 0; i < prof.jets; i++) {
        // Truly randomized azimuth while avoiding near-duplicate overlaps
        float az = RandRange(0.0f, kTwoPi);
        for (int tries = 0; tries < 8; tries++) {
            bool ok = true;
            for (int p = 0; p < used_az; p++) {
                float diff = std::fabs(std::fmod(az - prev_az[p] + kTwoPi * 1.5f, kTwoPi) - kTwoPi * 0.5f);
                if (diff < 0.42f) {
                    ok = false;
                    break;
                }
            }
            if (ok) break;
            az = RandRange(0.0f, kTwoPi);
        }
        if (used_az < 12) prev_az[used_az++] = az;

        // Mix steep towering plumes with long wide-sweeping ballistic tendril arcs (matching Black + user sketch)
        float tilt_deg = (i == 0 && preset != 5) ? RandRange(5.0f, 22.0f)
                       : (preset == 5)           ? RandRange(6.0f, 34.0f)
                       : (i % 3 == 0)            ? RandRange(16.0f, 38.0f)
                                                 : RandRange(34.0f, 68.0f);
        float tilt = tilt_deg * (3.14159265f / 180.0f);
        float sin_t = std::sin(tilt), cos_t = std::cos(tilt);
        float dir[3];
        for (int k = 0; k < 3; k++) {
            dir[k] = n_norm[k] * cos_t + (tangent[k] * std::cos(az) + bitangent[k] * std::sin(az)) * sin_t;
        }
        float radius_boost = std::clamp(radius * 0.08f, 0.85f, 1.38f);
        float speed = RandRange(prof.jet_spd_min, prof.jet_spd_max) * radius_boost;

        FireJet j;
        j.world = world;
        j.pos[0] = pos[0] + dir[0] * 0.35f;
        j.pos[1] = pos[1] + dir[1] * 0.35f + 0.25f;
        j.pos[2] = pos[2] + dir[2] * 0.35f;
        j.vel[0] = dir[0] * speed;
        j.vel[1] = dir[1] * speed;
        j.vel[2] = dir[2] * speed;
        j.gravity = (preset == 5) ? 8.8f : 10.6f;
        j.drag = prof.jet_drag * RandRange(0.85f, 1.15f);
        j.ground_y = ground_y;
        j.size_scale = std::clamp(radius * 0.14f, 0.65f, 1.65f);
        j.delay = (i == 0) ? 0.0f : RandRange(0.0f, 0.08f);
        j.dur = RandRange(prof.jet_dur_min, prof.jet_dur_max);
        j.emit_step = 0.018f;
        j.intensity = intensity;
        j.preset = preset;
        j.heavy_smoke = (preset != 1);
        PushJetLocked(j);
    }
}

void SpawnDebrisLocked(uint32_t world, const float pos[3], const float normal[3],
                       float radius, uint32_t count, float ground_y, bool building_rubble,
                       BreachMaterial material = BreachMaterial::Concrete) {
    float n_norm[3], right[3], up[3];
    OrthonormalBasis(normal, n_norm, right, up);
    float speed_base = std::clamp(radius * 1.45f, 8.5f, 23.0f);

    for (uint32_t i = 0; i < count; i++) {
        float ang = RandRange(0.0f, kTwoPi);
        float spread = building_rubble ? RandRange(0.22f, 0.96f) : RandRange(0.28f, 0.88f);
        float forward = building_rubble ? RandRange(0.55f, 1.18f) : RandRange(0.45f, 1.05f);
        float dir[3];
        for (int k = 0; k < 3; k++) {
            dir[k] = n_norm[k] * forward + (right[k] * std::cos(ang) + up[k] * std::sin(ang)) * spread;
        }
        if (dir[1] < 0.25f) dir[1] += RandRange(0.35f, 0.78f);
        static const float kUp[3] = {0.0f, 1.0f, 0.0f};
        Normalize3(dir, kUp);

        DebrisChunk ch;
        ch.world = world;
        float spawn_r = building_rubble ? RandRange(0.25f, 2.6f) : RandRange(0.15f, 1.0f);
        ch.pos[0] = pos[0] + (right[0] * std::cos(ang) + up[0] * std::sin(ang)) * spawn_r + n_norm[0] * 0.28f;
        ch.pos[1] = pos[1] + (right[1] * std::cos(ang) + up[1] * std::sin(ang)) * spawn_r * 0.70f + 0.35f;
        ch.pos[2] = pos[2] + (right[2] * std::cos(ang) + up[2] * std::sin(ang)) * spawn_r + n_norm[2] * 0.28f;
        float spd = speed_base * RandRange(0.60f, 1.52f);
        ch.vel[0] = dir[0] * spd;
        ch.vel[1] = dir[1] * spd;
        ch.vel[2] = dir[2] * spd;
        ch.seed = RandRange(1.0f, 999.0f);

        if (building_rubble) {
            if (material == BreachMaterial::Brick && (i % 3 != 0)) {
                ch.kind = 3;  // predominantly brick/masonry rubble
                ch.half_ext[0] = RandRange(0.26f, 0.56f);
                ch.half_ext[1] = RandRange(0.14f, 0.30f);
                ch.half_ext[2] = RandRange(0.22f, 0.48f);
                float tone = RandRange(0.72f, 0.92f);
                ch.shade[0] = tone * 1.06f;
                ch.shade[1] = tone * 0.80f;
                ch.shade[2] = tone * 0.70f;
            } else if (i % 5 == 0) {
                ch.kind = 1;  // structural twisted steel rebar/girder
                ch.half_ext[0] = RandRange(0.62f, 1.25f);
                ch.half_ext[1] = RandRange(0.10f, 0.18f);
                ch.half_ext[2] = RandRange(0.12f, 0.22f);
                float tone = RandRange(0.42f, 0.62f);
                ch.shade[0] = tone * 0.96f;
                ch.shade[1] = tone * 0.95f;
                ch.shade[2] = tone * 0.98f;
            } else if (i % 4 == 0) {
                ch.kind = 3;  // jagged fractured masonry / brick chunk
                ch.half_ext[0] = RandRange(0.28f, 0.62f);
                ch.half_ext[1] = RandRange(0.16f, 0.34f);
                ch.half_ext[2] = RandRange(0.24f, 0.54f);
                float tone = RandRange(0.72f, 0.92f);
                ch.shade[0] = tone * 1.04f;
                ch.shade[1] = tone * 0.88f;
                ch.shade[2] = tone * 0.80f;
            } else {
                ch.kind = 0;  // large architectural wall / concrete slab textured from live level world tex
                ch.half_ext[0] = RandRange(0.36f, 0.86f);
                ch.half_ext[1] = RandRange(0.10f, 0.24f);
                ch.half_ext[2] = RandRange(0.32f, 0.78f);
                float tone = RandRange(0.76f, 0.98f);
                ch.shade[0] = tone;
                ch.shade[1] = tone * 0.98f;
                ch.shade[2] = tone * 0.96f;
            }
            ch.hot = (i < count / 4) ? RandRange(0.35f, 0.85f) : 0.0f;
            ch.dur = RandRange(5.5f, 8.8f);
        } else {
            ch.kind = 2;  // bent metal shrapnel / charred steel plate
            ch.half_ext[0] = RandRange(0.18f, 0.42f);
            ch.half_ext[1] = RandRange(0.04f, 0.11f);
            ch.half_ext[2] = RandRange(0.14f, 0.34f);
            float tone = RandRange(0.45f, 0.72f);
            ch.shade[0] = tone * 1.02f;
            ch.shade[1] = tone * 0.98f;
            ch.shade[2] = tone * 0.96f;
            ch.hot = RandRange(0.40f, 0.95f);
            ch.dur = RandRange(3.2f, 5.4f);
        }
        ch.rot[0] = RandRange(0.0f, kTwoPi);
        ch.rot[1] = RandRange(0.0f, kTwoPi);
        ch.rot[2] = RandRange(0.0f, kTwoPi);
        ch.rot_vel[0] = RandRange(-8.5f, 8.5f);
        ch.rot_vel[1] = RandRange(-8.5f, 8.5f);
        ch.rot_vel[2] = RandRange(-8.5f, 8.5f);
        ch.ground_y = ground_y;
        ch.prev_pos[0] = ch.pos[0];
        ch.prev_pos[1] = ch.pos[1];
        ch.prev_pos[2] = ch.pos[2];
        ch.trail_dist = 0.0f;
        PushDebrisLocked(ch);
    }
}

void EmitJetTrailParticleLocked(const FireJet& j, float u_life) {
    PresetProfile prof = GetPresetProfile(j.preset);
    bool hot_root = (u_life < 0.24f);

    SpriteParticle p;
    p.world = j.world;
    p.pos[0] = j.pos[0] + RandRange(-0.18f, 0.18f);
    p.pos[1] = j.pos[1] + RandRange(-0.18f, 0.18f);
    p.pos[2] = j.pos[2] + RandRange(-0.18f, 0.18f);
    p.vel[0] = j.vel[0] * 0.08f + RandRange(-0.65f, 0.65f);
    p.vel[1] = RandRange(0.55f, 1.65f);
    p.vel[2] = j.vel[2] * 0.08f + RandRange(-0.65f, 0.65f);
    p.gravity = -0.75f;
    p.drag = 1.35f;
    p.rot = 0.0f;      // upright crisp tendrils
    p.rot_vel = 0.0f;
    p.preset = float(j.preset);
    p.seed = RandRange(0.0f, 100.0f);

    if (hot_root) {
        p.role = 0.0f;  // fast jet-root flame transition
        p.size0 = j.size_scale * RandRange(0.62f, 0.98f);
        p.size1 = p.size0 * RandRange(1.30f, 1.62f);
        p.frame0 = RandRange(6.0f, 28.0f);
        p.frame1 = RandRange(195.0f, kMaxSpriteFrame);
        p.frame_pow = 0.80f;
        p.tint[0] = prof.flame_col[0] * j.intensity;
        p.tint[1] = prof.flame_col[1] * j.intensity;
        p.tint[2] = prof.flame_col[2];
        p.alpha = 0.90f;
        p.dur = RandRange(0.85f, 1.45f);
        p.slow_linger = false;
    } else {
        // Long curling PBR-lit 3D smoke plumes along tendril arcs (ragged billowing puffs, compact growth)
        p.role = 1.0f;
        p.size0 = j.size_scale * RandRange(0.56f, 0.98f);
        p.size1 = p.size0 * RandRange(1.55f, 2.25f);
        p.rot = RandRange(0.0f, kTwoPi);
        p.rot_vel = RandRange(-0.85f, 0.85f);
        // Match Black's native exploding smoke tendrils: dark gritty charcoal-soot & scorched warm ash
        float soot_factor = (j.preset == 1) ? 0.44f : (j.preset == 6 ? 0.36f : 0.30f);
        float base = std::clamp(prof.soot * soot_factor * RandRange(0.78f, 1.24f), 0.13f, 0.34f);
        float warmth = std::max(0.0f, 1.0f - u_life * 2.1f);
        p.tint[0] = base * 1.06f + warmth * 0.14f;
        p.tint[1] = base * 0.98f + warmth * 0.06f;
        p.tint[2] = base * 0.90f;
        p.alpha = j.heavy_smoke ? 0.86f : 0.72f;
        p.gravity = -0.26f;
        p.drag = 1.25f;
        p.dur = RandRange(2.8f, 4.9f);
    }
    p.additive = 0.0f;
    PushSpriteLocked(p);
}

void EmitDebrisTrailAtLocked(const DebrisChunk& d, const float trail_pos[3], const float dir_v[3]) {
    // Chaotic HD billowing smoke puff (random jitter, size, spin, turbulent drift) — never a smooth hose
    float base = std::max({d.half_ext[0], d.half_ext[1], d.half_ext[2]});
    float jitter = std::clamp(base * 0.42f, 0.10f, 0.34f);
    SpriteParticle p;
    p.world = d.world;
    p.pos[0] = trail_pos[0] + RandRange(-jitter, jitter);
    p.pos[1] = trail_pos[1] + RandRange(-jitter * 0.8f, jitter);
    p.pos[2] = trail_pos[2] + RandRange(-jitter, jitter);
    float swirl = RandRange(0.0f, kTwoPi);
    float turb = RandRange(0.35f, 1.25f);
    p.vel[0] = d.vel[0] * 0.05f + std::cos(swirl) * turb;
    p.vel[1] = RandRange(0.30f, 1.15f);
    p.vel[2] = d.vel[2] * 0.05f + std::sin(swirl) * turb;
    p.dir[0] = dir_v[0];
    p.dir[1] = dir_v[1];
    p.dir[2] = dir_v[2];
    p.gravity = -0.28f;
    p.drag = RandRange(1.25f, 1.95f);
    p.size0 = std::clamp(base * RandRange(0.75f, 1.55f), 0.28f, 1.18f);
    p.size1 = p.size0 * RandRange(1.65f, 2.35f);
    p.rot = RandRange(0.0f, kTwoPi);
    p.rot_vel = RandRange(-1.85f, 1.85f);
    p.role = 5.0f;  // dedicated HD chaotic billowing gunpowder dust/soot puff texture
    p.preset = 2.0f;
    p.seed = RandRange(0.0f, 100.0f);
    // Mix dark gunpowder soot (charcoal), cordite ash, and scorched dark earth blast dust
    float pick = Rand01();
    float tr, tg, tb;
    if (pick < 0.42f) {
        float v = RandRange(0.12f, 0.20f);
        tr = v * 1.02f; tg = v * 0.96f; tb = v * 0.92f;
    } else if (pick < 0.78f) {
        float v = RandRange(0.18f, 0.28f);
        tr = v * 1.06f; tg = v * 0.96f; tb = v * 0.86f;
    } else {
        float v = RandRange(0.24f, 0.36f);
        tr = v * 1.12f; tg = v * 0.95f; tb = v * 0.76f;
    }
    if (d.hot > 0.25f) {
        float glow = (d.hot - 0.25f) * 0.20f;
        tr += glow;
        tg += glow * 0.42f;
    }
    p.tint[0] = tr;
    p.tint[1] = tg;
    p.tint[2] = tb;
    p.alpha = RandRange(0.68f, 0.92f);
    p.additive = 0.0f;
    p.dur = RandRange(1.45f, 2.65f);
    PushSpriteLocked(p);
}

void DetonatePresetVisualLocked(uint32_t world, const float pos[3], const float normal[3],
                                float radius, uint32_t preset, float intensity, float ground_y) {
    float scale = std::clamp(radius * 0.34f, 1.15f, 5.4f);
    SpawnCoreBlastLocked(world, pos, normal, scale, radius, preset, intensity, ground_y, true);
    SpawnPyroJetsLocked(world, pos, normal, radius, preset, intensity, ground_y);

    uint32_t shrapnel = (preset == 4) ? 14 : (preset == 3 ? 12 : (preset == 5 || preset == 6 ? 8 : 5));
    SpawnDebrisLocked(world, pos, normal, radius, shrapnel, ground_y, false);
}

}  // namespace

void SpawnBlastFx(uint32_t world, const float pos[3], float radius, uint32_t preset,
                  float intensity, const float normal[3], float ground_y) {
    if (!world || preset == 0 || preset > 6) return;
    if (!pos || !std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    float r = std::clamp(radius, 2.0f, 36.0f);
    float inten = std::clamp(intensity, 0.5f, 2.2f);
    float gy = (ground_y > -1e6f && std::isfinite(ground_y)) ? ground_y : (pos[1] - 0.55f);

    std::lock_guard<std::mutex> lock(g_mutex);
    DetonatePresetVisualLocked(world, pos, normal, r, preset, inten, gy);

    auto add_burst = [&](float delay, float ox, float oy, float oz, uint32_t p, float sc) {
        if (g_bursts.size() >= kMaxScheduledBursts) return;
        ScheduledBurst b;
        b.world = world;
        b.delay = delay;
        b.pos[0] = pos[0] + ox;
        b.pos[1] = pos[1] + oy;
        b.pos[2] = pos[2] + oz;
        b.radius = r * sc;
        b.preset = p;
        b.intensity = inten;
        b.ground_y = gy;
        if (normal) {
            b.has_normal = true;
            std::memcpy(b.normal, normal, sizeof(b.normal));
        }
        g_bursts.push_back(b);
    };

    if (preset == 2) {
        add_burst(0.14f, RandRange(-1.4f, 1.4f), 0.75f, RandRange(-1.4f, 1.4f), 2, 0.80f);
    } else if (preset == 3) {
        add_burst(0.13f, RandRange(1.2f, 2.4f), 0.65f, RandRange(-1.1f, 1.1f), 2, 0.84f);
        add_burst(0.30f, RandRange(-2.2f, -1.1f), 1.45f, RandRange(-1.1f, 1.1f), 3, 0.80f);
    } else if (preset == 4) {
        add_burst(0.15f, RandRange(1.5f, 2.8f), 0.55f, RandRange(-1.4f, 1.4f), 2, 0.86f);
        add_burst(0.34f, RandRange(-2.6f, -1.4f), 1.0f, RandRange(-1.4f, 1.4f), 6, 0.84f);
        add_burst(0.56f, RandRange(-0.9f, 0.9f), 1.95f, RandRange(-0.9f, 0.9f), 3, 0.86f);
    }
}

void SpawnFuelWarningFx(uint32_t world, const float pos[3], const float normal[3], int stage) {
    if (!world || !pos || !std::isfinite(pos[0])) return;
    float n_out[3], right[3], up[3];
    OrthonormalBasis(normal, n_out, right, up);

    std::lock_guard<std::mutex> lock(g_mutex);
    int sp_n = (stage >= 2) ? 14 : 7;
    for (int i = 0; i < sp_n; i++) {
        float dir[3] = {
            n_out[0] * RandRange(0.5f, 1.1f) + right[0] * RandRange(-0.55f, 0.55f),
            n_out[1] * 0.4f + RandRange(0.05f, 0.65f),
            n_out[2] * RandRange(0.5f, 1.1f) + right[2] * RandRange(-0.55f, 0.55f),
        };
        static const float kUp[3] = {0.0f, 1.0f, 0.0f};
        Normalize3(dir, kUp);
        float spd = RandRange(6.0f, stage >= 2 ? 15.0f : 11.0f);
        SpriteParticle sp;
        sp.world = world;
        sp.pos[0] = pos[0] + n_out[0] * 0.14f;
        sp.pos[1] = pos[1];
        sp.pos[2] = pos[2] + n_out[2] * 0.14f;
        sp.vel[0] = dir[0] * spd;
        sp.vel[1] = dir[1] * spd;
        sp.vel[2] = dir[2] * spd;
        sp.dir[0] = dir[0];
        sp.dir[1] = dir[1];
        sp.dir[2] = dir[2];
        sp.gravity = 12.0f;
        sp.drag = 1.1f;
        sp.size0 = 0.22f;
        sp.size1 = 0.12f;
        sp.tint[0] = 2.6f;
        sp.tint[1] = (stage >= 2) ? 1.45f : 1.95f;
        sp.tint[2] = 0.55f;
        sp.alpha = 0.95f;
        sp.additive = 1.0f;
        sp.role = 4.0f;
        sp.preset = 2.0f;
        sp.seed = RandRange(0.0f, 100.0f);
        sp.dur = RandRange(0.28f, 0.55f);
        PushSpriteLocked(sp);
    }

    int puffs = (stage >= 2) ? 4 : 2;
    for (int i = 0; i < puffs; i++) {
        SpriteParticle sm;
        sm.world = world;
        sm.pos[0] = pos[0] + n_out[0] * 0.22f + right[0] * RandRange(-0.25f, 0.25f);
        sm.pos[1] = pos[1] + RandRange(-0.15f, 0.25f);
        sm.pos[2] = pos[2] + n_out[2] * 0.22f + right[2] * RandRange(-0.25f, 0.25f);
        sm.vel[0] = n_out[0] * RandRange(2.4f, 4.8f);
        sm.vel[1] = RandRange(1.2f, 2.8f);
        sm.vel[2] = n_out[2] * RandRange(2.4f, 4.8f);
        sm.gravity = -0.95f;
        sm.drag = 1.6f;
        if (stage >= 2 && i < 2) {
            // Pressurized leaking flame jet
            sm.role = 0.0f;
            sm.size0 = 0.65f;
            sm.size1 = 1.75f;
            sm.frame0 = RandRange(8.0f, 24.0f);
            sm.frame1 = RandRange(140.0f, 210.0f);
            sm.frame_pow = 0.85f;
            sm.tint[0] = 1.45f;
            sm.tint[1] = 0.88f;
            sm.tint[2] = 0.48f;
            sm.alpha = 0.88f;
            sm.dur = RandRange(0.45f, 0.78f);
        } else {
            // Black/grey pressurized fuel vapor hiss
            sm.role = 1.0f;
            sm.size0 = 0.55f;
            sm.size1 = 1.95f;
            float soot = (stage >= 2) ? 0.26f : 0.44f;
            sm.tint[0] = soot;
            sm.tint[1] = soot * 0.96f;
            sm.tint[2] = soot * 0.94f;
            sm.alpha = 0.72f;
            sm.dur = RandRange(0.95f, 1.55f);
        }
        sm.preset = 2.0f;
        sm.seed = RandRange(0.0f, 100.0f);
        PushSpriteLocked(sm);
    }
}

void SpawnBuildingBreach(uint32_t world, const float pos[3], const float normal[3], float radius,
                         uint32_t debris_count, float ground_y, BreachMaterial material) {
    if (!world || !pos) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    float gy = (ground_y > -1e6f && std::isfinite(ground_y)) ? ground_y : (pos[1] - 1.5f);
    BreachMaterial eff_mat = (material == BreachMaterial::Auto) ? BreachMaterial::Concrete : material;

    std::lock_guard<std::mutex> lock(g_mutex);
    if (debris_count > 0) {
        SpawnDebrisLocked(world, pos, normal, radius, std::min(debris_count, 36u), gy, true, eff_mat);
    }

    // Thick structural collapse dust & lingering scorch smoke curtain
    float n_out[3], right[3], up[3];
    OrthonormalBasis(normal, n_out, right, up);
    int curtain = 6;
    for (int i = 0; i < curtain; i++) {
        float off = (float(i) / float(std::max(1, curtain - 1)) - 0.5f) * 3.8f;
        SpriteParticle dust;
        dust.world = world;
        dust.pos[0] = pos[0] + right[0] * off + n_out[0] * 0.35f;
        dust.pos[1] = std::max(gy + 0.5f, pos[1] + RandRange(-0.4f, 1.6f));
        dust.pos[2] = pos[2] + right[2] * off + n_out[2] * 0.35f;
        dust.vel[0] = n_out[0] * RandRange(1.4f, 3.8f) + right[0] * RandRange(-0.8f, 0.8f);
        dust.vel[1] = RandRange(0.45f, 1.85f);
        dust.vel[2] = n_out[2] * RandRange(1.4f, 3.8f) + right[2] * RandRange(-0.8f, 0.8f);
        dust.gravity = -0.35f;
        dust.drag = 1.45f;
        dust.size0 = RandRange(1.6f, 2.6f);
        dust.size1 = RandRange(3.8f, 5.8f);
        float c = RandRange(0.44f, 0.68f);
        dust.tint[0] = c * 1.02f;
        dust.tint[1] = c * 0.98f;
        dust.tint[2] = c * 0.92f;
        dust.alpha = 0.72f;
        dust.role = 1.0f;
        dust.preset = 3.0f;
        dust.seed = RandRange(0.0f, 100.0f);
        dust.dur = RandRange(2.4f, 4.4f);
        PushSpriteLocked(dust);
    }
}

void ClearBlastFx() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_sprites.clear();
    g_jets.clear();
    g_debris.clear();
    g_lights.clear();
    g_bursts.clear();
}

void TickBlastFx(uint32_t world, uint32_t me, float (*ray_hit)(void*, const float*, const float*), void* ud) {
    (void)me;
    (void)ray_hit;
    (void)ud;
    auto now = Clock::now();
    std::lock_guard<std::mutex> lock(g_mutex);

    float dt = 1.0f / 60.0f;
    if (g_last_tick.time_since_epoch().count() != 0) {
        dt = std::clamp(std::chrono::duration<float>(now - g_last_tick).count(), 0.001f, 0.05f);
    }
    g_last_tick = now;

    // 1. Trigger staggered rolling bursts
    for (size_t i = 0; i < g_bursts.size();) {
        ScheduledBurst& b = g_bursts[i];
        if (b.world != world) {
            g_bursts.erase(g_bursts.begin() + long(i));
            continue;
        }
        b.delay -= dt;
        if (b.delay <= 0.0f) {
            float scale = std::clamp(b.radius * 0.31f, 1.05f, 4.4f);
            SpawnCoreBlastLocked(b.world, b.pos, b.has_normal ? b.normal : nullptr,
                                 scale, b.radius, b.preset, b.intensity, b.ground_y, false);
            g_bursts.erase(g_bursts.begin() + long(i));
            continue;
        }
        i++;
    }

    // 2. Step dynamic blast lights
    for (size_t i = 0; i < g_lights.size();) {
        FlashLight& lt = g_lights[i];
        lt.age += dt;
        if (lt.world != world || lt.age >= lt.dur) {
            g_lights.erase(g_lights.begin() + long(i));
            continue;
        }
        i++;
    }

    // 3. Step ballistic pyrotechnic fire/smoke tendrils ("sulur asap")
    for (size_t i = 0; i < g_jets.size();) {
        FireJet& j = g_jets[i];
        if (j.world != world) {
            g_jets.erase(g_jets.begin() + long(i));
            continue;
        }
        if (j.delay > 0.0f) {
            j.delay -= dt;
            i++;
            continue;
        }
        j.age += dt;
        if (j.age >= j.dur) {
            g_jets.erase(g_jets.begin() + long(i));
            continue;
        }
        float damp = std::exp(-j.drag * dt);
        j.vel[0] *= damp;
        j.vel[1] = j.vel[1] * damp - j.gravity * dt;
        j.vel[2] *= damp;
        j.pos[0] += j.vel[0] * dt;
        j.pos[1] += j.vel[1] * dt;
        j.pos[2] += j.vel[2] * dt;
        if (j.pos[1] < j.ground_y) {
            j.pos[1] = j.ground_y;
            j.vel[1] = std::fabs(j.vel[1]) * 0.28f;
            j.vel[0] *= 0.72f;
            j.vel[2] *= 0.72f;
        }
        j.emit_accum += dt;
        int safety = 0;
        while (j.emit_accum >= j.emit_step && safety < 3) {
            j.emit_accum -= j.emit_step;
            EmitJetTrailParticleLocked(j, j.age / j.dur);
            safety++;
        }
        i++;
    }

    // 4. Step 3D sprite particles (and bounce hot sparks)
    for (size_t i = 0; i < g_sprites.size();) {
        SpriteParticle& p = g_sprites[i];
        p.age += dt;
        if (p.world != world || p.age >= p.dur) {
            g_sprites.erase(g_sprites.begin() + long(i));
            continue;
        }
        float damp = std::exp(-p.drag * dt);
        p.vel[0] *= damp;
        p.vel[1] = p.vel[1] * damp - p.gravity * dt;
        p.vel[2] *= damp;
        p.pos[0] += p.vel[0] * dt;
        p.pos[1] += p.vel[1] * dt;
        p.pos[2] += p.vel[2] * dt;
        if (p.bounce > 0.0f && p.pos[1] < p.ground_y + 0.04f) {
            p.pos[1] = p.ground_y + 0.04f;
            if (p.vel[1] < -0.5f) {
                p.vel[1] = -p.vel[1] * p.bounce;
                p.vel[0] *= 0.72f;
                p.vel[2] *= 0.72f;
            }
        }
        if (p.role > 3.5f && p.role < 4.5f) {
            p.dir[0] = p.vel[0];
            p.dir[1] = p.vel[1];
            p.dir[2] = p.vel[2];
            static const float kUp[3] = {0.0f, 1.0f, 0.0f};
            Normalize3(p.dir, kUp);
        }
        p.rot += p.rot_vel * dt;
        i++;
    }

    // 5. Step concrete/brick rubble & rebar debris
    for (size_t i = 0; i < g_debris.size();) {
        DebrisChunk& d = g_debris[i];
        d.age += dt;
        if (d.world != world || d.age >= d.dur) {
            g_debris.erase(g_debris.begin() + long(i));
            continue;
        }
        d.prev_pos[0] = d.pos[0];
        d.prev_pos[1] = d.pos[1];
        d.prev_pos[2] = d.pos[2];
        d.hot = std::max(0.0f, d.hot - dt * 0.25f);

        d.vel[1] -= 15.2f * dt;
        d.pos[0] += d.vel[0] * dt;
        d.pos[1] += d.vel[1] * dt;
        d.pos[2] += d.vel[2] * dt;
        d.rot[0] += d.rot_vel[0] * dt;
        d.rot[1] += d.rot_vel[1] * dt;
        d.rot[2] += d.rot_vel[2] * dt;

        float floor_h = d.ground_y + d.half_ext[1] * 0.70f;
        if (d.pos[1] < floor_h) {
            d.pos[1] = floor_h;
            if (d.vel[1] < -2.0f && d.bounces < 3) {
                d.vel[1] = -d.vel[1] * 0.34f;
                d.vel[0] *= 0.62f;
                d.vel[2] *= 0.62f;
                d.rot_vel[0] *= 0.45f;
                d.rot_vel[1] *= 0.45f;
                d.rot_vel[2] *= 0.45f;
                d.bounces++;
                float dir_b[3] = {d.vel[0], d.vel[1], d.vel[2]};
                static const float kUpB[3] = {0.0f, 1.0f, 0.0f};
                Normalize3(dir_b, kUpB);
                EmitDebrisTrailAtLocked(d, d.pos, dir_b);
            } else {
                d.vel[1] = 0.0f;
                float damp_f = std::exp(-6.0f * dt);
                d.vel[0] *= damp_f;
                d.vel[2] *= damp_f;
                d.rot_vel[0] *= damp_f;
                d.rot_vel[1] *= damp_f;
                d.rot_vel[2] *= damp_f;
            }
        }

        float dir_v[3] = {d.vel[0], d.vel[1], d.vel[2]};
        static const float kUp[3] = {0.0f, 1.0f, 0.0f};
        Normalize3(dir_v, kUp);
        float speed2 = d.vel[0] * d.vel[0] + d.vel[1] * d.vel[1] + d.vel[2] * d.vel[2];
        float dx = d.pos[0] - d.prev_pos[0];
        float dy = d.pos[1] - d.prev_pos[1];
        float dz = d.pos[2] - d.prev_pos[2];
        float step_dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (speed2 > 6.5f && step_dist > 1e-4f) {
            d.trail_dist += step_dist;
            constexpr float kStepSpacing = 0.34f;
            int emitted = 0;
            while (d.trail_dist >= kStepSpacing && emitted < 6) {
                d.trail_dist -= kStepSpacing;
                float t = std::clamp(1.0f - (d.trail_dist / std::max(step_dist, 1e-4f)), 0.0f, 1.0f);
                float ipos[3] = {
                    d.prev_pos[0] + dx * t,
                    d.prev_pos[1] + dy * t,
                    d.prev_pos[2] + dz * t,
                };
                EmitDebrisTrailAtLocked(d, ipos, dir_v);
                emitted++;
            }
        }
        i++;
    }
}

bool BuildBlastRenderData(const float view[16], BlastDrawBatch& out) {
    out.sprites.clear();
    out.debris.clear();
    out.lights.clear();

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sprites.empty() && g_jets.empty() && g_debris.empty() && g_lights.empty()) return false;

    // 1. Export brightest active dynamic explosion flash lights (up to 4)
    if (!g_lights.empty()) {
        std::vector<BlastLight> sorted_lights;
        sorted_lights.reserve(g_lights.size());
        for (const FlashLight& lt : g_lights) {
            float u = std::clamp(lt.age / std::max(lt.dur, 0.01f), 0.0f, 1.0f);
            float rise = std::min(1.0f, 0.72f + (lt.age / 0.020f) * 0.28f);
            float decay = std::pow(1.0f - u, 1.65f);
            float flicker = 0.90f + 0.10f * std::sin(lt.age * 46.0f + lt.seed);
            float inten = lt.peak * rise * decay * flicker;
            if (inten <= 0.03f) continue;
            BlastLight bl;
            std::memcpy(bl.pos, lt.pos, sizeof(bl.pos));
            bl.radius = lt.radius * (0.80f + 0.20f * rise);
            std::memcpy(bl.color, lt.color, sizeof(bl.color));
            bl.intensity = inten;
            sorted_lights.push_back(bl);
        }
        std::sort(sorted_lights.begin(), sorted_lights.end(),
                  [](const BlastLight& a, const BlastLight& b) { return a.intensity > b.intensity; });
        if (sorted_lights.size() > kMaxBlastLights) sorted_lights.resize(kMaxBlastLights);
        out.lights = std::move(sorted_lights);
    }

    // 2. Copy 3D PBR debris chunks
    out.debris.reserve(g_debris.size());
    for (const DebrisChunk& d : g_debris) {
        float u = std::clamp(d.age / std::max(d.dur, 0.01f), 0.0f, 1.0f);
        float fade = (u < 0.78f) ? 1.0f : std::clamp((1.0f - u) / 0.22f, 0.0f, 1.0f);
        if (fade <= 0.02f) continue;
        BlastDebrisInstance di;
        std::memcpy(di.pos, d.pos, sizeof(di.pos));
        std::memcpy(di.half_ext, d.half_ext, sizeof(di.half_ext));
        std::memcpy(di.rot, d.rot, sizeof(di.rot));
        std::memcpy(di.shade, d.shade, sizeof(di.shade));
        di.alpha = fade;
        di.hot = d.hot;
        di.seed = d.seed;
        di.kind = d.kind;
        out.debris.push_back(di);
    }

    // 3. Copy 3D sprites + glowing jet tips, then sort back-to-front in current view space
    out.sprites.reserve(g_sprites.size() + g_jets.size());
    auto view_depth = [&](const float p[3]) -> float {
        return p[0] * view[2] + p[1] * view[6] + p[2] * view[10] + view[14];
    };

    for (const SpriteParticle& p : g_sprites) {
        float z = view_depth(p.pos);
        if (z < -p.size1) continue;
        float u = std::clamp(p.age / std::max(p.dur, 0.01f), 0.0f, 1.0f);
        float fade_in = (p.role >= 1.5f) ? std::min(1.0f, u / 0.025f) : std::min(1.0f, p.age / 0.07f);

        float alpha = 0.0f;
        float grow = 0.0f;
        float frame = u;
        float cool = 1.0f;

        if (p.role < 0.5f && p.slow_linger) {
            // Crisp two-phase UV animation:
            // Phase 1 (0 .. 1.05s): brisk fireball eruption (frame0 -> 106)
            // Phase 2 (1.05s .. 3.4s): cubic ease-out deceleration across smoke frames -> STOP at frame1 (~238)
            // Phase 3 (3.4s .. dur ~7-11.5s): held briefly on final frame 238, fading smoothly without dragging on
            float fire_end = std::min(1.05f, p.dur * 0.14f);
            float smoke_end = std::min(3.40f, p.dur * 0.42f);
            float smoke_frame = std::min(106.0f, p.frame0 + (p.frame1 - p.frame0) * 0.445f);
            if (p.age <= fire_end) {
                float t_f = std::clamp(p.age / std::max(fire_end, 0.05f), 0.0f, 1.0f);
                frame = p.frame0 + (smoke_frame - p.frame0) * std::pow(t_f, 0.84f);
            } else if (p.age <= smoke_end) {
                float t_s = std::clamp((p.age - fire_end) / std::max(smoke_end - fire_end, 0.1f), 0.0f, 1.0f);
                float ease = 1.0f - std::pow(1.0f - t_s, 2.5f);
                frame = smoke_frame + (p.frame1 - smoke_frame) * ease;
            } else {
                frame = p.frame1;
            }
            frame = std::clamp(frame, 0.0f, kMaxSpriteFrame);

            float fade_start = std::min(1.85f, p.dur * 0.24f);
            float fade_u = (p.age <= fade_start) ? 0.0f
                                                 : std::clamp((p.age - fade_start) / std::max(p.dur - fade_start, 0.5f), 0.0f, 1.0f);
            float fade_out = std::pow(1.0f - fade_u, 1.55f);
            alpha = std::clamp(p.alpha * fade_in * fade_out, 0.0f, 1.0f);
            grow = 1.0f - std::exp(-u * 6.2f);
            cool = std::clamp(1.0f - std::min(1.0f, p.age / 3.8f) * 0.14f, 0.86f, 1.0f);
        } else {
            float fade_pow = (p.role >= 2.5f && p.role < 3.5f) ? 1.15f
                           : (p.additive > 0.5f ? 1.45f : (p.role >= 4.5f ? 1.40f : 1.65f));
            float fade_out = 1.0f - std::pow(u, fade_pow);
            alpha = std::clamp(p.alpha * fade_in * fade_out, 0.0f, 1.0f);
            grow = (p.role >= 2.5f && p.role < 3.5f) ? (1.0f - std::pow(1.0f - u, 2.2f))
                 : (p.role > 0.5f && p.role < 1.5f)  ? (1.0f - std::exp(-u * 5.0f))
                                                     : (1.0f - (1.0f - u) * (1.0f - u));
            if (p.role < 0.5f) {
                float fu = std::pow(u, p.frame_pow);
                frame = std::clamp(p.frame0 + (p.frame1 - p.frame0) * fu, 0.0f, kMaxSpriteFrame);
                cool = std::clamp(1.0f - u * 0.22f, 0.78f, 1.0f);
            }
        }
        if (alpha <= 0.005f) continue;

        BlastSpriteInstance si{};
        si.pos[0] = p.pos[0];
        si.pos[1] = p.pos[1];
        si.pos[2] = p.pos[2];
        si.size = p.size0 + (p.size1 - p.size0) * grow;
        si.rot = (p.role < 0.5f) ? 0.0f : p.rot;
        si.frame = frame;
        si.alpha = alpha;
        si.additive = p.additive;
        si.role = p.role;
        si.preset = p.preset;
        std::memcpy(si.dir, p.dir, sizeof(si.dir));
        si.tint[0] = p.tint[0] * cool;
        si.tint[1] = p.tint[1] * (p.role < 0.5f ? cool : 1.0f);
        si.tint[2] = p.tint[2] * (p.role < 0.5f ? cool : 1.0f);
        si.seed = p.seed;
        si.view_z = z;
        out.sprites.push_back(si);
    }

    // Glowing fiery head on active ballistic tendrils
    for (const FireJet& j : g_jets) {
        if (j.delay > 0.0f) continue;
        float u = std::clamp(j.age / std::max(j.dur, 0.01f), 0.0f, 1.0f);
        if (u > 0.68f) continue;
        float z = view_depth(j.pos);
        if (z < -1.0f) continue;
        BlastSpriteInstance tip{};
        tip.pos[0] = j.pos[0];
        tip.pos[1] = j.pos[1];
        tip.pos[2] = j.pos[2];
        tip.size = j.size_scale * 1.15f * (1.0f - u * 0.45f);
        tip.rot = 0.0f;
        tip.frame = 6.0f + u * 64.0f;
        tip.alpha = (1.0f - u / 0.68f) * 0.90f;
        tip.additive = 1.0f;
        tip.role = 0.0f;
        tip.preset = float(j.preset);
        tip.dir[0] = 0.0f; tip.dir[1] = 1.0f; tip.dir[2] = 0.0f;
        tip.tint[0] = 2.1f * j.intensity;
        tip.tint[1] = 1.25f * j.intensity;
        tip.tint[2] = 0.55f;
        tip.seed = u * 13.0f;
        tip.view_z = z;
        out.sprites.push_back(tip);
    }

    // Priority-bucketed budget selection so overlapping explosions NEVER lose their main fireballs (role 0)
    // or optical flashes/shockwaves (roles 2/3) to excess smoke or spark debris.
    if (out.sprites.size() > kMaxSpriteDraws) {
        std::vector<BlastSpriteInstance> primary_b, smoke_b, fx_b;
        primary_b.reserve(out.sprites.size());
        smoke_b.reserve(out.sprites.size());
        fx_b.reserve(out.sprites.size());
        for (const BlastSpriteInstance& s : out.sprites) {
            if (s.role < 0.5f || (s.role >= 1.5f && s.role < 3.5f)) primary_b.push_back(s);
            else if (s.role < 1.5f) smoke_b.push_back(s);
            else fx_b.push_back(s);
        }
        auto pick_even = [](const std::vector<BlastSpriteInstance>& src, size_t max_n,
                            std::vector<BlastSpriteInstance>& dst) {
            if (src.size() <= max_n) {
                dst.insert(dst.end(), src.begin(), src.end());
                return;
            }
            if (max_n == 0) return;
            for (size_t i = 0; i < max_n; i++) {
                dst.push_back(src[(i * src.size()) / max_n]);
            }
        };
        std::vector<BlastSpriteInstance> kept;
        kept.reserve(kMaxSpriteDraws);
        pick_even(primary_b, kMaxSpriteDraws, kept);
        size_t rem = (kMaxSpriteDraws > kept.size()) ? (kMaxSpriteDraws - kept.size()) : 0;
        size_t smoke_cap = std::min(smoke_b.size(), rem * 55 / 100);
        size_t fx_cap = std::min(fx_b.size(), rem - smoke_cap);
        if (smoke_cap + fx_cap < rem) {
            smoke_cap = std::min(smoke_b.size(), rem - fx_cap);
        }
        pick_even(smoke_b, smoke_cap, kept);
        pick_even(fx_b, fx_cap, kept);
        out.sprites = std::move(kept);
    }
    std::sort(out.sprites.begin(), out.sprites.end(),
              [](const BlastSpriteInstance& a, const BlastSpriteInstance& b) { return a.view_z > b.view_z; });
    if (out.debris.size() > kMaxDebrisDraws) out.debris.resize(kMaxDebrisDraws);

    return !out.sprites.empty() || !out.debris.empty();
}

}  // namespace game
