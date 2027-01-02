// 3D world-space explosion VFX emitter: upright animated sprite sheets, 3D PBR volumetric smoke,
// HDR flash/bloom & shockwave pressure rings, molten sparks, long-range ballistic tendrils, and
// fractured PBR building slabs. Rendered depth-tested directly inside Vulkan's 3D scene pass.
#pragma once

#include <cstdint>
#include <vector>

namespace game {

// Preset mapping:
// 0 = Normal (pure native Black grenade only),
// 1 = RPG, 2 = Fuel, 3 = Fuel Tank, 4 = Truck (Tivliz), 5 = Oil Barrel, 6 = Car
constexpr uint32_t kMaxSpriteDraws = 2200;
constexpr uint32_t kMaxDebrisDraws = 240;
constexpr uint32_t kMaxBlastLights = 4;

enum class BreachMaterial : uint8_t {
    Auto = 0,
    Concrete = 1,
    Brick = 2,
};

struct BlastLight {
    float pos[3];
    float radius;
    float color[3];
    float intensity;
};

struct BlastSpriteInstance {
    float pos[3];
    float size;       // world-space full width/height in metres
    float rot;        // upright (0) for sprite-sheet explosions; spin angle only for shockwave/flash where needed
    float frame;      // [0..238] in 16x16 blast_sheet.png, or age parameter for aux roles
    float alpha;      // [0..1]
    float additive;   // 1.0 = HDR additive flash/sparks/halo, 0.0 = PBR-lit alpha smoke/sheet/trails
    float role;       // 0 = blast_sheet anim, 1 = 3D PBR curl smoke, 2 = HDR flash bloom halo, 3 = shockwave ring, 4 = molten spark/ember, 5 = debris trail ribbon
    float preset;     // [1..6] explosion preset for distinct blackbody color ramp
    float dir[3];     // world direction (velocity for sparks/trails, plane normal for shockwave ring)
    float tint[3];    // RGB color / HDR intensity multiplier
    float seed;       // per-particle variation seed
    float view_z;     // filled by BuildBlastRenderData for back-to-front sorting
};

struct BlastDebrisInstance {
    float pos[3];
    float half_ext[3];
    float rot[3];     // Euler XYZ angles in radians
    float shade[3];   // base concrete / brick / charred steel albedo
    float alpha;      // fade-out near end of life
    float hot;        // glowing ember heat [0..1]
    float seed;       // geometric fracture & texture coordinate variation seed
    uint8_t kind;     // 0 = concrete slab, 1 = rebar/metal beam, 2 = bent metal plate, 3 = brick block
};

struct BlastDrawBatch {
    std::vector<BlastSpriteInstance> sprites;
    std::vector<BlastDebrisInstance> debris;
    std::vector<BlastLight> lights;
};

// Called from game thread when a custom explosion detonates (presets 1..6).
void SpawnBlastFx(uint32_t world, const float pos[3], float radius, uint32_t preset,
                  float intensity = 1.0f, const float normal[3] = nullptr, float ground_y = -1e9f);

// Spawns pressurized fuel-line leaks / sparks / flame jets on damaged structures before collapse.
// stage: 1 = punctured smoke + sparks (~35% damage), 2 = spurting pressurized fire + thick black smoke (~70% damage)
void SpawnFuelWarningFx(uint32_t world, const float pos[3], const float normal[3], int stage);

// Spawns concrete/brick structural rubble chunks and dust curtain.
void SpawnBuildingBreach(uint32_t world, const float pos[3], const float normal[3], float radius,
                         uint32_t debris_count, float ground_y,
                         BreachMaterial material = BreachMaterial::Concrete);

// Called from game thread on level change.
void ClearBlastFx();

// Called from game thread once per player frame to step particles, ballistic tendrils, debris, lights, and staged blasts.
void TickBlastFx(uint32_t world, uint32_t me, float (*ray_hit)(void* ud, const float* from, const float* to), void* ud);

// Called from render thread (native/vulkan.cpp) with the exact 3D scene view matrix for frame-locked sorting.
bool BuildBlastRenderData(const float view[16], BlastDrawBatch& out);

}  // namespace game
