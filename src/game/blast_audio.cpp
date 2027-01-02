// Anti-repeat explosion sound randomization and 3D Xbox ADPCM explosion bank (sfx/blasts.adp) mixer.
#include "game/blast_audio.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

#include "audio/output.h"
#include "common/options.h"
#include "core/log.h"
#include "sound/sound.h"

namespace game {
namespace {

constexpr uint32_t kPitchBins = 9;
constexpr uint32_t kBinHistLen = 5;
constexpr uint32_t kClipHistLen = 6;
constexpr int64_t kBlastWindowNs = 180'000'000ll;   // covers next-tick cue dispatch
constexpr int64_t kGroupWindowNs = 28'000'000ll;    // sub-layers started together belong to one blast
constexpr uint32_t kMaxKnownBuffers = 128;
constexpr uint32_t kMaxCustomVoices = 14;
constexpr size_t kAdpHeaderBytes = 12;
constexpr size_t kAdpEntryBytes = 16;

thread_local bool g_in_native_blast = false;
std::atomic<int64_t> g_last_blast_ns{0};

std::mutex g_native_lock;
uint64_t g_rng = 0xD1B54A32D192ED03ull;
std::array<int, kBinHistLen> g_bin_hist{{-1, -1, -1, -1, -1}};
uint32_t g_bin_head = 0;
int64_t g_group_ns = 0;
float g_group_pitch = 1.0f;
float g_group_gain = 1.0f;
std::array<uint32_t, kMaxKnownBuffers> g_known_bufs{};
uint32_t g_known_head = 0;
uint32_t g_known_count = 0;

int64_t NowNs() { return std::chrono::steady_clock::now().time_since_epoch().count(); }

uint64_t SplitMix64(uint64_t& x) {
    uint64_t z = (x += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

float Rand01() {
    g_rng ^= uint64_t(NowNs()) ^ (g_rng << 13);
    return float(SplitMix64(g_rng) & 0x00FFFFFFu) / float(0x01000000u);
}

bool IsKnownBlastBuf(uint32_t data_va) {
    if (!data_va) return false;
    for (uint32_t i = 0; i < g_known_count; i++) {
        if (g_known_bufs[i] == data_va) return true;
    }
    return false;
}

void RememberBlastBuf(uint32_t data_va) {
    if (!data_va || IsKnownBlastBuf(data_va)) return;
    g_known_bufs[g_known_head] = data_va;
    g_known_head = (g_known_head + 1) % kMaxKnownBuffers;
    if (g_known_count < kMaxKnownBuffers) g_known_count++;
}

// Stratified 9-bin anti-repeat pitch selector: excludes last 5 used pitch bins so consecutive
// explosions visit genuinely distinct pitch registers instead of ping-ponging A-B-A-B.
float PickAntiRepeatPitch(float rand_amt, float max_octaves) {
    int cands[kPitchBins]{};
    int cand_n = 0;
    int last_bin = g_bin_hist[(g_bin_head + kBinHistLen - 1) % kBinHistLen];

    for (int b = 0; b < int(kPitchBins); b++) {
        bool recent = false;
        for (uint32_t h = 0; h < kBinHistLen; h++) {
            if (g_bin_hist[h] == b) {
                recent = true;
                break;
            }
        }
        if (!recent) cands[cand_n++] = b;
    }
    if (cand_n == 0) {
        for (int b = 0; b < int(kPitchBins); b++) {
            if (b != last_bin) cands[cand_n++] = b;
        }
    }
    int chosen_bin = cand_n > 0 ? cands[std::min(cand_n - 1, int(Rand01() * float(cand_n)))] : 4;
    // Prefer skipping immediately adjacent bin to the very last shot when plenty of bins are available
    if (cand_n > 2 && last_bin >= 0 && std::abs(chosen_bin - last_bin) <= 1) {
        chosen_bin = cands[std::min(cand_n - 1, int(Rand01() * float(cand_n)))];
    }

    g_bin_hist[g_bin_head] = chosen_bin;
    g_bin_head = (g_bin_head + 1) % kBinHistLen;

    float norm_center = (float(chosen_bin) + 0.5f) / float(kPitchBins) * 2.0f - 1.0f;
    float bin_jitter = (Rand01() - 0.5f) * (1.8f / float(kPitchBins));
    float oct = std::clamp(norm_center + bin_jitter, -1.0f, 1.0f) * max_octaves * rand_amt;
    return std::exp2(oct);
}

// ---- Custom 3D Explosion Sound Bank (app/src/main/assets/sfx/blasts.adp) ----

struct AdpClip {
    uint8_t dist = 0;     // 0=close, 1=medium, 2=far
    uint8_t power = 5;    // 5, 6, 7
    uint8_t variant = 0;  // 0, 1, 2
    uint32_t offset = 0;
    uint32_t bytes = 0;
    uint32_t frames = 0;
};

struct CustomVoice {
    bool active = false;
    int clip_idx = -1;
    uint8_t dist_band = 0;
    uint8_t preset = 1;
    float pos[3] = {};
    double frame_pos = 0.0;
    double step = 1.0;
    float gain = 1.0f;
    float current_gain = 1.0f;
    float sub_weight = 1.0f;
    double sub_phase = 0.0;
    double crack_time = 0.0;
    float lpf_state = 0.0f;
    uint64_t born_seq = 0;
    int64_t cached_block = -1;
    int16_t decoded[65] = {};
    int64_t next_cached_block = -1;
    int16_t next_decoded[65] = {};
};

std::mutex g_bank_lock;
bool g_bank_tried = false;
bool g_bank_ok = false;
uint32_t g_bank_rate = 28000;
std::vector<uint8_t> g_bank_data;
std::vector<AdpClip> g_clips;
std::array<int, kClipHistLen> g_global_clip_hist{{-1, -1, -1, -1, -1, -1}};
std::array<uint32_t, 3> g_recent_frames{{0, 0, 0}};
uint32_t g_clip_hist_head = 0;
uint32_t g_frame_hist_head = 0;

float g_listener_pos[3] = {0.0f, 0.0f, 0.0f};
float g_listener_front[3] = {0.0f, 0.0f, 1.0f};
float g_listener_top[3] = {0.0f, 1.0f, 0.0f};
std::array<CustomVoice, kMaxCustomVoices> g_custom_voices{};
uint64_t g_voice_seq = 0;

uint32_t ReadU32LE(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}

void EnsureBankLoadedLocked() {
    if (g_bank_tried) return;
    g_bank_tried = true;
    size_t sz = 0;
    void* raw = SDL_LoadFile("sfx/blasts.adp", &sz);
    if (!raw || sz < kAdpHeaderBytes) {
        if (raw) SDL_free(raw);
        LOGW("blast_audio: sfx/blasts.adp not found or invalid");
        return;
    }
    const uint8_t* bytes = static_cast<const uint8_t*>(raw);
    if (std::memcmp(bytes, "BLSP", 4) != 0) {
        SDL_free(raw);
        LOGW("blast_audio: invalid magic in sfx/blasts.adp");
        return;
    }
    uint32_t rate = ReadU32LE(bytes + 4);
    uint32_t count = ReadU32LE(bytes + 8);
    if (rate < 8000 || rate > 96000 || count == 0 || count > 256 ||
        kAdpHeaderBytes + size_t(count) * kAdpEntryBytes > sz) {
        SDL_free(raw);
        LOGW("blast_audio: malformed header in sfx/blasts.adp");
        return;
    }
    g_bank_rate = rate;
    g_bank_data.assign(bytes, bytes + sz);
    SDL_free(raw);

    g_clips.reserve(count);
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t* e = g_bank_data.data() + kAdpHeaderBytes + size_t(i) * kAdpEntryBytes;
        AdpClip c;
        c.dist = e[0];
        c.power = e[1];
        c.variant = e[2];
        c.offset = ReadU32LE(e + 4);
        c.bytes = ReadU32LE(e + 8);
        c.frames = ReadU32LE(e + 12);
        if (c.offset + c.bytes <= g_bank_data.size() && c.bytes >= sound::kAdpcmBlockBytes && c.frames > 0) {
            g_clips.push_back(c);
        }
    }
    g_bank_ok = !g_clips.empty();
    LOGI("blast_audio: loaded sfx/blasts.adp (%zu clips, %u Hz, %.2f MB)",
         g_clips.size(), g_bank_rate, double(g_bank_data.size()) / (1024.0 * 1024.0));
}

bool InClipHistory(int cid) {
    for (int prev : g_global_clip_hist) {
        if (prev == cid) return true;
    }
    return false;
}

bool InRecentFrames(uint32_t frames) {
    if (frames == 0) return false;
    for (uint32_t prev_f : g_recent_frames) {
        if (prev_f == frames) return true;
    }
    return false;
}

int PickClipIndexLocked(uint8_t dist_band, uint8_t power_val, float rand_amt) {
    if (g_clips.empty()) return -1;
    int target_p = std::clamp(int(power_val), 5, 7);
    int d_idx = std::min<int>(dist_band, 2);

    // Gather matching distance-band clips across target power and, if anti-repeat is active,
    // also neighbor power levels so rapid consecutive explosions never repeat any clip or duplicate length.
    int pool[32];
    int pool_n = 0;

    auto append_matching = [&](int d_filter, int p_min, int p_max, bool check_hist, bool check_frames) {
        for (int i = 0; i < int(g_clips.size()) && pool_n < 32; i++) {
            const AdpClip& c = g_clips[size_t(i)];
            if (d_filter >= 0 && int(c.dist) != d_filter) continue;
            if (int(c.power) < p_min || int(c.power) > p_max) continue;
            if (check_hist && InClipHistory(i)) continue;
            if (check_frames && InRecentFrames(c.frames)) continue;
            bool dup = false;
            for (int j = 0; j < pool_n; j++) {
                if (pool[j] == i) {
                    dup = true;
                    break;
                }
            }
            if (!dup) pool[pool_n++] = i;
        }
    };

    // Priority 1: exact dist band + exact power, strictly fresh clip AND distinct frame count
    append_matching(d_idx, target_p, target_p, true, true);
    // Priority 2: when randomization is enabled and strict pool < 2, widen to all power levels in same distance band
    if (pool_n < 2 && rand_amt > 0.20f) {
        append_matching(d_idx, 5, 7, true, true);
    }
    // Priority 3: allow exact/same frame-count clips only if not in global 6-clip history
    if (pool_n == 0) {
        append_matching(d_idx, 5, 7, true, false);
    }
    // Priority 4: widen across any clip not equal to very last clip
    if (pool_n == 0) {
        int very_last = g_global_clip_hist[(g_clip_hist_head + kClipHistLen - 1) % kClipHistLen];
        for (int i = 0; i < int(g_clips.size()) && pool_n < 32; i++) {
            if (i != very_last) pool[pool_n++] = i;
        }
    }
    if (pool_n == 0) pool[pool_n++] = 0;

    int pick = pool[std::min(pool_n - 1, int(Rand01() * float(pool_n)))];
    g_global_clip_hist[g_clip_hist_head] = pick;
    g_clip_hist_head = (g_clip_hist_head + 1) % kClipHistLen;
    g_recent_frames[g_frame_hist_head] = g_clips[size_t(pick)].frames;
    g_frame_hist_head = (g_frame_hist_head + 1) % uint32_t(g_recent_frames.size());
    return pick;
}

float SampleVoice(CustomVoice& v, const AdpClip& clip, uint32_t frame_idx) {
    uint32_t clamped = std::min(frame_idx, clip.frames - 1);
    uint32_t max_blocks = clip.bytes / sound::kAdpcmBlockBytes;
    uint32_t blk = std::min(clamped / sound::kAdpcmFrames, max_blocks - 1);
    uint32_t in_blk = clamped % sound::kAdpcmFrames;
    if (v.cached_block == int64_t(blk)) {
        return v.decoded[in_blk] / 32768.0f;
    }
    if (v.next_cached_block == int64_t(blk)) {
        std::memcpy(v.decoded, v.next_decoded, sizeof(v.decoded));
        v.cached_block = blk;
        return v.decoded[in_blk] / 32768.0f;
    }
    if (v.cached_block >= 0) {
        std::memcpy(v.next_decoded, v.decoded, sizeof(v.decoded));
        v.next_cached_block = v.cached_block;
    }
    const uint8_t* src = g_bank_data.data() + clip.offset + size_t(blk) * sound::kAdpcmBlockBytes;
    sound::DecodeBlock(src, 1, v.decoded);
    v.cached_block = int64_t(blk);
    return v.decoded[in_blk] / 32768.0f;
}

// Black-grade epicenter attenuation curve: thunderous full pressure plateau inside 14m,
// rolling gradually over 14..120m so distant explosions still carry heavy atmospheric rumble.
float CustomDistAttenuation(uint8_t dist_band, float d) {
    float base = 2.65f;
    if (dist_band == 1) base = 2.35f;
    else if (dist_band >= 2) base = 2.05f;
    if (d <= 12.0f) return base;
    float falloff = 1.0f / (1.0f + std::pow((d - 12.0f) / 34.0f, 1.32f));
    return std::clamp(base * falloff, 0.32f, base);
}

float SoftLimitBlast(float x) {
    float ax = std::fabs(x);
    if (ax <= 0.72f) return x;
    return std::copysign(0.72f + 0.26f * std::tanh((ax - 0.72f) / 0.42f), x);
}

float AzimuthDeg(const float d[3], const float front[3], const float right[3]) {
    float ahead = d[0] * front[0] + d[1] * front[1] + d[2] * front[2];
    float side = d[0] * right[0] + d[1] * right[1] + d[2] * right[2];
    float a = std::fabs(ahead), s = std::fabs(side);
    float deg = 0.0f;
    if (a > s) deg = 45.0f * s / a;
    else if (s > 0.0f) deg = 90.0f - 45.0f * a / s;
    if (ahead < 0.0f) deg = 180.0f - deg;
    return side < 0.0f ? -deg : deg;
}

}  // namespace

void MarkNativeBlastEvent() { g_last_blast_ns.store(NowNs(), std::memory_order_relaxed); }

void SetInNativeBlastCall(bool active) {
    g_in_native_blast = active;
    if (active) MarkNativeBlastEvent();
}

void NativeBlastJitter(float& out_pitch, float& out_gain, bool is_3d, bool is_oneshot,
                       uint32_t data_va, uint32_t play_frames) {
    out_pitch = 1.0f;
    out_gain = 1.0f;
    if (!is_oneshot) return;

    int64_t now = NowNs();
    int64_t last = g_last_blast_ns.load(std::memory_order_relaxed);
    bool in_window = (last != 0 && (now - last) <= kBlastWindowNs);
    bool valid_blast_len = (play_frames == 0 || play_frames < audio::kRate * 12);

    std::lock_guard<std::mutex> lock(g_native_lock);
    if (g_in_native_blast && valid_blast_len) {
        RememberBlastBuf(data_va);
    }
    bool known_blast = IsKnownBlastBuf(data_va);
    bool active = g_in_native_blast || known_blast || (in_window && valid_blast_len && (is_3d || play_frames > 1000));
    if (!active) return;

    float rand_amt = float(std::clamp(Opt().blast_sound_rand, 0u, 100u)) / 100.0f;
    if (rand_amt <= 0.01f) return;

    if (g_group_ns != 0 && (now - g_group_ns) <= kGroupWindowNs) {
        float micro_p = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.035f * rand_amt;
        float micro_g = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.05f * rand_amt;
        out_pitch = std::clamp(g_group_pitch * micro_p, 0.68f, 1.46f);
        out_gain = std::clamp(g_group_gain * micro_g, 0.72f, 1.24f);
        return;
    }

    float pitch = PickAntiRepeatPitch(rand_amt, 0.42f);
    float gain = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.14f * rand_amt;
    g_group_ns = now;
    g_group_pitch = pitch;
    g_group_gain = gain;
    out_pitch = pitch;
    out_gain = gain;
}

void SyncBlastListener(const float pos[3], const float front[3], const float top[3]) {
    if (!pos || !front || !top) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;
    std::lock_guard<std::mutex> lock(g_bank_lock);
    for (int i = 0; i < 3; i++) {
        g_listener_pos[i] = pos[i];
        g_listener_front[i] = front[i];
        g_listener_top[i] = top[i];
    }
}

void PlayCustomBlastSound(const float pos[3], uint32_t preset, float intensity) {
    if (!pos || preset == 0 || preset > 6) return;
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2])) return;

    std::lock_guard<std::mutex> lock(g_bank_lock);
    EnsureBankLoadedLocked();
    if (!g_bank_ok) return;

    float dx = pos[0] - g_listener_pos[0];
    float dy = pos[1] - g_listener_pos[1];
    float dz = pos[2] - g_listener_pos[2];
    float dist = std::sqrt(dx * dx + dy * dy + dz * dz);

    uint8_t dist_band = 0;
    if (dist >= 42.0f) dist_band = 2;
    else if (dist >= 16.0f) dist_band = 1;

    uint8_t power = 6;
    if (preset == 1 || preset == 5) power = (intensity > 1.35f) ? 6 : 5;
    else if (preset == 2 || preset == 6) power = (intensity > 1.35f) ? 7 : 6;
    else if (preset == 3 || preset == 4) power = 7;

    float rand_amt = float(std::clamp(Opt().blast_sound_rand, 0u, 100u)) / 100.0f;
    int clip_idx = PickClipIndexLocked(dist_band, power, rand_amt);
    if (clip_idx < 0 || clip_idx >= int(g_clips.size())) return;

    int slot = -1;
    uint64_t oldest_seq = UINT64_MAX;
    for (int i = 0; i < int(kMaxCustomVoices); i++) {
        if (!g_custom_voices[size_t(i)].active) {
            slot = i;
            break;
        }
        if (g_custom_voices[size_t(i)].born_seq < oldest_seq) {
            oldest_seq = g_custom_voices[size_t(i)].born_seq;
            slot = i;
        }
    }
    if (slot < 0) return;

    float pitch = 1.0f;
    float gain_jit = 1.0f;
    if (rand_amt > 0.01f) {
        std::lock_guard<std::mutex> nlock(g_native_lock);
        pitch = PickAntiRepeatPitch(rand_amt, 0.28f);
        gain_jit = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.14f * rand_amt;
    }

    CustomVoice& v = g_custom_voices[size_t(slot)];
    v = CustomVoice{};
    v.active = true;
    v.clip_idx = clip_idx;
    v.dist_band = dist_band;
    v.preset = uint8_t(preset);
    v.pos[0] = pos[0];
    v.pos[1] = pos[1];
    v.pos[2] = pos[2];
    v.frame_pos = 0.0;
    v.step = double(g_bank_rate) * double(pitch) / double(audio::kRate);
    float preset_boost = (preset == 3 || preset == 4) ? 1.28f : ((preset == 2 || preset == 6) ? 1.12f : 1.02f);
    v.gain = std::clamp(preset_boost * std::clamp(intensity, 0.70f, 1.50f) * gain_jit, 0.65f, 1.75f);
    v.current_gain = v.gain * CustomDistAttenuation(dist_band, dist);
    v.sub_weight = (preset == 3 || preset == 4) ? 1.35f : ((preset == 2 || preset == 6) ? 1.12f : 0.94f);
    v.sub_phase = 0.0;
    v.crack_time = 0.0;
    v.lpf_state = 0.0f;
    v.born_seq = ++g_voice_seq;
}

void RenderCustomBlastAudio(float* out, float* send, uint32_t frames) {
    if (!out || !frames) return;
    std::lock_guard<std::mutex> lock(g_bank_lock);
    if (!g_bank_ok) return;

    bool any_active = false;
    for (const CustomVoice& v : g_custom_voices) {
        if (v.active) {
            any_active = true;
            break;
        }
    }
    if (!any_active) return;

    float front[3] = {g_listener_front[0], g_listener_front[1], g_listener_front[2]};
    float fl = std::sqrt(front[0] * front[0] + front[1] * front[1] + front[2] * front[2]);
    if (fl > 0.001f) { front[0] /= fl; front[1] /= fl; front[2] /= fl; }
    else { front[0] = 0.0f; front[1] = 0.0f; front[2] = 1.0f; }

    float right[3] = {
        g_listener_top[1] * front[2] - g_listener_top[2] * front[1],
        g_listener_top[2] * front[0] - g_listener_top[0] * front[2],
        g_listener_top[0] * front[1] - g_listener_top[1] * front[0],
    };
    float rl = std::sqrt(right[0] * right[0] + right[1] * right[1] + right[2] * right[2]);
    if (rl > 0.001f) { right[0] /= rl; right[1] /= rl; right[2] /= rl; }
    else { right[0] = 1.0f; right[1] = 0.0f; right[2] = 0.0f; }

    bool surround = audio::IsSurround();
    bool mono = audio::IsMono();
    const double dt_sample = 1.0 / double(audio::kRate);

    for (CustomVoice& v : g_custom_voices) {
        if (!v.active) continue;
        if (v.clip_idx < 0 || v.clip_idx >= int(g_clips.size())) {
            v.active = false;
            continue;
        }
        const AdpClip& clip = g_clips[size_t(v.clip_idx)];

        float d[3] = {
            v.pos[0] - g_listener_pos[0],
            v.pos[1] - g_listener_pos[1],
            v.pos[2] - g_listener_pos[2],
        };
        float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        float target_gain = v.gain * CustomDistAttenuation(v.dist_band, dist);
        float gain_step = (target_gain - v.current_gain) / float(frames);

        // Distance-based atmospheric LPF cutoff (crisp/full bandwidth up close, deeper air-absorbed thunder afar)
        float dist_far = std::clamp((dist - 12.0f) / 78.0f, 0.0f, 1.0f);
        float lpf_alpha = 1.0f - dist_far * 0.72f;  // 1.0 close -> 0.28 far

        float level[3] = {d[0], 0.0f, d[2]};
        float az_deg = AzimuthDeg(level, front, right);
        float az_rad = az_deg * (3.14159265f / 180.0f);
        float pan = std::sin(az_rad) * std::clamp(dist / 3.0f, 0.0f, 1.0f);

        float l_share = 0.7071f;
        float r_share = 0.7071f;
        if (!mono) {
            float ang = (pan + 1.0f) * (3.14159265f * 0.25f);
            l_share = std::cos(ang);
            r_share = std::sin(ang);
        }
        float front_share = 1.0f;
        float back_share = 0.0f;
        if (surround) {
            float back = std::clamp(std::fabs(az_deg) / 90.0f - 0.5f, 0.0f, 1.0f);
            if (dist < 0.5f) back = ((back - 0.5f) * dist + 1.0f) * 0.5f;
            front_share = std::sqrt(1.0f - back);
            back_share = std::sqrt(back);
        }

        // Far explosions throw deeper reverb roll across levels just like Black
        float reverb_amt = std::clamp(0.42f + dist_far * 0.42f, 0.40f, 0.84f);
        double sub_dur = (v.preset == 3 || v.preset == 4) ? 0.92 : 0.66;

        for (uint32_t i = 0; i < frames; i++) {
            uint32_t f0 = uint32_t(v.frame_pos);
            if (f0 >= clip.frames) {
                v.active = false;
                break;
            }
            float s0 = SampleVoice(v, clip, f0);
            float s1 = (f0 + 1 < clip.frames) ? SampleVoice(v, clip, f0 + 1) : s0;
            float frac = float(v.frame_pos - double(f0));
            float raw_sample = s0 + (s1 - s0) * frac;

            // Smooth distance LPF
            v.lpf_state += lpf_alpha * (raw_sample - v.lpf_state);
            float shaped = v.lpf_state;

            // Synthesized EXPBASS seismic chest thump (38..84 Hz fundamental + 2x warm harmonic for mobile speakers)
            // + crisp initial shockwave pressure crack, mixed into stereo FrontLeft/FrontRight (not silently dropped in Sub!).
            float sub_add = 0.0f;
            if (v.crack_time < sub_dur) {
                double t = v.crack_time;
                double decay = std::exp(-t * 3.9) * (1.0 - std::exp(-t * 240.0));
                double freq = 37.0 + 47.0 * std::exp(-t * 8.5);
                v.sub_phase += freq * dt_sample * 6.28318530718;
                double thump = std::sin(v.sub_phase) + 0.30 * std::sin(v.sub_phase * 2.0);
                double shock = (t < 0.022) ? (1.0 - t / 0.022) * std::sin(t * 920.0) * 0.45 * (1.0f - dist_far * 0.65f)
                                           : 0.0;
                sub_add = float((thump * decay * 0.48 + shock) * v.sub_weight);
                v.crack_time += dt_sample;
            }

            v.current_gain += gain_step;
            float body_amp = shaped * v.current_gain;
            float bass_amp = sub_add * std::clamp(v.current_gain * 0.62f, 0.16f, 1.35f);
            float mono_sub = bass_amp * 0.7071f;

            float* dst = out + i * audio::kChannels;
            dst[audio::FrontLeft] = SoftLimitBlast(dst[audio::FrontLeft] + body_amp * l_share * front_share + mono_sub);
            dst[audio::FrontRight] = SoftLimitBlast(dst[audio::FrontRight] + body_amp * r_share * front_share + mono_sub);
            if (surround) {
                dst[audio::BackLeft] = SoftLimitBlast(dst[audio::BackLeft] + body_amp * l_share * back_share);
                dst[audio::BackRight] = SoftLimitBlast(dst[audio::BackRight] + body_amp * r_share * back_share);
                dst[audio::Centre] = SoftLimitBlast(dst[audio::Centre] + body_amp * 0.25f * front_share);
                dst[audio::Sub] = SoftLimitBlast(dst[audio::Sub] + bass_amp * 0.95f + body_amp * 0.45f);
            }
            if (send) send[i] += body_amp * reverb_amt + bass_amp * 0.28f;

            v.frame_pos += v.step;
        }
        v.current_gain = target_gain;
    }
}

}  // namespace game
