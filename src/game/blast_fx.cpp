// 3D world-space explosion particles, pyrotechnic fire/smoke jets, tumbling building slabs, and breach craters.
#include "game/blast_fx.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include "kernel/memory.h"
#include "xdk/hle.h"

namespace game {
namespace {

using Clock = std::chrono::steady_clock;

constexpr float kTwoPi = 6.2831853f;
constexpr float kMaxSpriteFrame = 238.0f;
constexpr size_t kMaxActiveSprites = 512;
constexpr size_t kMaxActiveJets = 48;
constexpr size_t kMaxActiveDebris = 160;
constexpr size_t kMaxActiveCraters = 32;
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
    float frame1 = 180.0f;
    float tint[3] = {1.0f, 1.0f, 1.0f};
    float alpha = 1.0f;
    float additive = 0.0f;
    float age = 0.0f;
    float dur = 1.0f;
};

struct FireJet {
    uint32_t world = 0;
    float pos[3] = {};
    float vel[3] = {};
    float gravity = 12.0f;
    float drag = 0.55f;
    float ground_y = -1e6f;
    float size_scale = 1.0f;
    float age = 0.0f;
    float dur = 1.1f;
    float emit_accum = 0.0f;
    float emit_step = 0.036f;
    float intensity = 1.0f;
    bool heavy_smoke = false;
};

struct DebrisChunk {
    uint32_t world = 0;
    float pos[3] = {};
    float vel[3] = {};
    float half_ext[3] = {0.35f, 0.22f, 0.45f};
    float rot[3] = {};
    float rot_vel[3] = {};
    float shade[3] = {0.42f, 0.40f, 0.37f};
    float ground_y = -1e6f;
    float age = 0.0f;
    float dur = 4.5f;
    float hot = 0.0f;
    float smoke_accum = 0.0f;
    uint8_t bounces = 0;
};

struct BreachCrater {
    uint32_t world = 0;
    float pos[3] = {};
    float right[3] = {1.0f, 0.0f, 0.0f};
    float up[3] = {0.0f, 1.0f, 0.0f};
    float radius = 2.4f;
    float age = 0.0f;
    float dur = 24.0f;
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
};

std::mutex g_mutex;
std::vector<SpriteParticle> g_sprites;
std::vector<FireJet> g_jets;
std::vector<DebrisChunk> g_debris;
std::vector<BreachCrater> g_craters;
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

void PushSpriteLocked(const SpriteParticle& p) {
    if (g_sprites.size() >= kMaxActiveSprites) {
        // Evict the oldest nearly-finished particle first
        size_t best = 0;
        float best_ratio = -1.0f;
        for (size_t i = 0; i < g_sprites.size(); i++) {
            float r = g_sprites[i].age / std::max(g_sprites[i].dur, 0.01f);
            if (r > best_ratio) {
                best_ratio = r;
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

void PushCraterLocked(const BreachCrater& c) {
    if (g_craters.size() >= kMaxActiveCraters) g_craters.erase(g_craters.begin());
    g_craters.push_back(c);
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
    // right = normalize(cross(ref, n))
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
    // up = cross(n, right)
    up[0] = ny * right[2] - nz * right[1];
    up[1] = nz * right[0] - nx * right[2];
    up[2] = nx * right[1] - ny * right[0];
}

void SpawnCoreFireballLocked(uint32_t world, const float pos[3], float scale, uint32_t preset, float intensity) {
    // 1. Blinding ignition core flash (additive, quick punchy burst)
    {
        SpriteParticle flash;
        flash.world = world;
        flash.pos[0] = pos[0];
        flash.pos[1] = pos[1] + scale * 0.25f;
        flash.pos[2] = pos[2];
        flash.vel[1] = 0.6f;
        flash.drag = 3.5f;
        flash.size0 = scale * 1.45f;
        flash.size1 = scale * 2.85f;
        flash.rot = RandRange(0.0f, kTwoPi);
        flash.rot_vel = RandRange(-0.8f, 0.8f);
        flash.frame0 = RandRange(2.0f, 10.0f);
        flash.frame1 = RandRange(48.0f, 68.0f);
        flash.tint[0] = 1.45f * intensity;
        flash.tint[1] = 1.25f * intensity;
        flash.tint[2] = 0.92f * intensity;
        flash.alpha = 0.95f;
        flash.additive = 1.0f;
        flash.dur = (preset == 1) ? 0.22f : (preset == 3 || preset == 4 ? 0.36f : 0.28f);
        PushSpriteLocked(flash);
    }

    // 2. Multi-layered 3D fireball lobes distributed in world XYZ (looks volumetric from all angles!)
    int num_lobes = (preset == 3 || preset == 4) ? 10 : (preset == 2 || preset == 6 ? 8 : 6);
    float fire_dur = (preset == 3 || preset == 4) ? 1.55f : (preset == 2 ? 1.35f : (preset == 1 ? 0.78f : 1.08f));
    for (int i = 0; i < num_lobes; i++) {
        float ang = (float(i) / float(num_lobes)) * kTwoPi + RandRange(-0.35f, 0.35f);
        float rad = scale * RandRange(0.18f, (preset == 3 || preset == 4) ? 0.88f : 0.62f);
        float yoff = scale * RandRange(0.05f, (preset == 5) ? 0.95f : 0.68f);

        // Dark orange/soot outer volumetric cloud (non-additive premultiplied alpha)
        SpriteParticle body;
        body.world = world;
        body.pos[0] = pos[0] + std::cos(ang) * rad;
        body.pos[1] = pos[1] + yoff;
        body.pos[2] = pos[2] + std::sin(ang) * rad;
        body.vel[0] = std::cos(ang) * scale * RandRange(0.65f, 1.55f);
        body.vel[1] = scale * RandRange(0.85f, (preset == 5) ? 2.45f : 1.75f);
        body.vel[2] = std::sin(ang) * scale * RandRange(0.65f, 1.55f);
        body.gravity = -1.8f;  // buoyant heat rise
        body.drag = 1.95f;
        body.size0 = scale * RandRange(1.05f, 1.55f);
        body.size1 = scale * RandRange(2.15f, 3.05f);
        body.rot = RandRange(0.0f, kTwoPi);
        body.rot_vel = RandRange(-0.9f, 0.9f);
        body.frame0 = RandRange(28.0f, 52.0f);
        body.frame1 = RandRange(168.0f, 224.0f);
        body.tint[0] = 1.15f * intensity;
        body.tint[1] = 0.86f * intensity;
        body.tint[2] = 0.65f;
        body.alpha = 0.88f;
        body.additive = 0.0f;
        body.dur = fire_dur * RandRange(0.82f, 1.25f);
        PushSpriteLocked(body);

        // Inner incandescent fire heart for every other lobe (glows through the dark cloud in 3D!)
        if ((i & 1) == 0) {
            SpriteParticle glow = body;
            glow.pos[0] = pos[0] + std::cos(ang) * rad * 0.55f;
            glow.pos[1] = pos[1] + yoff * 0.72f;
            glow.pos[2] = pos[2] + std::sin(ang) * rad * 0.55f;
            glow.size0 *= 0.88f;
            glow.size1 *= 0.82f;
            glow.frame0 = RandRange(12.0f, 34.0f);
            glow.frame1 = RandRange(88.0f, 128.0f);
            glow.tint[0] = 1.38f * intensity;
            glow.tint[1] = (preset == 4) ? 0.78f * intensity : 0.95f * intensity;
            glow.tint[2] = 0.45f;
            glow.alpha = 0.78f;
            glow.additive = 1.0f;
            glow.dur = fire_dur * RandRange(0.48f, 0.75f);
            PushSpriteLocked(glow);
        }
    }

    // 3. Expanding 3D ground dust / blast wave ring + rising dark smoke column
    int num_smoke = (preset == 3 || preset == 4) ? 14 : (preset == 2 || preset == 5 || preset == 6 ? 10 : 7);
    float smoke_dur = (preset == 3 || preset == 4) ? 3.85f : (preset == 2 || preset == 5 || preset == 6 ? 2.85f : 1.75f);
    for (int i = 0; i < num_smoke; i++) {
        float ang = RandRange(0.0f, kTwoPi);
        bool ground_ring = (i < num_smoke / 2);
        SpriteParticle sm;
        sm.world = world;
        sm.pos[0] = pos[0] + std::cos(ang) * scale * RandRange(0.15f, ground_ring ? 0.85f : 0.45f);
        sm.pos[1] = pos[1] + scale * (ground_ring ? RandRange(0.08f, 0.35f) : RandRange(0.55f, 1.35f));
        sm.pos[2] = pos[2] + std::sin(ang) * scale * RandRange(0.15f, ground_ring ? 0.85f : 0.45f);
        sm.vel[0] = std::cos(ang) * scale * (ground_ring ? RandRange(1.6f, 3.1f) : RandRange(0.35f, 1.15f));
        sm.vel[1] = ground_ring ? RandRange(0.35f, 1.1f) : scale * RandRange(1.15f, (preset == 5) ? 2.75f : 2.15f);
        sm.vel[2] = std::sin(ang) * scale * (ground_ring ? RandRange(1.6f, 3.1f) : RandRange(0.35f, 1.15f));
        sm.gravity = ground_ring ? -0.45f : -1.15f;
        sm.drag = ground_ring ? 2.45f : 1.15f;
        sm.size0 = scale * RandRange(0.95f, 1.45f);
        sm.size1 = scale * RandRange(2.45f, 3.80f);
        sm.rot = RandRange(0.0f, kTwoPi);
        sm.rot_vel = RandRange(-0.55f, 0.55f);
        sm.frame0 = RandRange(128.0f, 162.0f);
        sm.frame1 = RandRange(215.0f, kMaxSpriteFrame);
        float soot = RandRange(0.42f, 0.68f);
        sm.tint[0] = soot;
        sm.tint[1] = soot * 0.94f;
        sm.tint[2] = soot * 0.88f;
        sm.alpha = (preset == 1) ? 0.66f : 0.84f;
        sm.additive = 0.0f;
        sm.dur = smoke_dur * RandRange(0.75f, 1.25f);
        PushSpriteLocked(sm);
    }
}

void SpawnPyroJetsLocked(uint32_t world, const float pos[3], const float normal[3],
                         float radius, uint32_t preset, float intensity, float ground_y) {
    int count = (preset == 4) ? 7 : (preset == 3 ? 6 : (preset == 2 || preset == 6 ? 4 : 3));
    float up_bias[3] = {0.0f, 1.0f, 0.0f};
    if (normal && (normal[0] * normal[0] + normal[2] * normal[2] > 0.25f)) {
        // Horizontal wall blast: spray jets outward away from wall and upward
        up_bias[0] = normal[0] * 0.65f;
        up_bias[1] = 0.76f;
        up_bias[2] = normal[2] * 0.65f;
        float ul = std::sqrt(up_bias[0] * up_bias[0] + up_bias[1] * up_bias[1] + up_bias[2] * up_bias[2]);
        up_bias[0] /= ul;
        up_bias[1] /= ul;
        up_bias[2] /= ul;
    }

    float n_norm[3], tangent[3], bitangent[3];
    OrthonormalBasis(up_bias, n_norm, tangent, bitangent);

    for (int i = 0; i < count; i++) {
        float az = (float(i) / float(count)) * kTwoPi + RandRange(-0.28f, 0.28f);
        // i == 0 shoots near the central spire (tall column), others arc outward cleanly like Black's jets
        float tilt_deg = (i == 0 && preset != 5) ? RandRange(4.0f, 16.0f)
                       : (preset == 5) ? RandRange(6.0f, 24.0f)
                       : RandRange(28.0f, 62.0f);
        float tilt = tilt_deg * (3.14159265f / 180.0f);
        float sin_t = std::sin(tilt), cos_t = std::cos(tilt);
        float dir[3];
        for (int k = 0; k < 3; k++) {
            dir[k] = n_norm[k] * cos_t + (tangent[k] * std::cos(az) + bitangent[k] * std::sin(az)) * sin_t;
        }
        float speed = std::clamp(radius * RandRange(1.55f, 2.55f), 8.5f, 22.0f);
        if (preset == 3 || preset == 4) speed *= 1.18f;
        if (preset == 5) speed *= 1.12f;

        FireJet j;
        j.world = world;
        j.pos[0] = pos[0] + dir[0] * 0.25f;
        j.pos[1] = pos[1] + dir[1] * 0.25f + 0.15f;
        j.pos[2] = pos[2] + dir[2] * 0.25f;
        j.vel[0] = dir[0] * speed;
        j.vel[1] = dir[1] * speed;
        j.vel[2] = dir[2] * speed;
        j.gravity = (preset == 5) ? 9.5f : 12.8f;
        j.drag = 0.52f;
        j.ground_y = ground_y;
        j.size_scale = std::clamp(radius * 0.16f, 0.55f, 1.55f);
        j.dur = (preset == 3 || preset == 4) ? RandRange(0.95f, 1.45f) : RandRange(0.65f, 1.05f);
        j.emit_step = 0.036f;
        j.intensity = intensity;
        j.heavy_smoke = (preset >= 2);
        PushJetLocked(j);
    }
}

void SpawnDebrisLocked(uint32_t world, const float pos[3], const float normal[3],
                       float radius, uint32_t count, float ground_y, bool building_rubble) {
    float n_norm[3], right[3], up[3];
    OrthonormalBasis(normal, n_norm, right, up);
    float speed_base = std::clamp(radius * 1.45f, 7.5f, 21.0f);

    for (uint32_t i = 0; i < count; i++) {
        float ang = RandRange(0.0f, kTwoPi);
        float spread = building_rubble ? RandRange(0.18f, 0.92f) : RandRange(0.25f, 0.85f);
        float forward = building_rubble ? RandRange(0.55f, 1.15f) : RandRange(0.45f, 1.05f);
        float dir[3];
        for (int k = 0; k < 3; k++) {
            dir[k] = n_norm[k] * forward + (right[k] * std::cos(ang) + up[k] * std::sin(ang)) * spread;
        }
        if (dir[1] < 0.25f) dir[1] += RandRange(0.32f, 0.72f);  // lift into visible ballistic arc
        float dl = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (dl > 0.001f) { dir[0] /= dl; dir[1] /= dl; dir[2] /= dl; }

        DebrisChunk ch;
        ch.world = world;
        float spawn_r = building_rubble ? RandRange(0.2f, 2.2f) : RandRange(0.1f, 0.9f);
        ch.pos[0] = pos[0] + (right[0] * std::cos(ang) + up[0] * std::sin(ang)) * spawn_r + n_norm[0] * 0.25f;
        ch.pos[1] = pos[1] + (right[1] * std::cos(ang) + up[1] * std::sin(ang)) * spawn_r * 0.65f + 0.3f;
        ch.pos[2] = pos[2] + (right[2] * std::cos(ang) + up[2] * std::sin(ang)) * spawn_r + n_norm[2] * 0.25f;
        float spd = speed_base * RandRange(0.62f, 1.48f);
        ch.vel[0] = dir[0] * spd;
        ch.vel[1] = dir[1] * spd;
        ch.vel[2] = dir[2] * spd;

        if (building_rubble) {
            // Massive broken concrete/brick slabs (0.45m..1.8m wide!)
            bool beam = (i % 4 == 0);
            if (beam) {
                ch.half_ext[0] = RandRange(0.55f, 1.15f);
                ch.half_ext[1] = RandRange(0.12f, 0.24f);
                ch.half_ext[2] = RandRange(0.14f, 0.28f);
            } else {
                ch.half_ext[0] = RandRange(0.32f, 0.78f);
                ch.half_ext[1] = RandRange(0.14f, 0.36f);
                ch.half_ext[2] = RandRange(0.28f, 0.68f);
            }
            float tone = RandRange(0.32f, 0.56f);
            if (i % 5 == 0) {
                // Dark red/brown brick slab
                ch.shade[0] = tone * 1.18f;
                ch.shade[1] = tone * 0.74f;
                ch.shade[2] = tone * 0.62f;
            } else {
                // Cracked concrete & rebar soot
                ch.shade[0] = tone;
                ch.shade[1] = tone * 0.96f;
                ch.shade[2] = tone * 0.90f;
            }
            ch.hot = (i < count / 3) ? RandRange(0.45f, 0.95f) : 0.0f;
            ch.dur = RandRange(5.2f, 8.2f);
        } else {
            // Vehicle / barrel / RPG shrapnel fragments
            ch.half_ext[0] = RandRange(0.16f, 0.38f);
            ch.half_ext[1] = RandRange(0.05f, 0.14f);
            ch.half_ext[2] = RandRange(0.12f, 0.32f);
            float tone = RandRange(0.16f, 0.32f);
            ch.shade[0] = tone * 1.05f;
            ch.shade[1] = tone;
            ch.shade[2] = tone * 0.95f;
            ch.hot = RandRange(0.35f, 0.85f);
            ch.dur = RandRange(2.8f, 4.8f);
        }
        ch.rot[0] = RandRange(0.0f, kTwoPi);
        ch.rot[1] = RandRange(0.0f, kTwoPi);
        ch.rot[2] = RandRange(0.0f, kTwoPi);
        ch.rot_vel[0] = RandRange(-8.5f, 8.5f);
        ch.rot_vel[1] = RandRange(-8.5f, 8.5f);
        ch.rot_vel[2] = RandRange(-8.5f, 8.5f);
        ch.ground_y = ground_y;
        PushDebrisLocked(ch);
    }
}

void EmitJetTrailParticleLocked(const FireJet& j, float u_life) {
    SpriteParticle p;
    p.world = j.world;
    p.pos[0] = j.pos[0] + RandRange(-0.14f, 0.14f);
    p.pos[1] = j.pos[1] + RandRange(-0.14f, 0.14f);
    p.pos[2] = j.pos[2] + RandRange(-0.14f, 0.14f);
    p.vel[0] = j.vel[0] * 0.12f + RandRange(-0.45f, 0.45f);
    p.vel[1] = RandRange(0.45f, 1.35f);
    p.vel[2] = j.vel[2] * 0.12f + RandRange(-0.45f, 0.45f);
    p.gravity = -0.85f;
    p.drag = 1.9f;
    bool hot_root = (u_life < 0.34f);
    p.size0 = j.size_scale * (hot_root ? RandRange(0.75f, 1.15f) : RandRange(0.65f, 1.10f));
    p.size1 = j.size_scale * (hot_root ? RandRange(1.75f, 2.55f) : RandRange(1.85f, 2.95f));
    p.rot = RandRange(0.0f, kTwoPi);
    p.rot_vel = RandRange(-1.2f, 1.2f);
    if (hot_root) {
        p.frame0 = RandRange(35.0f, 65.0f);
        p.frame1 = RandRange(145.0f, 215.0f);
        p.tint[0] = 1.25f * j.intensity;
        p.tint[1] = 0.85f * j.intensity;
        p.tint[2] = 0.55f;
        p.alpha = 0.86f;
        p.dur = RandRange(0.75f, 1.35f);
    } else {
        p.frame0 = RandRange(145.0f, 178.0f);
        p.frame1 = RandRange(214.0f, kMaxSpriteFrame);
        float c = RandRange(0.32f, 0.58f);
        p.tint[0] = c + (1.0f - u_life) * 0.25f;
        p.tint[1] = c + (1.0f - u_life) * 0.10f;
        p.tint[2] = c * 0.92f;
        p.alpha = j.heavy_smoke ? 0.84f : 0.72f;
        p.dur = RandRange(1.35f, 2.35f);
    }
    p.additive = 0.0f;
    PushSpriteLocked(p);
}

void EmitDebrisTrailLocked(const DebrisChunk& d) {
    SpriteParticle p;
    p.world = d.world;
    p.pos[0] = d.pos[0];
    p.pos[1] = d.pos[1];
    p.pos[2] = d.pos[2];
    p.vel[1] = RandRange(0.3f, 0.9f);
    p.gravity = -0.6f;
    p.drag = 2.0f;
    float base = std::max({d.half_ext[0], d.half_ext[1], d.half_ext[2]});
    p.size0 = std::clamp(base * 1.45f, 0.45f, 1.65f);
    p.size1 = p.size0 * 2.55f;
    p.rot = RandRange(0.0f, kTwoPi);
    p.rot_vel = RandRange(-0.9f, 0.9f);
    if (d.hot > 0.35f) {
        p.frame0 = RandRange(85.0f, 125.0f);
        p.frame1 = RandRange(205.0f, kMaxSpriteFrame);
        p.tint[0] = 0.85f;
        p.tint[1] = 0.58f;
        p.tint[2] = 0.45f;
    } else {
        p.frame0 = RandRange(158.0f, 182.0f);
        p.frame1 = RandRange(218.0f, kMaxSpriteFrame);
        float c = RandRange(0.46f, 0.65f);
        p.tint[0] = c;
        p.tint[1] = c * 0.96f;
        p.tint[2] = c * 0.92f;
    }
    p.alpha = 0.68f;
    p.additive = 0.0f;
    p.dur = RandRange(0.85f, 1.55f);
    PushSpriteLocked(p);
}

void DetonatePresetVisualLocked(uint32_t world, const float pos[3], const float normal[3],
                                float radius, uint32_t preset, float intensity, float ground_y) {
    float scale = std::clamp(radius * 0.34f, 1.15f, 5.2f);
    SpawnCoreFireballLocked(world, pos, scale, preset, intensity);
    SpawnPyroJetsLocked(world, pos, normal, radius, preset, intensity, ground_y);

    // Preset-appropriate debris shrapnel (Fuel Tank, Truck, Barrel, Car throw crisp flying chunks)
    uint32_t shrapnel = (preset == 4) ? 10 : (preset == 3 ? 8 : (preset == 5 || preset == 6 ? 6 : 3));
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

    // Staggered rolling secondary bursts for Fuel (2), Fuel Tank (3), Truck (4)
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
        g_bursts.push_back(b);
    };

    if (preset == 2) {
        add_burst(0.14f, RandRange(-1.2f, 1.2f), 0.7f, RandRange(-1.2f, 1.2f), 2, 0.80f);
    } else if (preset == 3) {
        add_burst(0.14f, RandRange(1.1f, 2.1f), 0.6f, RandRange(-1.0f, 1.0f), 2, 0.82f);
        add_burst(0.32f, RandRange(-2.0f, -1.0f), 1.3f, RandRange(-1.0f, 1.0f), 3, 0.78f);
    } else if (preset == 4) {
        add_burst(0.15f, RandRange(1.4f, 2.5f), 0.5f, RandRange(-1.2f, 1.2f), 2, 0.85f);
        add_burst(0.34f, RandRange(-2.4f, -1.3f), 0.9f, RandRange(-1.2f, 1.2f), 6, 0.82f);
        add_burst(0.58f, RandRange(-0.8f, 0.8f), 1.8f, RandRange(-0.8f, 0.8f), 3, 0.85f);
    }
}

void SpawnBuildingBreach(uint32_t world, const float pos[3], const float normal[3], float radius,
                         uint32_t debris_count, float ground_y, bool spawn_crater) {
    if (!world || !pos) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    float gy = (ground_y > -1e6f && std::isfinite(ground_y)) ? ground_y : (pos[1] - 1.5f);

    std::lock_guard<std::mutex> lock(g_mutex);
    if (spawn_crater) {
        float n_out[3], r_vec[3], u_vec[3];
        OrthonormalBasis(normal, n_out, r_vec, u_vec);
        BreachCrater c;
        c.world = world;
        // Offset 0.08m outward from wall surface along normal so depth-tested scar sits cleanly over facade
        c.pos[0] = pos[0] + n_out[0] * 0.08f;
        c.pos[1] = pos[1] + n_out[1] * 0.08f;
        c.pos[2] = pos[2] + n_out[2] * 0.08f;
        std::memcpy(c.right, r_vec, sizeof(c.right));
        std::memcpy(c.up, u_vec, sizeof(c.up));
        c.radius = std::clamp(radius * 0.42f, 1.35f, 4.4f);
        c.dur = 26.0f;
        c.seed = RandRange(1.0f, 99.0f);
        PushCraterLocked(c);
    }
    if (debris_count > 0) {
        SpawnDebrisLocked(world, pos, normal, radius, std::min(debris_count, 32u), gy, true);
    }
}

void ClearBlastFx() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_sprites.clear();
    g_jets.clear();
    g_debris.clear();
    g_craters.clear();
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
            float scale = std::clamp(b.radius * 0.30f, 1.0f, 4.2f);
            SpawnCoreFireballLocked(b.world, b.pos, scale, b.preset, b.intensity);
            g_bursts.erase(g_bursts.begin() + long(i));
            continue;
        }
        i++;
    }

    // 2. Step ballistic pyrotechnic fire/smoke jets ("sulur api/asap")
    for (size_t i = 0; i < g_jets.size();) {
        FireJet& j = g_jets[i];
        j.age += dt;
        if (j.world != world || j.age >= j.dur) {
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
            j.vel[1] = std::fabs(j.vel[1]) * 0.25f;
            j.vel[0] *= 0.65f;
            j.vel[2] *= 0.65f;
        }
        j.emit_accum += dt;
        if (j.emit_accum >= j.emit_step) {
            j.emit_accum = 0.0f;
            EmitJetTrailParticleLocked(j, j.age / j.dur);
        }
        i++;
    }

    // 3. Step 3D sprite particles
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
        p.rot += p.rot_vel * dt;
        i++;
    }

    // 4. Step tumbling 3D concrete/steel building debris with ground bounce + dust trails
    for (size_t i = 0; i < g_debris.size();) {
        DebrisChunk& d = g_debris[i];
        d.age += dt;
        if (d.world != world || d.age >= d.dur) {
            g_debris.erase(g_debris.begin() + long(i));
            continue;
        }
        d.vel[1] -= 15.2f * dt;
        d.pos[0] += d.vel[0] * dt;
        d.pos[1] += d.vel[1] * dt;
        d.pos[2] += d.vel[2] * dt;
        d.rot[0] += d.rot_vel[0] * dt;
        d.rot[1] += d.rot_vel[1] * dt;
        d.rot[2] += d.rot_vel[2] * dt;
        d.hot = std::max(0.0f, d.hot - dt * 0.28f);

        float floor_h = d.ground_y + d.half_ext[1] * 0.75f;
        if (d.pos[1] < floor_h) {
            d.pos[1] = floor_h;
            if (d.vel[1] < -2.0f && d.bounces < 3) {
                d.vel[1] = -d.vel[1] * 0.34f;
                d.vel[0] *= 0.62f;
                d.vel[2] *= 0.62f;
                d.rot_vel[0] *= 0.55f;
                d.rot_vel[1] *= 0.55f;
                d.rot_vel[2] *= 0.55f;
                d.bounces++;
                EmitDebrisTrailLocked(d);
            } else {
                d.vel[1] = 0.0f;
                d.vel[0] *= std::exp(-6.0f * dt);
                d.vel[2] *= std::exp(-6.0f * dt);
                d.rot_vel[0] *= std::exp(-6.0f * dt);
                d.rot_vel[1] *= std::exp(-6.0f * dt);
                d.rot_vel[2] *= std::exp(-6.0f * dt);
            }
        }
        float speed2 = d.vel[0] * d.vel[0] + d.vel[1] * d.vel[1] + d.vel[2] * d.vel[2];
        if (speed2 > 14.0f) {
            d.smoke_accum += dt;
            if (d.smoke_accum >= 0.075f) {
                d.smoke_accum = 0.0f;
                EmitDebrisTrailLocked(d);
            }
        }
        i++;
    }

    // 5. Step wall breach craters
    for (size_t i = 0; i < g_craters.size();) {
        BreachCrater& c = g_craters[i];
        c.age += dt;
        if (c.world != world || c.age >= c.dur) {
            g_craters.erase(g_craters.begin() + long(i));
            continue;
        }
        i++;
    }
}

bool BuildBlastRenderData(const float view[16], BlastDrawBatch& out) {
    out.sprites.clear();
    out.debris.clear();
    out.craters.clear();

    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_sprites.empty() && g_jets.empty() && g_debris.empty() && g_craters.empty()) return false;

    // 1. Copy wall breach craters
    out.craters.reserve(g_craters.size());
    for (const BreachCrater& c : g_craters) {
        float u = std::clamp(c.age / std::max(c.dur, 0.01f), 0.0f, 1.0f);
        float fade = (u < 0.80f) ? 1.0f : std::clamp((1.0f - u) / 0.20f, 0.0f, 1.0f);
        BlastCraterInstance ci;
        std::memcpy(ci.pos, c.pos, sizeof(ci.pos));
        std::memcpy(ci.right, c.right, sizeof(ci.right));
        std::memcpy(ci.up, c.up, sizeof(ci.up));
        ci.radius = c.radius;
        ci.age_sec = c.age;
        ci.fade = fade;
        ci.seed = c.seed;
        out.craters.push_back(ci);
    }

    // 2. Copy 3D debris chunks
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
        out.debris.push_back(di);
    }

    // 3. Copy 3D sprites + glowing jet tips, then sort back-to-front in current view space
    out.sprites.reserve(g_sprites.size() + g_jets.size());
    auto view_depth = [&](const float p[3]) -> float {
        return p[0] * view[2] + p[1] * view[6] + p[2] * view[10] + view[14];
    };

    for (const SpriteParticle& p : g_sprites) {
        float z = view_depth(p.pos);
        if (z < -p.size1) continue;  // behind camera
        float u = std::clamp(p.age / std::max(p.dur, 0.01f), 0.0f, 1.0f);
        float fade_in = std::min(1.0f, u / 0.08f);
        float fade_out = 1.0f - std::pow(u, (p.additive > 0.5f) ? 1.45f : 2.2f);
        float alpha = std::clamp(p.alpha * fade_in * fade_out, 0.0f, 1.0f);
        if (alpha <= 0.008f) continue;

        BlastSpriteInstance si;
        si.pos[0] = p.pos[0];
        si.pos[1] = p.pos[1];
        si.pos[2] = p.pos[2];
        float grow = 1.0f - (1.0f - u) * (1.0f - u);
        si.size = p.size0 + (p.size1 - p.size0) * grow;
        si.rot = p.rot;
        si.frame = std::clamp(p.frame0 + (p.frame1 - p.frame0) * u, 0.0f, kMaxSpriteFrame);
        si.alpha = alpha;
        si.additive = p.additive;
        // Cool orange fireball down gently toward dark ash hue later in life for non-additive clouds
        float cool = (p.additive < 0.5f) ? std::clamp(1.0f - u * 0.55f, 0.45f, 1.0f) : 1.0f;
        si.tint[0] = p.tint[0] * cool;
        si.tint[1] = p.tint[1] * cool * cool;
        si.tint[2] = p.tint[2] * cool * cool;
        si.view_z = z;
        out.sprites.push_back(si);
    }

    // Incandescent molten tip riding the head of each active pyrotechnic jet
    for (const FireJet& j : g_jets) {
        float u = std::clamp(j.age / std::max(j.dur, 0.01f), 0.0f, 1.0f);
        if (u > 0.78f) continue;
        float z = view_depth(j.pos);
        if (z < -1.0f) continue;
        BlastSpriteInstance tip;
        tip.pos[0] = j.pos[0];
        tip.pos[1] = j.pos[1];
        tip.pos[2] = j.pos[2];
        tip.size = j.size_scale * 1.10f * (1.0f - u * 0.4f);
        tip.rot = j.age * 3.5f;
        tip.frame = 18.0f + u * 55.0f;
        tip.alpha = (1.0f - u / 0.78f) * 0.92f;
        tip.additive = 1.0f;
        tip.tint[0] = 1.6f * j.intensity;
        tip.tint[1] = 1.05f * j.intensity;
        tip.tint[2] = 0.45f;
        tip.view_z = z;
        out.sprites.push_back(tip);
    }

    std::sort(out.sprites.begin(), out.sprites.end(),
              [](const BlastSpriteInstance& a, const BlastSpriteInstance& b) { return a.view_z > b.view_z; });
    if (out.sprites.size() > kMaxSpriteDraws) out.sprites.resize(kMaxSpriteDraws);
    if (out.debris.size() > kMaxDebrisDraws) out.debris.resize(kMaxDebrisDraws);
    if (out.craters.size() > kMaxCraterDraws) out.craters.resize(kMaxCraterDraws);

    return !out.sprites.empty() || !out.debris.empty() || !out.craters.empty();
}

}  // namespace game
