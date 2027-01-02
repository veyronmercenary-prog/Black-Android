// Anti-repeat pitch and gain randomization for Black's real explosion sounds (zero synthesized audio).
#include "game/blast_audio.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>

#include "common/options.h"

namespace game {
namespace {

constexpr uint32_t kHistoryLen = 8;
constexpr int64_t kBlastWindowNs = 140'000'000ll;  // covers next-tick cue dispatch without touching idle SFX

thread_local bool g_in_native_blast = false;
std::atomic<int64_t> g_last_blast_ns{0};
uint64_t g_rng = 0xD1B54A32D192ED03ull;
std::array<float, kHistoryLen> g_pitch_hist{};
uint32_t g_hist_head = 0;
uint32_t g_hist_filled = 0;

int64_t NowNs() { return std::chrono::steady_clock::now().time_since_epoch().count(); }

uint64_t SplitMix64(uint64_t& x) {
    uint64_t z = (x += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

float Rand01() {
    g_rng ^= uint64_t(NowNs());
    return float(SplitMix64(g_rng) & 0x00FFFFFFu) / float(0x01000000u);
}

}  // namespace

void MarkNativeBlastEvent() { g_last_blast_ns.store(NowNs(), std::memory_order_relaxed); }

void SetInNativeBlastCall(bool active) {
    g_in_native_blast = active;
    if (active) MarkNativeBlastEvent();
}

void NativeBlastJitter(float& out_pitch, float& out_gain, bool is_3d_oneshot) {
    out_pitch = 1.0f;
    out_gain = 1.0f;
    bool active = g_in_native_blast;
    if (!active && is_3d_oneshot) {
        int64_t last = g_last_blast_ns.load(std::memory_order_relaxed);
        if (last != 0 && (NowNs() - last) <= kBlastWindowNs) active = true;
    }
    if (!active) return;

    float rand_amt = float(std::clamp(Opt().blast_sound_rand, 0u, 100u)) / 100.0f;
    if (rand_amt <= 0.01f) return;

    // pick the candidate farthest in pitch from the last 8 explosions so rapid fire never sounds monotonous
    float best_pitch = 1.0f;
    float best_min_sep = -1.0f;
    for (int i = 0; i < 10; i++) {
        float u = Rand01();
        float cand = std::exp2((u * 2.0f - 1.0f) * 0.42f * rand_amt);  // ~0.75x..1.34x at 100%
        if (g_hist_filled == 0) {
            best_pitch = cand;
            break;
        }
        float min_sep = 99.0f;
        for (uint32_t h = 0; h < g_hist_filled; h++) {
            float prev = g_pitch_hist[(g_hist_head + kHistoryLen - 1 - h) % kHistoryLen];
            float sep = std::fabs(cand - prev);
            if (h == 0) sep *= 0.75f;  // extra repulsion from the immediately preceding blast
            if (sep < min_sep) min_sep = sep;
        }
        if (min_sep > best_min_sep) {
            best_min_sep = min_sep;
            best_pitch = cand;
        }
    }
    g_pitch_hist[g_hist_head] = best_pitch;
    g_hist_head = (g_hist_head + 1) % kHistoryLen;
    if (g_hist_filled < kHistoryLen) g_hist_filled++;

    out_pitch = best_pitch;
    // subtle dynamic loudness variation so repeated native blasts breathe naturally
    out_gain = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.16f * rand_amt;
}

}  // namespace game
