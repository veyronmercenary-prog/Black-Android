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

constexpr uint32_t kHistoryLen = 8;
constexpr int64_t kBlastWindowNs = 180'000'000ll;   // covers next-tick cue dispatch
constexpr int64_t kGroupWindowNs = 32'000'000ll;    // sub-layers started together belong to one blast
constexpr uint32_t kMaxKnownBuffers = 128;
constexpr uint32_t kMaxCustomVoices = 12;
constexpr size_t kAdpHeaderBytes = 12;
constexpr size_t kAdpEntryBytes = 16;

thread_local bool g_in_native_blast = false;
std::atomic<int64_t> g_last_blast_ns{0};

std::mutex g_native_lock;
uint64_t g_rng = 0xD1B54A32D192ED03ull;
std::array<float, kHistoryLen> g_pitch_hist{};
uint32_t g_hist_head = 0;
uint32_t g_hist_filled = 0;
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
    g_rng ^= uint64_t(NowNs());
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

float PickAntiRepeatPitch(float rand_amt, float max_octaves) {
    float best_pitch = 1.0f;
    float best_score = -1.0f;
    for (int i = 0; i < 16; i++) {
        float u = Rand01();
        float cand = std::exp2((u * 2.0f - 1.0f) * max_octaves * rand_amt);
        if (g_hist_filled == 0) {
            best_pitch = cand;
            break;
        }
        float min_sep = 99.0f;
        for (uint32_t h = 0; h < g_hist_filled; h++) {
            float prev = g_pitch_hist[(g_hist_head + kHistoryLen - 1 - h) % kHistoryLen];
            float sep = std::fabs(cand - prev);
            // weight recent blasts more heavily so consecutive sounds never feel alike
            float weight = (h == 0) ? 0.55f : (h == 1 ? 0.72f : 1.0f);
            sep *= weight;
            if (sep < min_sep) min_sep = sep;
        }
        if (min_sep > best_score) {
            best_score = min_sep;
            best_pitch = cand;
        }
    }
    g_pitch_hist[g_hist_head] = best_pitch;
    g_hist_head = (g_hist_head + 1) % kHistoryLen;
    if (g_hist_filled < kHistoryLen) g_hist_filled++;
    return best_pitch;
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
    float pos[3] = {};
    double frame_pos = 0.0;
    double step = 1.0;
    float gain = 1.0f;
    float current_gain = 1.0f;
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
int g_last_clip[3][3] = {{-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}};
int g_prev_clip[3][3] = {{-1, -1, -1}, {-1, -1, -1}, {-1, -1, -1}};
int g_global_last_clip = -1;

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

int PickClipIndexLocked(uint8_t dist_band, uint8_t power_val, float rand_amt) {
    int p_idx = std::clamp(int(power_val) - 5, 0, 2);
    int d_idx = std::min<int>(dist_band, 2);

    // When blast sound randomization is high, occasionally vary adjacent power level for extra punch diversity
    int chosen_p = p_idx;
    if (rand_amt > 0.35f && Rand01() < 0.28f * rand_amt) {
        int shift = (Rand01() < 0.5f) ? -1 : 1;
        chosen_p = std::clamp(p_idx + shift, 0, 2);
    }

    int matching[16];
    int match_n = 0;
    for (int i = 0; i < int(g_clips.size()) && match_n < 16; i++) {
        if (g_clips[size_t(i)].dist == d_idx && int(g_clips[size_t(i)].power) == chosen_p + 5) {
            matching[match_n++] = i;
        }
    }
    if (match_n == 0) {
        for (int i = 0; i < int(g_clips.size()) && match_n < 16; i++) {
            if (g_clips[size_t(i)].dist == d_idx) matching[match_n++] = i;
        }
    }
    if (match_n == 0) return g_clips.empty() ? -1 : 0;
    if (match_n == 1) return matching[0];

    int last = g_last_clip[d_idx][chosen_p];
    int prev = g_prev_clip[d_idx][chosen_p];

    // Collect candidates strictly excluding the last two played in this bucket (so all 3 rotate cleanly)
    int fresh[16];
    int fresh_n = 0;
    for (int k = 0; k < match_n; k++) {
        int cid = matching[k];
        if (cid != last && cid != prev && cid != g_global_last_clip) fresh[fresh_n++] = cid;
    }
    if (fresh_n == 0) {
        for (int k = 0; k < match_n; k++) {
            int cid = matching[k];
            if (cid != last && cid != g_global_last_clip) fresh[fresh_n++] = cid;
        }
    }
    if (fresh_n == 0) {
        for (int k = 0; k < match_n; k++) {
            int cid = matching[k];
            if (cid != last) fresh[fresh_n++] = cid;
        }
    }
    int pick = fresh_n > 0 ? fresh[std::min(fresh_n - 1, int(Rand01() * float(fresh_n)))] : matching[0];
    g_prev_clip[d_idx][chosen_p] = last;
    g_last_clip[d_idx][chosen_p] = pick;
    g_global_last_clip = pick;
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

float CustomDistAttenuation(uint8_t dist_band, float d) {
    switch (dist_band) {
        case 0:  // close (<18m)
            return std::clamp(1.0f / (1.0f + std::max(0.0f, d - 6.0f) * 0.042f), 0.35f, 1.0f);
        case 1:  // medium (18..45m)
            return std::clamp(0.95f / (1.0f + std::max(0.0f, d - 18.0f) * 0.022f), 0.25f, 0.96f);
        default:  // far (>=45m)
            return std::clamp(0.88f / (1.0f + std::max(0.0f, d - 45.0f) * 0.0085f), 0.16f, 0.88f);
    }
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

    // Group sub-layers triggered by the exact same explosion within 32ms so a single blast updates
    // history ONCE and all its layers (crack + low-end + debris) stay musically coherent.
    if (g_group_ns != 0 && (now - g_group_ns) <= kGroupWindowNs) {
        float micro_p = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.035f * rand_amt;
        float micro_g = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.05f * rand_amt;
        out_pitch = std::clamp(g_group_pitch * micro_p, 0.68f, 1.46f);
        out_gain = std::clamp(g_group_gain * micro_g, 0.72f, 1.24f);
        return;
    }

    float pitch = PickAntiRepeatPitch(rand_amt, 0.45f);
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
    if (dist >= 45.0f) dist_band = 2;
    else if (dist >= 18.0f) dist_band = 1;

    uint8_t power = 6;
    if (preset == 1 || preset == 5) power = (intensity > 1.38f) ? 6 : 5;
    else if (preset == 2 || preset == 6) power = (intensity > 1.38f) ? 7 : 6;
    else if (preset == 3 || preset == 4) power = 7;

    float rand_amt = float(std::clamp(Opt().blast_sound_rand, 0u, 100u)) / 100.0f;
    int clip_idx = PickClipIndexLocked(dist_band, power, rand_amt);
    if (clip_idx < 0 || clip_idx >= int(g_clips.size())) return;

    // Pick a free voice slot, or steal the oldest slot if all 12 are active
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
        pitch = PickAntiRepeatPitch(rand_amt, 0.24f);
        gain_jit = 1.0f + (Rand01() * 2.0f - 1.0f) * 0.12f * rand_amt;
    }

    CustomVoice& v = g_custom_voices[size_t(slot)];
    v = CustomVoice{};
    v.active = true;
    v.clip_idx = clip_idx;
    v.dist_band = dist_band;
    v.pos[0] = pos[0];
    v.pos[1] = pos[1];
    v.pos[2] = pos[2];
    v.frame_pos = 0.0;
    v.step = double(g_bank_rate) * double(pitch) / double(audio::kRate);
    float preset_boost = (preset == 3 || preset == 4) ? 1.15f : (preset == 1 ? 0.96f : 1.05f);
    v.gain = std::clamp(preset_boost * std::clamp(intensity, 0.65f, 1.45f) * gain_jit, 0.50f, 1.55f);
    v.current_gain = v.gain * CustomDistAttenuation(dist_band, dist);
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

    // Listener basis (matches sound/mixer.cpp Locate convention)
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

        float level[3] = {d[0], 0.0f, d[2]};
        float az_deg = AzimuthDeg(level, front, right);
        float az_rad = az_deg * (3.14159265f / 180.0f);
        float pan = std::sin(az_rad);
        float near_blend = std::clamp(dist / 2.5f, 0.0f, 1.0f);
        pan *= near_blend;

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

        for (uint32_t i = 0; i < frames; i++) {
            uint32_t f0 = uint32_t(v.frame_pos);
            if (f0 >= clip.frames) {
                v.active = false;
                break;
            }
            float s0 = SampleVoice(v, clip, f0);
            float s1 = (f0 + 1 < clip.frames) ? SampleVoice(v, clip, f0 + 1) : s0;
            float frac = float(v.frame_pos - double(f0));
            float sample = s0 + (s1 - s0) * frac;

            v.current_gain += gain_step;
            float amp = sample * v.current_gain;
            float* dst = out + i * audio::kChannels;
            dst[audio::FrontLeft] += amp * l_share * front_share;
            dst[audio::FrontRight] += amp * r_share * front_share;
            if (surround) {
                dst[audio::BackLeft] += amp * l_share * back_share;
                dst[audio::BackRight] += amp * r_share * back_share;
                dst[audio::Centre] += amp * 0.22f * front_share;
                dst[audio::Sub] += amp * 0.42f;
            }
            if (send) send[i] += amp * 0.34f;

            v.frame_pos += v.step;
        }
        v.current_gain = target_gain;
    }
}

}  // namespace game
