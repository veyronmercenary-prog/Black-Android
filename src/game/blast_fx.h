// 3D world-space explosion sprite-sheet emitter, ballistic fire/smoke jets, 3D building debris,
// and building wall breach craters. Rendered depth-tested directly into Vulkan's 3D scene pass.
#pragma once

#include <cstdint>
#include <vector>

namespace game {

// Preset mapping:
// 0 = Normal (pure native Black grenade only),
// 1 = RPG, 2 = Fuel, 3 = Fuel Tank, 4 = Truck (Tivliz), 5 = Oil Barrel, 6 = Car
constexpr uint32_t kMaxSpriteDraws = 512;
constexpr uint32_t kMaxDebrisDraws = 160;
constexpr uint32_t kMaxCraterDraws = 32;

struct BlastSpriteInstance {
    float pos[3];
    float size;       // world-space full width/height in metres
    float rot;        // billboard roll in radians
    float frame;      // [0..238] in 16x16 blast_sheet.png
    float alpha;      // [0..1]
    float additive;   // 1.0 = additive flash/fireball, 0.0 = premultiplied alpha smoke/fire
    float tint[3];    // RGB color multiplier
    float view_z;     // filled by BuildBlastRenderData for back-to-front sorting
};

struct BlastDebrisInstance {
    float pos[3];
    float half_ext[3];
    float rot[3];     // Euler XYZ angles in radians
    float shade[3];   // base concrete / brick / charred steel albedo
    float alpha;      // fade-out near end of life
    float hot;        // glowing ember heat [0..1]
};

struct BlastCraterInstance {
    float pos[3];
    float right[3];
    float up[3];
    float radius;
    float age_sec;
    float fade;
    float seed;
};

struct BlastDrawBatch {
    std::vector<BlastSpriteInstance> sprites;
    std::vector<BlastDebrisInstance> debris;
    std::vector<BlastCraterInstance> craters;
};

// Called from game thread when a custom explosion detonates (presets 1..6).
void SpawnBlastFx(uint32_t world, const float pos[3], float radius, uint32_t preset,
                  float intensity = 1.0f, const float normal[3] = nullptr, float ground_y = -1e9f);

// Spawns large tumbling 3D building slabs + 3D wall breach/scorch crater (Explosive Construction / Realistic Destruction).
void SpawnBuildingBreach(uint32_t world, const float pos[3], const float normal[3], float radius,
                         uint32_t debris_count, float ground_y, bool spawn_crater = true);

// Called from game thread on level change.
void ClearBlastFx();

// Called from game thread once per player frame to step particles, ballistic jets, debris bounce, and staggered blasts.
void TickBlastFx(uint32_t world, uint32_t me, float (*ray_hit)(void* ud, const float* from, const float* to), void* ud);

// Called from render thread (native/vulkan.cpp) with the exact 3D scene view matrix for frame-locked sorting.
bool BuildBlastRenderData(const float view[16], BlastDrawBatch& out);

}  // namespace game
