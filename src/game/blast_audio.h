// Native Black explosion sound randomization helpers (zero synthesized audio).
// Tracks active SpawnExplosion (sub_001E0970) calls so sound/buffers.cpp applies anti-repeat pitch/gain jitter
// only to Black's real explosion sound voices.
#pragma once

namespace game {

// Scoped flag set around native and cheat-triggered SpawnExplosion (sub_001E0970).
void SetInNativeBlastCall(bool active);

// Writes anti-repeat randomized pitch and gain multipliers for a real Black explosion voice.
// Always returns (1.0f, 1.0f) outside SpawnExplosion or when blast_sound_rand == 0.
void NativeBlastJitter(float& out_pitch, float& out_gain);

}  // namespace game
