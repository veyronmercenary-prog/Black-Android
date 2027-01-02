// Shared custom volumetric explosion renderer state: game thread queues 3D blasts and updates camera/occlusion,
// Vulkan render thread snapshots them for the procedural HLSL blast/bloom/shockwave pass.
#pragma once

#include <cstdint>

namespace game {

// Matches menu preset order in cheats.cpp:
// 0 = Normal (native Black grenade only, never pushed here),
// 1 = RPG, 2 = Fuel, 3 = Fuel Tank (Nazran Foundry horizontal tank),
// 4 = Truck (Tivliz), 5 = Oil Barrel, 6 = Car
constexpr uint32_t kMaxRenderBlasts = 12;

struct BlastRenderItem {
    float screen[2];       // projected UV in [0..1], origin top-left
    float screen_radius;   // perspective-projected radius in viewport-height units
    float age_norm;        // 0..1 lifecycle progress

    float preset;          // 1..6
    float seed;            // deterministic per-blast random seed
    float visibility;      // 0..1 wall occlusion factor from eye raycast
    float intensity;       // glow/flash intensity multiplier

    float world_radius;    // blast radius in metres
    float depth;           // clip-space w distance (metres)
    float age_sec;         // elapsed seconds
    float duration;        // total lifetime seconds

    float shape[4];        // (nx, ny) wall/up projection axis, (sx, sy) horizontal/vertical stretch
};

struct BlastRenderFrame {
    float meta[4];         // count, aspect, time_sec, screen_flash
    float view[4];         // vp_w, vp_h, inv_src_w, inv_src_h
    BlastRenderItem items[kMaxRenderBlasts];
};

// Called from game thread (cheats.cpp) when a custom explosion detonates.
void SpawnBlastFx(uint32_t world, const float pos[3], float radius, uint32_t preset,
                  float intensity = 1.0f, const float normal[3] = nullptr);

// Called from game thread (cheats.cpp) on level change.
void ClearBlastFx();

// Called from game thread (esp.cpp) whenever the scene camera matrices are updated.
void UpdateBlastCamera(const float view[16], const float proj[16]);

// Called from game thread (cheats.cpp) once per player frame to refresh eye occlusion.
struct X86Context;
void TickBlastFx(uint32_t world, uint32_t me, float (*ray_hit)(void* ud, const float* from, const float* to), void* ud);

// Called from render thread (native/vulkan.cpp). Returns true when there is something to draw.
bool SnapshotBlastFx(BlastRenderFrame& out, float aspect);

}  // namespace game
