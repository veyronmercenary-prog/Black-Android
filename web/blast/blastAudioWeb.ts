import type { BlastPresetId } from './blastSim';

export interface BlastClipDef {
  url: string;
  dist: 'close' | 'medium' | 'far';
  power: 5 | 6 | 7;
  variant: 1 | 2 | 3;
}

const BLAST_CLIPS: readonly BlastClipDef[] = [
  { url: '/assets/aistudio/explode_close_power_5_1_0dbe99c2.ogg', dist: 'close', power: 5, variant: 1 },
  { url: '/assets/aistudio/explode_close_power_5_2_0c8a1d95.ogg', dist: 'close', power: 5, variant: 2 },
  { url: '/assets/aistudio/explode_close_power_5_3_ca1a884c.ogg', dist: 'close', power: 5, variant: 3 },
  { url: '/assets/aistudio/explode_close_power_6_1_adafcfe9.ogg', dist: 'close', power: 6, variant: 1 },
  { url: '/assets/aistudio/explode_close_power_6_2_d3092e64.ogg', dist: 'close', power: 6, variant: 2 },
  { url: '/assets/aistudio/explode_close_power_6_3_91012cbc.ogg', dist: 'close', power: 6, variant: 3 },
  { url: '/assets/aistudio/explode_close_power_7_1_021b9246.ogg', dist: 'close', power: 7, variant: 1 },
  { url: '/assets/aistudio/explode_close_power_7_2_8e2b82f6.ogg', dist: 'close', power: 7, variant: 2 },
  { url: '/assets/aistudio/explode_close_power_7_3_861daed1.ogg', dist: 'close', power: 7, variant: 3 },
  { url: '/assets/aistudio/explode_medium_power_5_1_95dc5b90.ogg', dist: 'medium', power: 5, variant: 1 },
  { url: '/assets/aistudio/explode_medium_power_5_2_52f01ba3.ogg', dist: 'medium', power: 5, variant: 2 },
  { url: '/assets/aistudio/explode_medium_power_5_3_3209f0bb.ogg', dist: 'medium', power: 5, variant: 3 },
  { url: '/assets/aistudio/explode_medium_power_6_1_58ad6c68.ogg', dist: 'medium', power: 6, variant: 1 },
  { url: '/assets/aistudio/explode_medium_power_6_2_c22190c5.ogg', dist: 'medium', power: 6, variant: 2 },
  { url: '/assets/aistudio/explode_medium_power_6_3_edadf3c2.ogg', dist: 'medium', power: 6, variant: 3 },
  { url: '/assets/aistudio/explode_medium_power_7_1_f9cafc40.ogg', dist: 'medium', power: 7, variant: 1 },
  { url: '/assets/aistudio/explode_medium_power_7_2_c81a9456.ogg', dist: 'medium', power: 7, variant: 2 },
  { url: '/assets/aistudio/explode_medium_power_7_3_6e0220ee.ogg', dist: 'medium', power: 7, variant: 3 },
  { url: '/assets/aistudio/explode_far_power_5_1_1d41f31e.ogg', dist: 'far', power: 5, variant: 1 },
  { url: '/assets/aistudio/explode_far_power_5_2_662fb13b.ogg', dist: 'far', power: 5, variant: 2 },
  { url: '/assets/aistudio/explode_far_power_5_3_c13dbb8b.ogg', dist: 'far', power: 5, variant: 3 },
  { url: '/assets/aistudio/explode_far_power_6_1_e2681b3d.ogg', dist: 'far', power: 6, variant: 1 },
  { url: '/assets/aistudio/explode_far_power_6_2_6768064d.ogg', dist: 'far', power: 6, variant: 2 },
  { url: '/assets/aistudio/explode_far_power_6_3_ee65c67c.ogg', dist: 'far', power: 6, variant: 3 },
  { url: '/assets/aistudio/explode_far_power_7_1_888e39f8.ogg', dist: 'far', power: 7, variant: 1 },
  { url: '/assets/aistudio/explode_far_power_7_2_c57622f7.ogg', dist: 'far', power: 7, variant: 2 },
  { url: '/assets/aistudio/explode_far_power_7_3_c63baece.ogg', dist: 'far', power: 7, variant: 3 },
];

export interface LastPlayedAudioInfo {
  clipLabel: string;
  pitch: number;
  distance: number;
}

class BlastAudioWebEngine {
  private ctx: AudioContext | null = null;
  private masterGain: GainNode | null = null;
  private reverbNode: ConvolverNode | null = null;
  private buffers = new Map<string, AudioBuffer>();
  private loading = false;
  private muted = false;
  private volume = 0.85;
  private soundRand = 0.8;

  private binHistory: number[] = [];
  private clipHistory: number[] = [];
  private sampleLenHistory: number[] = [];
  public lastPlayed: LastPlayedAudioInfo | null = null;

  public setMuted(muted: boolean): void {
    this.muted = muted;
    if (this.masterGain && this.ctx) {
      this.masterGain.gain.setTargetAtTime(muted ? 0 : this.volume, this.ctx.currentTime, 0.02);
    }
  }

  public setVolume(v: number): void {
    this.volume = Math.max(0, Math.min(1, v));
    if (this.masterGain && this.ctx) {
      this.masterGain.gain.setTargetAtTime(this.muted ? 0 : this.volume, this.ctx.currentTime, 0.02);
    }
  }

  public setSoundRand(pct: number): void {
    this.soundRand = Math.max(0, Math.min(1, pct / 100));
  }

  public async unlockAndPreload(): Promise<void> {
    if (typeof window === 'undefined') return;
    const AudioCtx = window.AudioContext || (window as unknown as { webkitAudioContext?: typeof AudioContext }).webkitAudioContext;
    if (!AudioCtx) return;

    if (!this.ctx) {
      this.ctx = new AudioCtx();
      const compressor = this.ctx.createDynamicsCompressor();
      compressor.threshold.value = -10;
      compressor.knee.value = 12;
      compressor.ratio.value = 6;
      compressor.attack.value = 0.002;
      compressor.release.value = 0.22;

      this.masterGain = this.ctx.createGain();
      this.masterGain.gain.value = this.muted ? 0 : this.volume;
      this.masterGain.connect(compressor);
      compressor.connect(this.ctx.destination);

      this.reverbNode = this.createWarehouseReverb(this.ctx);
      const revWet = this.ctx.createGain();
      revWet.gain.value = 0.26;
      this.reverbNode.connect(revWet);
      revWet.connect(this.masterGain);
    }

    if (this.ctx.state === 'suspended') {
      try {
        await this.ctx.resume();
      } catch {
        // Autoplay policy may wait for direct click
      }
    }

    if (!this.loading && this.buffers.size < BLAST_CLIPS.length) {
      this.loading = true;
      void this.preloadAll();
    }
  }

  private createWarehouseReverb(ctx: AudioContext): ConvolverNode {
    const length = Math.floor(ctx.sampleRate * 1.45);
    const impulse = ctx.createBuffer(2, length, ctx.sampleRate);
    for (let ch = 0; ch < 2; ch++) {
      const data = impulse.getChannelData(ch);
      for (let i = 0; i < length; i++) {
        const t = i / length;
        const env = Math.pow(1 - t, 2.6);
        data[i] = (Math.random() * 2 - 1) * env * 0.45;
      }
    }
    const conv = ctx.createConvolver();
    conv.buffer = impulse;
    return conv;
  }

  private async preloadAll(): Promise<void> {
    if (!this.ctx) return;
    await Promise.all(
      BLAST_CLIPS.map(async (clip) => {
        if (this.buffers.has(clip.url)) return;
        try {
          const resp = await fetch(clip.url);
          if (!resp.ok) return;
          const arr = await resp.arrayBuffer();
          const decoded = await this.ctx!.decodeAudioData(arr);
          this.buffers.set(clip.url, decoded);
        } catch {
          // Ignore transient fetch/decode failure cleanly
        }
      }),
    );
  }

  private pickAntiRepeatPitch(maxOctaves = 0.36): number {
    const numBins = 9;
    const recent = new Set(this.binHistory);
    const lastBin = this.binHistory.length > 0 ? this.binHistory[this.binHistory.length - 1] : -1;
    let cands: number[] = [];
    for (let b = 0; b < numBins; b++) {
      if (!recent.has(b)) cands.push(b);
    }
    if (cands.length === 0) {
      cands = Array.from({ length: numBins }, (_, i) => i).filter((b) => b !== lastBin);
    }
    let chosen = cands[Math.floor(Math.random() * cands.length)] ?? 4;
    if (cands.length > 2 && lastBin >= 0 && Math.abs(chosen - lastBin) <= 1) {
      chosen = cands[Math.floor(Math.random() * cands.length)] ?? chosen;
    }
    this.binHistory.push(chosen);
    if (this.binHistory.length > 5) this.binHistory.shift();

    const normCenter = ((chosen + 0.5) / numBins) * 2 - 1;
    const jitter = (Math.random() - 0.5) * (1.8 / numBins);
    const oct = Math.max(-1, Math.min(1, normCenter + jitter)) * maxOctaves * this.soundRand;
    return Math.pow(2, oct);
  }

  private pickClip(distBand: 'close' | 'medium' | 'far', targetPower: 5 | 6 | 7): number {
    const histSet = new Set(this.clipHistory);
    const lenSet = new Set(this.sampleLenHistory);

    const match = (strictPower: boolean, checkHist: boolean, checkLen: boolean): number[] => {
      const out: number[] = [];
      for (let i = 0; i < BLAST_CLIPS.length; i++) {
        const c = BLAST_CLIPS[i];
        if (c.dist !== distBand) continue;
        if (strictPower && c.power !== targetPower) continue;
        if (checkHist && histSet.has(i)) continue;
        const buf = this.buffers.get(c.url);
        if (checkLen && buf && lenSet.has(buf.length)) continue;
        out.push(i);
      }
      return out;
    };

    let pool = match(true, true, true);
    if (pool.length < 2 && this.soundRand > 0.2) pool = match(false, true, true);
    if (pool.length === 0) pool = match(false, true, false);
    if (pool.length === 0) {
      const lastIdx = this.clipHistory[this.clipHistory.length - 1] ?? -1;
      pool = BLAST_CLIPS.map((_, i) => i).filter((i) => i !== lastIdx);
    }

    const pick = pool[Math.floor(Math.random() * pool.length)] ?? 0;
    this.clipHistory.push(pick);
    if (this.clipHistory.length > 6) this.clipHistory.shift();

    const buf = this.buffers.get(BLAST_CLIPS[pick].url);
    if (buf) {
      this.sampleLenHistory.push(buf.length);
      if (this.sampleLenHistory.length > 3) this.sampleLenHistory.shift();
    }
    return pick;
  }

  public playBlast(
    pos: readonly [number, number, number],
    cameraPos: readonly [number, number, number],
    preset: BlastPresetId,
    intensity = 1.0,
  ): void {
    if (this.muted || !this.ctx || !this.masterGain || this.ctx.state !== 'running') return;

    const dx = pos[0] - cameraPos[0];
    const dy = pos[1] - cameraPos[1];
    const dz = pos[2] - cameraPos[2];
    const dist = Math.hypot(dx, dy, dz);
    const distBand: 'close' | 'medium' | 'far' = dist >= 42 ? 'far' : dist >= 16 ? 'medium' : 'close';

    let power: 5 | 6 | 7 = 6;
    if (preset === 1 || preset === 5) power = intensity > 1.35 ? 6 : 5;
    else if (preset === 3 || preset === 4) power = 7;

    const clipIdx = this.pickClip(distBand, power);
    const clip = BLAST_CLIPS[clipIdx];
    const pitch = this.pickAntiRepeatPitch(0.36);

    const now = this.ctx.currentTime;
    const attenuation = dist <= 12 ? 1.0 : Math.max(0.28, 1.0 / (1.0 + Math.pow((dist - 12) / 34, 1.28)));
    const gainVal = Math.min(1.8, (distBand === 'close' ? 1.22 : distBand === 'medium' ? 1.08 : 0.94) * attenuation * intensity);

    // Pan & distance LPF
    const pan = Math.max(-0.85, Math.min(0.85, dx / Math.max(8, dist)));
    const panner = this.ctx.createStereoPanner();
    panner.pan.value = pan;

    const lpf = this.ctx.createBiquadFilter();
    lpf.type = 'lowpass';
    lpf.frequency.value = Math.max(1200, Math.min(18000, 18000 - dist * 240));

    const voiceGain = this.ctx.createGain();
    voiceGain.gain.setValueAtTime(gainVal, now);

    lpf.connect(panner);
    panner.connect(voiceGain);
    voiceGain.connect(this.masterGain);
    if (this.reverbNode) voiceGain.connect(this.reverbNode);

    const buf = this.buffers.get(clip.url);
    if (buf) {
      const src = this.ctx.createBufferSource();
      src.buffer = buf;
      src.playbackRate.value = pitch;
      src.connect(lpf);
      src.start(now);
    }

    // Sub-bass chest thump (84 -> 37 Hz) matching Black's boom punch
    const subWeight = preset === 3 || preset === 4 ? 1.35 : preset === 2 || preset === 6 ? 1.15 : 0.95;
    const subOsc = this.ctx.createOscillator();
    const subGain = this.ctx.createGain();
    subOsc.type = 'sine';
    subOsc.frequency.setValueAtTime(84, now);
    subOsc.frequency.exponentialRampToValueAtTime(37, now + 0.34);
    subGain.gain.setValueAtTime(0.001, now);
    subGain.gain.linearRampToValueAtTime(0.46 * attenuation * subWeight, now + 0.014);
    subGain.gain.exponentialRampToValueAtTime(0.001, now + 0.42);
    subOsc.connect(subGain);
    subGain.connect(this.masterGain);
    subOsc.start(now);
    subOsc.stop(now + 0.45);

    this.lastPlayed = {
      clipLabel: `${clip.dist.toUpperCase()} P${clip.power}-${clip.variant}`,
      pitch: Number(pitch.toFixed(2)),
      distance: Number(dist.toFixed(1)),
    };
  }

  public playImpactSpark(stage: number): void {
    if (this.muted || !this.ctx || !this.masterGain || this.ctx.state !== 'running') return;
    const now = this.ctx.currentTime;
    const osc = this.ctx.createOscillator();
    const gain = this.ctx.createGain();
    osc.type = stage >= 2 ? 'sawtooth' : 'triangle';
    osc.frequency.setValueAtTime(stage >= 2 ? 260 : 420, now);
    osc.frequency.exponentialRampToValueAtTime(85, now + 0.11);
    gain.gain.setValueAtTime(0.14, now);
    gain.gain.exponentialRampToValueAtTime(0.001, now + 0.12);
    osc.connect(gain);
    gain.connect(this.masterGain);
    osc.start(now);
    osc.stop(now + 0.13);
  }
}

export const blastAudioWeb = new BlastAudioWebEngine();
