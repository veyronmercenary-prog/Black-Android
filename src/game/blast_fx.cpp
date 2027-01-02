// Custom volumetric explosion queue, 3D projection, wall-occlusion checks, and dynamic screen flash.
#include "game/blast_fx.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <mutex>
#include <vector>

#include "kernel/memory.h"
#include "xdk/hle.h"

namespace {

using Clock = std::chrono::steady_clock;

constexpr uint32_t kPlayerEye = 0x100;
constexpr float kNear = 0.08f;
constexpr size_t kMaxActive = 24;

struct ActiveBlast {
    uint32_t world = 0;
    float pos[3] = {};
    float normal[3] = {0.0f, 1.0f, 0.0f};
    bool has_normal = false;
    float radius = 5.0f;
    uint32_t preset = 1;
    float seed = 0.0f;
    float intensity = 1.0f;
    float duration = 2.6f;
    float visibility = 1.0f;
    Clock::time_point born{};
    Clock::time_point last_vis_check{};
};

std::mutex g_mutex;
std::vector<ActiveBlast> g_blasts;
float g_vp[16] = {};
float g_eye[3] = {};
bool g_has_cam = false;
float g_flash = 0.0f;
Clock::time_point g_flash_at{};
Clock::time_point g_start = Clock::now();
uint32_t g_seed_counter = 0x13579BDFu;

float NextSeed() {
    uint32_t x = g_seed_counter;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_seed_counter = x;
    return float(x & 0xFFFFu) / 65536.0f * 100.0f;
}

float PresetDuration(uint32_t preset) {
    switch (preset) {
        case 1: return 1.65f;  // RPG: crisp supersonic burst
        case 2: return 3.40f;  // Fuel: roaring liquid-fuel inferno
        case 3: return 4.40f;  // Fuel Tank (Nazran Foundry): massive sustained eruption + tall smoke
        case 4: return 4.80f;  // Truck (Tivliz): colossal multi-stage fireball + heavy smoke column
        case 5: return 2.85f;  // Oil Barrel: punchy vertical oil geyser
        case 6: return 3.10f;  // Car: bright ignition + lingering dark smoke
        default: return 2.20f;
    }
}

float PresetFlash(uint32_t preset) {
    switch (preset) {
        case 1: return 0.14f;
        case 2: return 0.24f;
        case 3: return 0.42f;
        case 4: return 0.48f;
        case 5: return 0.18f;
        case 6: return 0.26f;
        default: return 0.12f;
    }
}

void MulMat4(const float a[16], const float b[16], float out[16]) {
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            float sum = 0.0f;
            for (int k = 0; k < 4; k++) sum += a[r * 4 + k] * b[k * 4 + c];
            out[r * 4 + c] = sum;
        }
    }
}

bool ProjectPoint(const float vp[16], const float p[3], float out_uv[2], float& out_w) {
    float cx = p[0] * vp[0] + p[1] * vp[4] + p[2] * vp[8] + vp[12];
    float cy = p[0] * vp[1] + p[1] * vp[5] + p[2] * vp[9] + vp[13];
    float cw = p[0] * vp[3] + p[1] * vp[7] + p[2] * vp[11] + vp[15];
    if (!(cw > kNear) || !std::isfinite(cw)) return false;
    out_uv[0] = (cx / cw + 1.0f) * 0.5f;
    out_uv[1] = (1.0f - cy / cw) * 0.5f;
    out_w = cw;
    return std::isfinite(out_uv[0]) && std::isfinite(out_uv[1]);
}

}  // namespace

namespace game {

void SpawnBlastFx(uint32_t world, const float pos[3], float radius, uint32_t preset,
                  float intensity, const float normal[3]) {
    if (!world || preset == 0 || preset > 6) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    auto now = Clock::now();
    std::lock_guard<std::mutex> lock(g_mutex);
    ActiveBlast b;
    b.world = world;
    b.pos[0] = pos[0];
    b.pos[1] = pos[1];
    b.pos[2] = pos[2];
    if (normal && std::isfinite(normal[0]) && std::isfinite(normal[1]) && std::isfinite(normal[2])) {
        b.normal[0] = normal[0];
        b.normal[1] = normal[1];
        b.normal[2] = normal[2];
        b.has_normal = true;
    }
    b.radius = std::clamp(radius, 2.0f, 36.0f);
    b.preset = preset;
    b.seed = NextSeed();
    b.intensity = std::clamp(intensity, 0.4f, 2.2f);
    b.duration = PresetDuration(preset);
    b.visibility = 1.0f;
    b.born = now;
    if (g_blasts.size() >= kMaxActive) {
        // drop oldest blast first
        g_blasts.erase(g_blasts.begin());
    }
    g_blasts.push_back(b);

    // distance-attenuated warm screen flash for nearby heavy detonations
    if (g_has_cam) {
        float dx = pos[0] - g_eye[0], dy = pos[1] - g_eye[1], dz = pos[2] - g_eye[2];
        float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        float att = std::clamp(1.0f - dist / (b.radius * 7.0f + 22.0f), 0.12f, 1.0f);
        float pulse = PresetFlash(preset) * att * b.intensity;
        float decayed = g_flash;
        if (g_flash_at.time_since_epoch().count() != 0) {
            float dt = std::chrono::duration<float>(now - g_flash_at).count();
            decayed *= std::exp(-dt * 7.5f);
        }
        g_flash = std::min(0.62f, std::max(decayed, pulse));
        g_flash_at = now;
    }
}

void ClearBlastFx() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_blasts.clear();
    g_flash = 0.0f;
}

void UpdateBlastCamera(const float view[16], const float proj[16]) {
    float vp[16];
    MulMat4(view, proj, vp);
    std::lock_guard<std::mutex> lock(g_mutex);
    std::memcpy(g_vp, vp, sizeof(g_vp));
    g_has_cam = true;
}

void TickBlastFx(uint32_t world, uint32_t me, float (*ray_hit)(void* ud, const float* from, const float* to),
                 void* ud) {
    if (!world || !me) return;
    const float* eye = &kernel::G<float>(me + kPlayerEye);
    if (!std::isfinite(eye[0]) || !std::isfinite(eye[1]) || !std::isfinite(eye[2])) return;
    auto now = Clock::now();
    std::lock_guard<std::mutex> lock(g_mutex);
    g_eye[0] = eye[0];
    g_eye[1] = eye[1];
    g_eye[2] = eye[2];
    for (size_t i = 0; i < g_blasts.size();) {
        ActiveBlast& b = g_blasts[i];
        float age = std::chrono::duration<float>(now - b.born).count();
        if (b.world != world || age >= b.duration || age < 0.0f) {
            g_blasts.erase(g_blasts.begin() + long(i));
            continue;
        }
        // refresh wall occlusion every ~70ms so big blasts behind solid walls dim naturally
        if (ray_hit && (b.last_vis_check.time_since_epoch().count() == 0 ||
                        now - b.last_vis_check >= std::chrono::milliseconds(70))) {
            b.last_vis_check = now;
            float target[3] = {b.pos[0], b.pos[1] + std::min(1.6f, b.radius * 0.25f), b.pos[2]};
            float along = ray_hit(ud, eye, target);
            // building wall blasts already sit slightly off the facade; keep generous threshold
            float want = (along >= 0.86f) ? 1.0f : (b.preset == 3 || b.preset == 4 ? 0.28f : 0.10f);
            b.visibility = b.visibility * 0.45f + want * 0.55f;
        }
        i++;
    }
}

bool SnapshotBlastFx(BlastRenderFrame& out, float aspect) {
    auto now = Clock::now();
    std::lock_guard<std::mutex> lock(g_mutex);
    float flash = g_flash;
    if (g_flash_at.time_since_epoch().count() != 0) {
        float dt = std::chrono::duration<float>(now - g_flash_at).count();
        flash *= std::exp(-dt * 8.5f);
        if (flash < 0.002f) flash = 0.0f;
    } else {
        flash = 0.0f;
    }
    if (!g_has_cam || (g_blasts.empty() && flash <= 0.002f)) return false;

    float t_sec = std::fmod(std::chrono::duration<float>(now - g_start).count(), 1000.0f);
    std::memset(&out, 0, sizeof(out));
    out.meta[1] = std::max(0.5f, aspect);
    out.meta[2] = t_sec;
    out.meta[3] = flash;

    // choose up to kMaxRenderBlasts newest/strongest visible blasts
    struct Cand {
        size_t idx;
        float score;
        float uv[2];
        float depth;
        float sr;
        float age;
    };
    std::vector<Cand> cands;
    cands.reserve(g_blasts.size());
    for (size_t i = 0; i < g_blasts.size(); i++) {
        const ActiveBlast& b = g_blasts[i];
        float age = std::chrono::duration<float>(now - b.born).count();
        if (age < 0.0f || age >= b.duration) continue;
        float uv[2] = {};
        float w = 0.0f;
        if (!ProjectPoint(g_vp, b.pos, uv, w)) continue;
        // compute perspective-accurate vertical radius in UV space by projecting world-up point
        float top_pt[3] = {b.pos[0], b.pos[1] + b.radius, b.pos[2]};
        float top_uv[2] = {};
        float top_w = 0.0f;
        float sr = 0.12f;
        if (ProjectPoint(g_vp, top_pt, top_uv, top_w)) {
            float dx = (top_uv[0] - uv[0]) * out.meta[1];
            float dy = top_uv[1] - uv[1];
            sr = std::sqrt(dx * dx + dy * dy);
        } else {
            sr = std::clamp(b.radius / std::max(w, 1.0f) * 0.85f, 0.04f, 0.95f);
        }
        sr = std::clamp(sr, 0.025f, 0.95f);
        // generous frustum cull so wide arcing smoke tendrils near screen edges stay visible
        if (uv[0] < -sr * 4.2f || uv[0] > 1.0f + sr * 4.2f || uv[1] < -sr * 4.6f || uv[1] > 1.0f + sr * 3.2f)
            continue;
        // prioritize fresh heavy explosions
        float life_left = 1.0f - age / b.duration;
        float score = life_left * b.intensity * (b.preset == 3 || b.preset == 4 ? 1.5f : 1.0f) * b.visibility;
        cands.push_back({i, score, {uv[0], uv[1]}, w, sr, age});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) { return a.score > b.score; });
    uint32_t count = uint32_t(std::min<size_t>(cands.size(), kMaxRenderBlasts));
    out.meta[0] = float(count);
    for (uint32_t k = 0; k < count; k++) {
        const Cand& c = cands[k];
        const ActiveBlast& b = g_blasts[c.idx];
        BlastRenderItem& it = out.items[k];
        it.screen[0] = c.uv[0];
        it.screen[1] = c.uv[1];
        it.screen_radius = c.sr;
        it.age_norm = std::clamp(c.age / b.duration, 0.0f, 1.0f);
        it.preset = float(b.preset);
        it.seed = b.seed;
        it.visibility = b.visibility;
        it.intensity = b.intensity;
        it.world_radius = b.radius;
        it.depth = c.depth;
        it.age_sec = c.age;
        it.duration = b.duration;
        // shape: (sx, sy, wall_flag, 0)
        float sx = 1.0f, sy = 1.0f;
        if (b.preset == 3) { sx = 1.38f; sy = 1.15f; }       // wide horizontal tank rupture + tall plume
        else if (b.preset == 4) { sx = 1.45f; sy = 1.32f; }  // colossal truck blast
        else if (b.preset == 5) { sx = 0.85f; sy = 1.50f; }  // tall oil barrel geyser
        else if (b.preset == 2) { sx = 1.25f; sy = 1.10f; }  // spreading fuel fire
        it.shape[0] = sx;
        it.shape[1] = sy;
        it.shape[2] = b.has_normal ? 1.0f : 0.0f;
        it.shape[3] = 0.0f;
    }
    return count > 0 || flash > 0.002f;
}

}  // namespace game
