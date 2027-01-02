// Native Black explosion sound randomization helpers (zero synthesized audio).
// Tracks active SpawnExplosion (sub_001E0970) calls and recent blast cues so sound/buffers.cpp
// applies anti-repeat pitch/gain jitter only to Black's real 3D one-shot explosion voices.
#pragma once

namespace game {

// Scoped flag set around native and cheat-triggered SpawnExplosion (sub_001E0970).
void SetInNativeBlastCall(bool active);

// Stamps a recent explosion event so delayed sound-tick voice starts still receive anti-repeat jitter.
void MarkNativeBlastEvent();

// Writes anti-repeat randomized pitch and gain multipliers for a real Black explosion voice.
// Always returns (1.0f, 1.0f) when blast_sound_rand == 0 or outside an explosion trigger/window.
void NativeBlastJitter(float& out_pitch, float& out_gain, bool is_3d_oneshot);

}  // namespace game
