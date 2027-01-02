// Native Black explosion sound randomization and 3D custom explosion bank (blasts.adp) playback.
#pragma once

#include <cstdint>

namespace game {

// Scoped flag set around native and cheat-triggered SpawnExplosion (sub_001E0970).
void SetInNativeBlastCall(bool active);

// Stamps a recent explosion event so delayed sound-tick voice starts still receive anti-repeat jitter.
void MarkNativeBlastEvent();

// Writes anti-repeat randomized pitch and gain multipliers for a real Black explosion voice.
// Always returns (1.0f, 1.0f) when blast_sound_rand == 0 or outside an explosion trigger/window.
void NativeBlastJitter(float& out_pitch, float& out_gain, bool is_3d, bool is_oneshot,
                       uint32_t data_va, uint32_t play_frames);

// Updates the 3D listener pose from DirectSound listener coordinates.
void SyncBlastListener(const float pos[3], const float front[3], const float top[3]);

// Triggers one spatialized 3D custom explosion sound from app/src/main/assets/sfx/blasts.adp
// for presets 1..6 (close/medium/far & power 5/6/7) with non-repeating shuffle + pitch jitter.
void PlayCustomBlastSound(const float pos[3], uint32_t preset, float intensity = 1.0f);

// Mixes active 3D custom explosion voices into the host 48kHz multi-channel output and reverb send buffer.
void RenderCustomBlastAudio(float* out, float* send, uint32_t frames);

}  // namespace game
