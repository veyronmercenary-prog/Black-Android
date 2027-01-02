export type BlastPresetId = 1 | 2 | 3 | 4 | 5 | 6;

export interface PresetMeta {
  id: BlastPresetId;
  code: string;
  label: string;
  defaultRadius: number;
  summary: string;
}

export const BLAST_PRESETS: readonly PresetMeta[] = [
  { id: 1, code: 'RPG', label: 'RPG Warhead', defaultRadius: 5.5, summary: 'Compact amber fireball, tight grey plume, ~7.2s natural fade' },
  { id: 2, code: 'FUEL', label: 'Fuel Surge', defaultRadius: 7.5, summary: 'Round orange-crimson fireball, rolling secondary burst & ~9.2s fade' },
  { id: 3, code: 'TANK', label: 'Fuel Tank', defaultRadius: 11.0, summary: 'Massive compact BLEVE dome, ~11.5s fade & sweeping tendrils' },
  { id: 4, code: 'TRUCK', label: 'Truck (Tivliz)', defaultRadius: 10.5, summary: 'Thermite spark shower, embers, multi-stage bursts & ~10.8s fade' },
  { id: 5, code: 'BARREL', label: 'Oil Barrel', defaultRadius: 6.5, summary: 'Pressurized vertical geyser plume & tight billowing oil smoke' },
  { id: 6, code: 'CAR', label: 'Car Fuel', defaultRadius: 7.0, summary: 'Compact gasoline detonation with embers & ragged debris wakes' },
] as const;

export interface WeaponTestProfile {
  id: string;
  label: string;
  damage: number;
  radius: number;
  explosive: boolean;
}

export const TEST_WEAPONS: readonly WeaponTestProfile[] = [
  { id: 'pistol', label: '9mm Pistol', damage: 22, radius: 0, explosive: false },
  { id: 'rifle', label: 'AK-47', damage: 34, radius: 0, explosive: false },
  { id: 'shotgun', label: 'SPAS-12', damage: 64, radius: 0, explosive: false },
  { id: 'gl', label: 'Grenade Launcher', damage: 115, radius: 5.8, explosive: true },
  { id: 'rpg', label: 'RPG-7', damage: 180, radius: 7.2, explosive: true },
] as const;

export interface PresetProfile {
  sheetScale: number;
  sheetDur: number;
  flashSize: number;
  flashDur: number;
  shockSize: number;
  shockDur: number;
  smokeScale: number;
  smokeDur: number;
  soot: number;
  flashCol: [number, number, number];
  flameCol: [number, number, number];
  lobes: number;
  smokePuffs: number;
  sparks: number;
  jets: number;
  jetSpdMin: number;
  jetSpdMax: number;
  jetDrag: number;
  jetDurMin: number;
  jetDurMax: number;
  verticalBias: number;
}

// 0=sheet, 1=PBR smoke, 2=HDR flash/bloom, 3=shockwave ring, 4=molten spark/ember, 5=debris trail ribbon
export type SpriteRole = 0 | 1 | 2 | 3 | 4 | 5;

export interface SpriteParticle {
  pos: [number, number, number];
  vel: [number, number, number];
  gravity: number;
  drag: number;
  size0: number;
  size1: number;
  rot: number;
  rotVel: number;
  frame0: number;
  frame1: number;
  framePow: number;
  tint: [number, number, number];
  alpha: number;
  additive: number;
  role: SpriteRole;
  preset: BlastPresetId;
  dir: [number, number, number];
  seed: number;
  bounce: number;
  groundY: number;
  age: number;
  dur: number;
  slowLinger: boolean;
}

export interface FireJet {
  pos: [number, number, number];
  vel: [number, number, number];
  gravity: number;
  drag: number;
  groundY: number;
  sizeScale: number;
  delay: number;
  age: number;
  dur: number;
  emitAccum: number;
  emitStep: number;
  intensity: number;
  preset: BlastPresetId;
  heavySmoke: boolean;
}

export type BreachMaterial = 'concrete' | 'brick';
export type DebrisKind = 0 | 1 | 2 | 3; // 0=wall slab, 1=rebar/metal beam, 2=shrapnel plate, 3=masonry/brick

export interface DebrisChunk {
  pos: [number, number, number];
  prevPos: [number, number, number];
  vel: [number, number, number];
  halfExt: [number, number, number];
  rot: [number, number, number];
  rotVel: [number, number, number];
  shade: [number, number, number];
  groundY: number;
  age: number;
  dur: number;
  hot: number;
  seed: number;
  trailDist: number;
  kind: DebrisKind;
  bounces: number;
}

export interface FlashLight {
  pos: [number, number, number];
  color: [number, number, number];
  radius: number;
  peak: number;
  age: number;
  dur: number;
  seed: number;
}

export interface ScheduledBurst {
  delay: number;
  pos: [number, number, number];
  radius: number;
  preset: BlastPresetId;
  intensity: number;
  groundY: number;
  normal: [number, number, number] | null;
}

export interface BlastSpriteInstance {
  pos: [number, number, number];
  size: number;
  rot: number;
  frame: number;
  alpha: number;
  additive: number;
  role: SpriteRole;
  preset: BlastPresetId;
  dir: [number, number, number];
  tint: [number, number, number];
  seed: number;
  viewZ: number;
}

export interface BlastDebrisInstance {
  pos: [number, number, number];
  halfExt: [number, number, number];
  rot: [number, number, number];
  shade: [number, number, number];
  alpha: number;
  hot: number;
  seed: number;
  kind: DebrisKind;
}

export interface BlastLightInstance {
  pos: [number, number, number];
  radius: number;
  color: [number, number, number];
  intensity: number;
}

export interface BlastDrawBatch {
  sprites: BlastSpriteInstance[];
  debris: BlastDebrisInstance[];
  lights: BlastLightInstance[];
}

export interface WallFuelState {
  hp: number;
  maxHp: number;
  stage: 0 | 1 | 2 | 3;
  destroyed: boolean;
  leakPoints: Array<{ pos: [number, number, number]; normal: [number, number, number] }>;
  leakEmitAccum: number;
}

export interface BlastSimEvent {
  type: 'blast' | 'secondary' | 'warning' | 'breach';
  pos: [number, number, number];
  preset: BlastPresetId;
  intensity: number;
  stage?: number;
}

export interface BurnSite {
  pos: [number, number, number];
  remain: number;
  fireAccum: number;
  smokeAccum: number;
  seed: number;
}

export interface BlastSimState {
  rng: number;
  sprites: SpriteParticle[];
  jets: FireJet[];
  debris: DebrisChunk[];
  lights: FlashLight[];
  bursts: ScheduledBurst[];
  burnSites: BurnSite[];
  wall: WallFuelState;
  elapsed: number;
  lastDetonationPos: [number, number, number];
  pendingEvents: BlastSimEvent[];
}

const TWO_PI = Math.PI * 2;
const MAX_SPRITE_FRAME = 238;
const MAX_ACTIVE_SPRITES = 2400;
const MAX_ACTIVE_JETS = 56;
const MAX_ACTIVE_DEBRIS = 240;
const MAX_ACTIVE_LIGHTS = 12;
const MAX_SCHEDULED_BURSTS = 32;
const MAX_EXPORT_LIGHTS = 4;

function clamp(v: number, lo: number, hi: number): number {
  return v < lo ? lo : v > hi ? hi : v;
}

export function createBlastSim(seed = 0x517cc1b7): BlastSimState {
  return {
    rng: seed >>> 0 || 1,
    sprites: [],
    jets: [],
    debris: [],
    lights: [],
    bursts: [],
    burnSites: [],
    wall: {
      hp: 320,
      maxHp: 320,
      stage: 0,
      destroyed: false,
      leakPoints: [],
      leakEmitAccum: 0,
    },
    elapsed: 0,
    lastDetonationPos: [0, 0, 0],
    pendingEvents: [],
  };
}

export function resetWallState(state: BlastSimState): void {
  state.wall = {
    hp: 320,
    maxHp: 320,
    stage: 0,
    destroyed: false,
    leakPoints: [],
    leakEmitAccum: 0,
  };
  state.burnSites.length = 0;
}

export function clearBlastFx(state: BlastSimState): void {
  state.sprites.length = 0;
  state.jets.length = 0;
  state.debris.length = 0;
  state.lights.length = 0;
  state.bursts.length = 0;
  state.burnSites.length = 0;
  state.pendingEvents.length = 0;
}

function rand01(state: BlastSimState): number {
  let x = state.rng | 0;
  x ^= x << 13;
  x ^= x >>> 17;
  x ^= x << 5;
  state.rng = x >>> 0 || 1;
  return (state.rng & 0x00ffffff) / 0x01000000;
}

function randRange(state: BlastSimState, lo: number, hi: number): number {
  return lo + (hi - lo) * rand01(state);
}

function normalize3(
  v: [number, number, number],
  fallback: readonly [number, number, number] = [0, 1, 0],
): [number, number, number] {
  const len = Math.hypot(v[0], v[1], v[2]);
  if (len > 1e-4) {
    return [v[0] / len, v[1] / len, v[2] / len];
  }
  return [fallback[0], fallback[1], fallback[2]];
}

function orthonormalBasis(nIn: readonly [number, number, number] | null): {
  n: [number, number, number];
  right: [number, number, number];
  up: [number, number, number];
} {
  const n = normalize3([nIn ? nIn[0] : 0, nIn ? nIn[1] : 1, nIn ? nIn[2] : 0], [0, 1, 0]);
  const ref: [number, number, number] = Math.abs(n[1]) > 0.85 ? [0, 0, 1] : [0, 1, 0];
  let right: [number, number, number] = [
    ref[1] * n[2] - ref[2] * n[1],
    ref[2] * n[0] - ref[0] * n[2],
    ref[0] * n[1] - ref[1] * n[0],
  ];
  right = normalize3(right, [1, 0, 0]);
  const up: [number, number, number] = [
    n[1] * right[2] - n[2] * right[1],
    n[2] * right[0] - n[0] * right[2],
    n[0] * right[1] - n[1] * right[0],
  ];
  return { n, right, up };
}

export function getPresetProfile(preset: BlastPresetId): PresetProfile {
  // Synchronized 1:1 with GetPresetProfile in src/game/blast_fx.cpp:
  // Compact round fireball silhouette + natural 7.2-11.5s smoke fade (stops on frame 238)
  switch (preset) {
    case 1: // RPG
      return {
        sheetScale: 1.05,
        sheetDur: 7.2,
        flashSize: 3.3,
        flashDur: 0.22,
        shockSize: 6.2,
        shockDur: 0.30,
        smokeScale: 0.98,
        smokeDur: 5.6,
        soot: 0.78,
        flashCol: [2.45, 2.05, 1.45],
        flameCol: [1.25, 1.05, 0.88],
        lobes: 5,
        smokePuffs: 10,
        sparks: 28,
        jets: 4,
        jetSpdMin: 16.0,
        jetSpdMax: 26.0,
        jetDrag: 0.30,
        jetDurMin: 1.05,
        jetDurMax: 1.65,
        verticalBias: 1.18,
      };
    case 2: // Fuel
      return {
        sheetScale: 1.26,
        sheetDur: 9.2,
        flashSize: 4.1,
        flashDur: 0.28,
        shockSize: 7.8,
        shockDur: 0.36,
        smokeScale: 1.16,
        smokeDur: 7.2,
        soot: 0.64,
        flashCol: [2.35, 1.55, 0.72],
        flameCol: [1.35, 0.86, 0.50],
        lobes: 7,
        smokePuffs: 13,
        sparks: 34,
        jets: 6,
        jetSpdMin: 17.5,
        jetSpdMax: 29.0,
        jetDrag: 0.26,
        jetDurMin: 1.20,
        jetDurMax: 1.95,
        verticalBias: 1.02,
      };
    case 3: // Fuel Tank
      return {
        sheetScale: 1.46,
        sheetDur: 11.5,
        flashSize: 5.1,
        flashDur: 0.34,
        shockSize: 10.6,
        shockDur: 0.44,
        smokeScale: 1.38,
        smokeDur: 9.2,
        soot: 0.58,
        flashCol: [2.65, 1.92, 1.05],
        flameCol: [1.42, 0.96, 0.60],
        lobes: 8,
        smokePuffs: 16,
        sparks: 44,
        jets: 8,
        jetSpdMin: 19.5,
        jetSpdMax: 33.0,
        jetDrag: 0.23,
        jetDurMin: 1.35,
        jetDurMax: 2.25,
        verticalBias: 1.08,
      };
    case 4: // Truck (Tivliz)
      return {
        sheetScale: 1.40,
        sheetDur: 10.8,
        flashSize: 4.8,
        flashDur: 0.32,
        shockSize: 9.8,
        shockDur: 0.40,
        smokeScale: 1.32,
        smokeDur: 8.6,
        soot: 0.54,
        flashCol: [2.55, 1.75, 0.88],
        flameCol: [1.38, 0.92, 0.52],
        lobes: 8,
        smokePuffs: 15,
        sparks: 52,
        jets: 9,
        jetSpdMin: 19.0,
        jetSpdMax: 32.0,
        jetDrag: 0.23,
        jetDurMin: 1.30,
        jetDurMax: 2.15,
        verticalBias: 1.04,
      };
    case 5: // Oil Barrel
      return {
        sheetScale: 1.16,
        sheetDur: 8.8,
        flashSize: 3.7,
        flashDur: 0.26,
        shockSize: 6.8,
        shockDur: 0.32,
        smokeScale: 1.08,
        smokeDur: 6.8,
        soot: 0.56,
        flashCol: [2.30, 1.60, 0.74],
        flameCol: [1.32, 0.90, 0.50],
        lobes: 6,
        smokePuffs: 12,
        sparks: 32,
        jets: 5,
        jetSpdMin: 18.5,
        jetSpdMax: 29.0,
        jetDrag: 0.26,
        jetDurMin: 1.20,
        jetDurMax: 1.90,
        verticalBias: 1.45,
      };
    case 6: // Car
    default:
      return {
        sheetScale: 1.20,
        sheetDur: 8.4,
        flashSize: 3.9,
        flashDur: 0.26,
        shockSize: 7.2,
        shockDur: 0.34,
        smokeScale: 1.12,
        smokeDur: 6.4,
        soot: 0.62,
        flashCol: [2.30, 1.65, 0.82],
        flameCol: [1.30, 0.92, 0.54],
        lobes: 6,
        smokePuffs: 12,
        sparks: 36,
        jets: 5,
        jetSpdMin: 16.5,
        jetSpdMax: 27.0,
        jetDrag: 0.28,
        jetDurMin: 1.10,
        jetDurMax: 1.75,
        verticalBias: 0.94,
      };
  }
}

function pushSprite(state: BlastSimState, p: SpriteParticle): void {
  if (state.sprites.length >= MAX_ACTIVE_SPRITES) {
    // Strongly protect main upright fireballs (role 0), flashes (2), and shockwaves (3) so a 2nd/3rd blast
    // NEVER wipes out an earlier explosion's primary blast VFX. Rotate excess old smoke/trails/spent sparks first.
    let best = 0;
    let bestScore = -10;
    for (let i = 0; i < state.sprites.length; i++) {
      const s = state.sprites[i];
      const r = s.age / Math.max(s.dur, 0.01);
      let bias = 0;
      if (s.role === 0) bias = s.slowLinger ? -2.2 : -1.1;
      else if (s.role === 2) bias = -1.6;
      else if (s.role === 3) bias = -1.4;
      else if (s.role === 5) bias = s.age < 1.2 ? -0.65 : 0.75;
      else if (s.role === 4) bias = s.age < 0.8 ? -0.25 : 0.45;
      else bias = s.age > 2.0 ? 0.85 : 0.25;
      if (r + bias > bestScore) {
        bestScore = r + bias;
        best = i;
      }
    }
    state.sprites.splice(best, 1);
  }
  state.sprites.push(p);
}

function pushJet(state: BlastSimState, j: FireJet): void {
  if (state.jets.length >= MAX_ACTIVE_JETS) state.jets.shift();
  state.jets.push(j);
}

function pushDebris(state: BlastSimState, d: DebrisChunk): void {
  if (state.debris.length >= MAX_ACTIVE_DEBRIS) state.debris.shift();
  state.debris.push(d);
}

function pushLight(state: BlastSimState, lt: FlashLight): void {
  if (state.lights.length >= MAX_ACTIVE_LIGHTS) {
    let best = 0;
    let bestR = -1;
    for (let i = 0; i < state.lights.length; i++) {
      const r = state.lights[i].age / Math.max(state.lights[i].dur, 0.01);
      if (r > bestR) {
        bestR = r;
        best = i;
      }
    }
    state.lights.splice(best, 1);
  }
  state.lights.push(lt);
}

function spawnCoreBlast(
  state: BlastSimState,
  pos: readonly [number, number, number],
  normal: readonly [number, number, number] | null,
  scale: number,
  radius: number,
  preset: BlastPresetId,
  intensity: number,
  groundY: number,
  primary: boolean,
): void {
  const prof = getPresetProfile(preset);

  // 1. Dynamic Flash Light (illuminates surrounding walls, floor, tanks & smoke cleanly without whiteout)
  pushLight(state, {
    pos: [pos[0], pos[1] + scale * 0.72, pos[2]],
    color: [...prof.flashCol],
    radius: clamp(radius * 3.4, 18, 56),
    peak: (primary ? 4.4 : 2.6) * intensity,
    age: 0,
    dur: prof.flashDur * (primary ? 3.2 : 2.0),
    seed: randRange(state, 1, 99),
  });

  // 2. Dual-Layer HDR Optical Flash & Balanced Core Pulse (role = 2)
  pushSprite(state, {
    pos: [pos[0], pos[1] + scale * 0.36, pos[2]],
    vel: [0, 0.35, 0],
    gravity: 0,
    drag: 4.2,
    size0: scale * prof.flashSize * 0.30,
    size1: scale * prof.flashSize * 0.58,
    rot: randRange(state, 0, TWO_PI),
    rotVel: 0,
    frame0: 0,
    frame1: 0,
    framePow: 1,
    tint: [
      prof.flashCol[0] * intensity * 0.72,
      prof.flashCol[1] * intensity * 0.56,
      prof.flashCol[2] * intensity * 0.34,
    ],
    alpha: primary ? 0.76 : 0.60,
    additive: 1,
    role: 2,
    preset,
    dir: [0, 1, 0],
    seed: randRange(state, 0, 100),
    bounce: 0,
    groundY,
    age: 0,
    dur: prof.flashDur * 0.42,
    slowLinger: false,
  });

  pushSprite(state, {
    pos: [pos[0], pos[1] + scale * 0.40, pos[2]],
    vel: [0, 0.28, 0],
    gravity: 0,
    drag: 3.4,
    size0: scale * prof.flashSize * 0.52,
    size1: scale * prof.flashSize * 0.86,
    rot: randRange(state, 0, TWO_PI),
    rotVel: 0,
    frame0: 0,
    frame1: 0,
    framePow: 1,
    tint: [
      prof.flashCol[0] * intensity * 0.42,
      prof.flashCol[1] * intensity * 0.32,
      prof.flashCol[2] * intensity * 0.18,
    ],
    alpha: primary ? 0.48 : 0.36,
    additive: 1,
    role: 2,
    preset,
    dir: [0, 1, 0],
    seed: randRange(state, 0, 100),
    bounce: 0,
    groundY,
    age: 0,
    dur: prof.flashDur * 1.05,
    slowLinger: false,
  });

  // 3. Expanding Concussion Shockwave Ring + Ground Dust Compression Wave (role = 3)
  if (primary) {
    const nDir = normalize3([normal ? normal[0] : 0, normal ? normal[1] : 1, normal ? normal[2] : 0], [0, 1, 0]);
    pushSprite(state, {
      pos: [
        pos[0] + (normal ? normal[0] * 0.16 : 0),
        Math.max(pos[1], groundY + 0.18) + (normal ? normal[1] * 0.16 : 0),
        pos[2] + (normal ? normal[2] * 0.16 : 0),
      ],
      vel: [0, 0, 0],
      gravity: 0,
      drag: 0,
      size0: scale * 0.75,
      size1: scale * prof.shockSize,
      rot: randRange(state, 0, TWO_PI),
      rotVel: 0,
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [1.15, 0.85, 0.52],
      alpha: 0.52,
      additive: 1,
      role: 3,
      preset,
      dir: nDir,
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY,
      age: 0,
      dur: prof.shockDur,
      slowLinger: false,
    });

    // Sweeping non-additive ground dust pressure skirt
    pushSprite(state, {
      pos: [pos[0], groundY + 0.14, pos[2]],
      vel: [0, 0, 0],
      gravity: 0,
      drag: 0,
      size0: scale * 0.95,
      size1: scale * prof.shockSize * 1.28,
      rot: randRange(state, 0, TWO_PI),
      rotVel: 0,
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [0.85, 0.78, 0.68],
      alpha: 0.48,
      additive: 0,
      role: 3,
      preset,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY,
      age: 0,
      dur: prof.shockDur * 1.75,
      slowLinger: false,
    });
  }

  // 4. Upright Sprite-Sheet Fireballs (role = 0, rot = 0, compact round silhouette, two-phase UV decel -> stop at 238 -> ~7.2-11.5s fade)
  pushSprite(state, {
    pos: [pos[0], pos[1] + scale * 0.62, pos[2]],
    vel: [0, scale * 0.48 * prof.verticalBias, 0],
    gravity: -0.14,
    drag: 1.45,
    size0: scale * prof.sheetScale * 1.45,
    size1: scale * prof.sheetScale * 2.02,
    rot: 0,
    rotVel: 0,
    frame0: 0,
    frame1: MAX_SPRITE_FRAME,
    framePow: 0.78,
    tint: [prof.flameCol[0] * intensity, prof.flameCol[1] * intensity, prof.flameCol[2]],
    alpha: 0.96,
    additive: 0,
    role: 0,
    preset,
    dir: [0, 1, 0],
    seed: randRange(state, 0, 100),
    bounce: 0,
    groundY,
    age: 0,
    dur: prof.sheetDur * (primary ? 1.02 : 0.82),
    slowLinger: true,
  });

  const nLobes = primary ? prof.lobes : Math.max(3, Math.floor(prof.lobes / 2));
  for (let i = 0; i < nLobes; i++) {
    // Spherical lobe clustering around blast center keeps fireball cleanly round
    const az = (i / nLobes) * TWO_PI + randRange(state, -0.34, 0.34);
    const elev = randRange(state, -0.22, 0.95);
    const ce = Math.cos(elev);
    const se = Math.sin(elev);
    const rad = scale * randRange(state, 0.20, 0.68);
    const outSpd = scale * randRange(state, 0.55, 1.25);
    const size0 = scale * prof.sheetScale * randRange(state, 0.92, 1.22);
    pushSprite(state, {
      pos: [
        pos[0] + Math.cos(az) * ce * rad,
        pos[1] + scale * 0.52 + se * rad * prof.verticalBias * 0.85,
        pos[2] + Math.sin(az) * ce * rad,
      ],
      vel: [
        Math.cos(az) * ce * outSpd,
        Math.max(0.20, se * outSpd * 1.1 + 0.35) * prof.verticalBias,
        Math.sin(az) * ce * outSpd,
      ],
      gravity: randRange(state, -0.18, -0.09),
      drag: randRange(state, 1.55, 2.05),
      size0,
      size1: size0 * randRange(state, 1.26, 1.48),
      rot: 0,
      rotVel: 0,
      frame0: randRange(state, 0, 5),
      frame1: randRange(state, 228, MAX_SPRITE_FRAME),
      framePow: randRange(state, 0.72, 0.90),
      tint: [prof.flameCol[0] * intensity, prof.flameCol[1] * intensity, prof.flameCol[2]],
      alpha: 0.90,
      additive: 0,
      role: 0,
      preset,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY,
      age: 0,
      dur: prof.sheetDur * randRange(state, 0.74, 1.04),
      slowLinger: true,
    });
  }

  // 5. 3D PBR Volumetric Curl Smoke & Compact Ground Dust Collar (role = 1)
  const nSmoke = primary ? prof.smokePuffs : Math.max(5, Math.floor(prof.smokePuffs / 2));
  for (let i = 0; i < nSmoke; i++) {
    const ang = randRange(state, 0, TWO_PI);
    const groundCollar = i < Math.floor((nSmoke * 2) / 5);
    const sootFactor = preset === 1 ? 0.48 : preset === 6 ? 0.40 : 0.34;
    let shade = clamp(prof.soot * sootFactor * randRange(state, 0.82, 1.18), 0.16, 0.38);
    if (groundCollar) shade = Math.min(shade + 0.10, 0.46);
    const size0 = scale * prof.smokeScale * randRange(state, 0.90, 1.32);
    pushSprite(state, {
      pos: [
        pos[0] + Math.cos(ang) * scale * randRange(state, 0.18, groundCollar ? 0.92 : 0.56),
        groundCollar
          ? groundY + scale * randRange(state, 0.18, 0.52)
          : pos[1] + scale * randRange(state, 0.55, 1.38 * prof.verticalBias),
        pos[2] + Math.sin(ang) * scale * randRange(state, 0.18, groundCollar ? 0.92 : 0.56),
      ],
      vel: [
        Math.cos(ang) * scale * (groundCollar ? randRange(state, 1.5, 2.9) : randRange(state, 0.25, 0.85)),
        groundCollar ? randRange(state, 0.22, 0.72) : scale * randRange(state, 0.75, 1.55) * prof.verticalBias,
        Math.sin(ang) * scale * (groundCollar ? randRange(state, 1.5, 2.9) : randRange(state, 0.25, 0.85)),
      ],
      gravity: groundCollar ? -0.05 : -0.22,
      drag: groundCollar ? 1.85 : 1.55,
      size0,
      size1: size0 * randRange(state, 1.38, 1.72),
      rot: randRange(state, 0, TWO_PI),
      rotVel: randRange(state, -0.32, 0.32),
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [shade * 1.06, shade * 0.97, shade * 0.88],
      alpha: groundCollar ? 0.72 : 0.84,
      additive: 0,
      role: 1,
      preset,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY,
      age: 0,
      dur: prof.smokeDur * (groundCollar ? randRange(state, 0.42, 0.68) : randRange(state, 0.74, 1.12)),
      slowLinger: false,
    });
  }

  // 6. Fast Ballistic Molten Sparks + Slow Rising Floating Thermal Embers (role = 4)
  const nSparks = primary ? prof.sparks : Math.max(10, Math.floor(prof.sparks / 2));
  const nEmbers = primary ? Math.max(10, Math.floor(prof.sparks / 2)) : 4;
  for (let i = 0; i < nSparks; i++) {
    const az = randRange(state, 0, TWO_PI);
    const elev = randRange(state, 0.08, 1.22);
    const ce = Math.cos(elev);
    const se = Math.sin(elev);
    let dir: [number, number, number] = [Math.cos(az) * ce, se, Math.sin(az) * ce];
    if (normal && normal[0] * dir[0] + normal[2] * dir[2] < -0.15) {
      dir = normalize3([normal[0] * 0.65 + dir[0] * 0.35, dir[1], normal[2] * 0.65 + dir[2] * 0.35], [0, 1, 0]);
    }
    const spd = randRange(state, 14, preset === 4 || preset === 3 ? 44 : 32);
    const size0 = randRange(state, 0.24, 0.50);
    pushSprite(state, {
      pos: [pos[0] + dir[0] * 0.25, pos[1] + randRange(state, 0.15, 0.65), pos[2] + dir[2] * 0.25],
      vel: [dir[0] * spd, dir[1] * spd, dir[2] * spd],
      gravity: 13.5,
      drag: 0.72,
      size0,
      size1: size0 * 0.55,
      rot: 0,
      rotVel: 0,
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [prof.flashCol[0] * 1.18, prof.flashCol[1] * 0.96, prof.flashCol[2] * 0.68],
      alpha: 0.98,
      additive: 1,
      role: 4,
      preset,
      dir,
      seed: randRange(state, 0, 100),
      bounce: 0.44,
      groundY,
      age: 0,
      dur: randRange(state, 0.55, 1.45),
      slowLinger: false,
    });
  }

  for (let i = 0; i < nEmbers; i++) {
    const az = randRange(state, 0, TWO_PI);
    const rOff = scale * randRange(state, 0.2, 1.5);
    const size0 = randRange(state, 0.14, 0.28);
    pushSprite(state, {
      pos: [pos[0] + Math.cos(az) * rOff, pos[1] + scale * randRange(state, 0.2, 1.6), pos[2] + Math.sin(az) * rOff],
      vel: [Math.cos(az) * randRange(state, 0.6, 2.2), randRange(state, 1.4, 3.8), Math.sin(az) * randRange(state, 0.6, 2.2)],
      gravity: -0.65,
      drag: 0.55,
      size0,
      size1: size0 * 0.65,
      rot: 0,
      rotVel: 0,
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [2.6, 1.25, 0.35],
      alpha: 0.90,
      additive: 1,
      role: 4,
      preset,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY,
      age: 0,
      dur: randRange(state, 3.2, 7.8),
      slowLinger: false,
    });
  }
}

function spawnPyroJets(
  state: BlastSimState,
  pos: readonly [number, number, number],
  normal: readonly [number, number, number] | null,
  radius: number,
  preset: BlastPresetId,
  intensity: number,
  groundY: number,
): void {
  const prof = getPresetProfile(preset);
  let upBias: [number, number, number] = [0, 1, 0];
  if (normal && normal[0] * normal[0] + normal[2] * normal[2] > 0.25) {
    upBias = normalize3([normal[0] * 0.58, 0.81, normal[2] * 0.58], [0, 1, 0]);
  }
  const { n, right: tangent, up: bitangent } = orthonormalBasis(upBias);
  const prevAz: number[] = [];

  for (let i = 0; i < prof.jets; i++) {
    let az = randRange(state, 0, TWO_PI);
    for (let tries = 0; tries < 8; tries++) {
      let ok = true;
      for (const pa of prevAz) {
        const diff = Math.abs(((az - pa + TWO_PI * 1.5) % TWO_PI) - Math.PI);
        if (diff < 0.42) {
          ok = false;
          break;
        }
      }
      if (ok) break;
      az = randRange(state, 0, TWO_PI);
    }
    if (prevAz.length < 12) prevAz.push(az);

    const tiltDeg =
      i === 0 && preset !== 5
        ? randRange(state, 5, 22)
        : preset === 5
          ? randRange(state, 6, 34)
          : i % 3 === 0
            ? randRange(state, 16, 38)
            : randRange(state, 34, 68);
    const tilt = tiltDeg * (Math.PI / 180);
    const sinT = Math.sin(tilt);
    const cosT = Math.cos(tilt);
    const dir: [number, number, number] = [
      n[0] * cosT + (tangent[0] * Math.cos(az) + bitangent[0] * Math.sin(az)) * sinT,
      n[1] * cosT + (tangent[1] * Math.cos(az) + bitangent[1] * Math.sin(az)) * sinT,
      n[2] * cosT + (tangent[2] * Math.cos(az) + bitangent[2] * Math.sin(az)) * sinT,
    ];
    const radiusBoost = clamp(radius * 0.08, 0.85, 1.38);
    const speed = randRange(state, prof.jetSpdMin, prof.jetSpdMax) * radiusBoost;

    pushJet(state, {
      pos: [pos[0] + dir[0] * 0.35, pos[1] + dir[1] * 0.35 + 0.25, pos[2] + dir[2] * 0.35],
      vel: [dir[0] * speed, dir[1] * speed, dir[2] * speed],
      gravity: preset === 5 ? 8.8 : 10.6,
      drag: prof.jetDrag * randRange(state, 0.85, 1.15),
      groundY,
      sizeScale: clamp(radius * 0.14, 0.65, 1.65),
      delay: i === 0 ? 0 : randRange(state, 0, 0.08),
      age: 0,
      dur: randRange(state, prof.jetDurMin, prof.jetDurMax),
      emitAccum: 0,
      emitStep: 0.018,
      intensity,
      preset,
      heavySmoke: preset !== 1,
    });
  }
}

function spawnDebris(
  state: BlastSimState,
  pos: readonly [number, number, number],
  normal: readonly [number, number, number] | null,
  radius: number,
  count: number,
  groundY: number,
  buildingRubble: boolean,
  material: BreachMaterial = 'concrete',
): void {
  const { n, right, up } = orthonormalBasis(normal);
  const speedBase = clamp(radius * 1.45, 8.5, 23.0);

  for (let i = 0; i < count; i++) {
    const ang = randRange(state, 0, TWO_PI);
    const spread = buildingRubble ? randRange(state, 0.22, 0.96) : randRange(state, 0.28, 0.88);
    const forward = buildingRubble ? randRange(state, 0.55, 1.18) : randRange(state, 0.45, 1.05);
    let dir: [number, number, number] = [
      n[0] * forward + (right[0] * Math.cos(ang) + up[0] * Math.sin(ang)) * spread,
      n[1] * forward + (right[1] * Math.cos(ang) + up[1] * Math.sin(ang)) * spread,
      n[2] * forward + (right[2] * Math.cos(ang) + up[2] * Math.sin(ang)) * spread,
    ];
    if (dir[1] < 0.25) dir[1] += randRange(state, 0.35, 0.78);
    dir = normalize3(dir, [0, 1, 0]);

    const spawnR = buildingRubble ? randRange(state, 0.25, 2.6) : randRange(state, 0.15, 1.0);
    const spd = speedBase * randRange(state, 0.60, 1.52);

    let kind: DebrisKind = 2;
    let halfExt: [number, number, number];
    let shade: [number, number, number];
    let hot = 0;
    let dur = 4.0;

    if (buildingRubble) {
      if (material === 'brick' && i % 3 !== 0) {
        kind = 3;
        halfExt = [randRange(state, 0.26, 0.56), randRange(state, 0.14, 0.30), randRange(state, 0.22, 0.48)];
        const tone = randRange(state, 0.72, 0.92);
        shade = [tone * 1.06, tone * 0.80, tone * 0.70];
      } else if (i % 5 === 0) {
        kind = 1;
        halfExt = [randRange(state, 0.62, 1.25), randRange(state, 0.10, 0.18), randRange(state, 0.12, 0.22)];
        const tone = randRange(state, 0.42, 0.62);
        shade = [tone * 0.96, tone * 0.95, tone * 0.98];
      } else if (i % 4 === 0) {
        kind = 3;
        halfExt = [randRange(state, 0.28, 0.62), randRange(state, 0.16, 0.34), randRange(state, 0.24, 0.54)];
        const tone = randRange(state, 0.72, 0.92);
        shade = [tone * 1.04, tone * 0.88, tone * 0.80];
      } else {
        kind = 0;
        halfExt = [randRange(state, 0.36, 0.86), randRange(state, 0.10, 0.24), randRange(state, 0.32, 0.78)];
        const tone = randRange(state, 0.76, 0.98);
        shade = [tone, tone * 0.98, tone * 0.96];
      }
      hot = i < count / 4 ? randRange(state, 0.35, 0.85) : 0;
      dur = randRange(state, 5.5, 8.8);
    } else {
      kind = 2;
      halfExt = [randRange(state, 0.18, 0.42), randRange(state, 0.04, 0.11), randRange(state, 0.14, 0.34)];
      const tone = randRange(state, 0.45, 0.72);
      shade = [tone * 1.02, tone * 0.98, tone * 0.96];
      hot = randRange(state, 0.40, 0.95);
      dur = randRange(state, 3.2, 5.4);
    }

    const startPos: [number, number, number] = [
      pos[0] + (right[0] * Math.cos(ang) + up[0] * Math.sin(ang)) * spawnR + n[0] * 0.28,
      pos[1] + (right[1] * Math.cos(ang) + up[1] * Math.sin(ang)) * spawnR * 0.70 + 0.35,
      pos[2] + (right[2] * Math.cos(ang) + up[2] * Math.sin(ang)) * spawnR + n[2] * 0.28,
    ];

    pushDebris(state, {
      pos: [...startPos],
      prevPos: [...startPos],
      vel: [dir[0] * spd, dir[1] * spd, dir[2] * spd],
      halfExt,
      rot: [randRange(state, 0, TWO_PI), randRange(state, 0, TWO_PI), randRange(state, 0, TWO_PI)],
      rotVel: [randRange(state, -8.5, 8.5), randRange(state, -8.5, 8.5), randRange(state, -8.5, 8.5)],
      shade,
      groundY,
      age: 0,
      dur,
      hot,
      seed: randRange(state, 1, 999),
      trailDist: 0,
      kind,
      bounces: 0,
    });
  }
}

function emitJetTrailParticle(state: BlastSimState, j: FireJet, uLife: number): void {
  const prof = getPresetProfile(j.preset);
  const hotRoot = uLife < 0.24;
  if (hotRoot) {
    const size0 = j.sizeScale * randRange(state, 0.62, 0.98);
    pushSprite(state, {
      pos: [
        j.pos[0] + randRange(state, -0.18, 0.18),
        j.pos[1] + randRange(state, -0.18, 0.18),
        j.pos[2] + randRange(state, -0.18, 0.18),
      ],
      vel: [j.vel[0] * 0.08 + randRange(state, -0.65, 0.65), randRange(state, 0.55, 1.65), j.vel[2] * 0.08 + randRange(state, -0.65, 0.65)],
      gravity: -0.75,
      drag: 1.35,
      size0,
      size1: size0 * randRange(state, 1.30, 1.62),
      rot: 0,
      rotVel: 0,
      frame0: randRange(state, 6, 28),
      frame1: randRange(state, 195, MAX_SPRITE_FRAME),
      framePow: 0.80,
      tint: [prof.flameCol[0] * j.intensity, prof.flameCol[1] * j.intensity, prof.flameCol[2]],
      alpha: 0.90,
      additive: 0,
      role: 0,
      preset: j.preset,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY: j.groundY,
      age: 0,
      dur: randRange(state, 0.85, 1.45),
      slowLinger: false,
    });
  } else {
    // Match Black's native exploding smoke tendrils: dark gritty charcoal-soot & scorched warm ash
    const sootFactor = j.preset === 1 ? 0.44 : j.preset === 6 ? 0.36 : 0.30;
    const base = clamp(prof.soot * sootFactor * randRange(state, 0.78, 1.24), 0.13, 0.34);
    const warmth = Math.max(0, 1 - uLife * 2.1);
    const size0 = j.sizeScale * randRange(state, 0.56, 0.98);
    pushSprite(state, {
      pos: [
        j.pos[0] + randRange(state, -0.18, 0.18),
        j.pos[1] + randRange(state, -0.18, 0.18),
        j.pos[2] + randRange(state, -0.18, 0.18),
      ],
      vel: [j.vel[0] * 0.08 + randRange(state, -0.65, 0.65), randRange(state, 0.55, 1.65), j.vel[2] * 0.08 + randRange(state, -0.65, 0.65)],
      gravity: -0.26,
      drag: 1.25,
      size0,
      size1: size0 * randRange(state, 1.55, 2.25),
      rot: randRange(state, 0, TWO_PI),
      rotVel: randRange(state, -0.85, 0.85),
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [base * 1.06 + warmth * 0.14, base * 0.98 + warmth * 0.06, base * 0.90],
      alpha: j.heavySmoke ? 0.86 : 0.72,
      additive: 0,
      role: 1,
      preset: j.preset,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY: j.groundY,
      age: 0,
      dur: randRange(state, 2.8, 4.9),
      slowLinger: false,
    });
  }
}

function emitDebrisTrailAt(
  state: BlastSimState,
  d: DebrisChunk,
  trailPos: readonly [number, number, number],
  dirV: readonly [number, number, number],
): void {
  // Chaotic HD billowing smoke puff (random jitter, size, spin, turbulent drift) — never a smooth hose
  const base = Math.max(d.halfExt[0], d.halfExt[1], d.halfExt[2]);
  const jitter = clamp(base * 0.42, 0.10, 0.34);
  const swirl = randRange(state, 0, TWO_PI);
  const turb = randRange(state, 0.35, 1.25);
  const size0 = clamp(base * randRange(state, 0.75, 1.55), 0.28, 1.18);
  // Mix dark gunpowder soot (charcoal), cordite ash, and scorched dark earth blast dust
  const pick = rand01(state);
  let tr: number;
  let tg: number;
  let tb: number;
  if (pick < 0.42) {
    const v = randRange(state, 0.12, 0.20);
    tr = v * 1.02; tg = v * 0.96; tb = v * 0.92;
  } else if (pick < 0.78) {
    const v = randRange(state, 0.18, 0.28);
    tr = v * 1.06; tg = v * 0.96; tb = v * 0.86;
  } else {
    const v = randRange(state, 0.24, 0.36);
    tr = v * 1.12; tg = v * 0.95; tb = v * 0.76;
  }
  if (d.hot > 0.25) {
    const glow = (d.hot - 0.25) * 0.20;
    tr += glow;
    tg += glow * 0.42;
  }
  pushSprite(state, {
    pos: [
      trailPos[0] + randRange(state, -jitter, jitter),
      trailPos[1] + randRange(state, -jitter * 0.8, jitter),
      trailPos[2] + randRange(state, -jitter, jitter),
    ],
    vel: [
      d.vel[0] * 0.05 + Math.cos(swirl) * turb,
      randRange(state, 0.30, 1.15),
      d.vel[2] * 0.05 + Math.sin(swirl) * turb,
    ],
    gravity: -0.28,
    drag: randRange(state, 1.25, 1.95),
    size0,
    size1: size0 * randRange(state, 1.65, 2.35),
    rot: randRange(state, 0, TWO_PI),
    rotVel: randRange(state, -1.85, 1.85),
    frame0: 0,
    frame1: 0,
    framePow: 1,
    tint: [tr, tg, tb],
    alpha: randRange(state, 0.68, 0.92),
    additive: 0,
    role: 5, // dedicated HD chaotic billowing gunpowder dust/soot puff atlas
    preset: 2,
    dir: [dirV[0], dirV[1], dirV[2]],
    seed: randRange(state, 0, 100),
    bounce: 0,
    groundY: d.groundY,
    age: 0,
    dur: randRange(state, 1.45, 2.65),
    slowLinger: false,
  });
}

export function spawnBlastFx(
  state: BlastSimState,
  pos: readonly [number, number, number],
  radius: number,
  preset: BlastPresetId,
  intensity = 1.0,
  normal: readonly [number, number, number] | null = null,
  groundY = 0,
): void {
  const r = clamp(radius, 2.0, 36.0);
  const inten = clamp(intensity, 0.5, 2.2);
  const scale = clamp(r * 0.34, 1.15, 5.4);
  state.lastDetonationPos = [pos[0], pos[1], pos[2]];

  spawnCoreBlast(state, pos, normal, scale, r, preset, inten, groundY, true);
  spawnPyroJets(state, pos, normal, r, preset, inten, groundY);
  const shrapnel = preset === 4 ? 14 : preset === 3 ? 12 : preset === 5 || preset === 6 ? 8 : 5;
  spawnDebris(state, pos, normal, r, shrapnel, groundY, false);

  state.pendingEvents.push({ type: 'blast', pos: [pos[0], pos[1], pos[2]], preset, intensity: inten });

  const addBurst = (delay: number, ox: number, oy: number, oz: number, p: BlastPresetId, sc: number) => {
    if (state.bursts.length >= MAX_SCHEDULED_BURSTS) return;
    state.bursts.push({
      delay,
      pos: [pos[0] + ox, pos[1] + oy, pos[2] + oz],
      radius: r * sc,
      preset: p,
      intensity: inten,
      groundY,
      normal: normal ? [normal[0], normal[1], normal[2]] : null,
    });
  };

  if (preset === 2) {
    addBurst(0.14, randRange(state, -1.4, 1.4), 0.75, randRange(state, -1.4, 1.4), 2, 0.80);
  } else if (preset === 3) {
    addBurst(0.13, randRange(state, 1.2, 2.4), 0.65, randRange(state, -1.1, 1.1), 2, 0.84);
    addBurst(0.30, randRange(state, -2.2, -1.1), 1.45, randRange(state, -1.1, 1.1), 3, 0.80);
  } else if (preset === 4) {
    addBurst(0.15, randRange(state, 1.5, 2.8), 0.55, randRange(state, -1.4, 1.4), 2, 0.86);
    addBurst(0.34, randRange(state, -2.6, -1.4), 1.0, randRange(state, -1.4, 1.4), 6, 0.84);
    addBurst(0.56, randRange(state, -0.9, 0.9), 1.95, randRange(state, -0.9, 0.9), 3, 0.86);
  }
}

export function spawnFuelWarningFx(
  state: BlastSimState,
  pos: readonly [number, number, number],
  normal: readonly [number, number, number] | null,
  stage: number,
): void {
  const { n, right } = orthonormalBasis(normal);
  const spN = stage >= 2 ? 14 : 7;
  for (let i = 0; i < spN; i++) {
    let dir: [number, number, number] = [
      n[0] * randRange(state, 0.5, 1.1) + right[0] * randRange(state, -0.55, 0.55),
      n[1] * 0.4 + randRange(state, 0.05, 0.65),
      n[2] * randRange(state, 0.5, 1.1) + right[2] * randRange(state, -0.55, 0.55),
    ];
    dir = normalize3(dir, [0, 1, 0]);
    const spd = randRange(state, 6, stage >= 2 ? 15 : 11);
    pushSprite(state, {
      pos: [pos[0] + n[0] * 0.14, pos[1], pos[2] + n[2] * 0.14],
      vel: [dir[0] * spd, dir[1] * spd, dir[2] * spd],
      gravity: 12.0,
      drag: 1.1,
      size0: 0.22,
      size1: 0.12,
      rot: 0,
      rotVel: 0,
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [2.6, stage >= 2 ? 1.45 : 1.95, 0.55],
      alpha: 0.95,
      additive: 1,
      role: 4,
      preset: 2,
      dir,
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY: 0,
      age: 0,
      dur: randRange(state, 0.28, 0.55),
      slowLinger: false,
    });
  }

  const puffs = stage >= 2 ? 4 : 2;
  for (let i = 0; i < puffs; i++) {
    if (stage >= 2 && i < 2) {
      pushSprite(state, {
        pos: [
          pos[0] + n[0] * 0.22 + right[0] * randRange(state, -0.25, 0.25),
          pos[1] + randRange(state, -0.15, 0.25),
          pos[2] + n[2] * 0.22 + right[2] * randRange(state, -0.25, 0.25),
        ],
        vel: [n[0] * randRange(state, 2.4, 4.8), randRange(state, 1.2, 2.8), n[2] * randRange(state, 2.4, 4.8)],
        gravity: -0.95,
        drag: 1.6,
        size0: 0.65,
        size1: 1.75,
        rot: 0,
        rotVel: 0,
        frame0: randRange(state, 8, 24),
        frame1: randRange(state, 140, 210),
        framePow: 0.85,
        tint: [1.45, 0.88, 0.48],
        alpha: 0.88,
        additive: 0,
        role: 0,
        preset: 2,
        dir: [0, 1, 0],
        seed: randRange(state, 0, 100),
        bounce: 0,
        groundY: 0,
        age: 0,
        dur: randRange(state, 0.45, 0.78),
        slowLinger: false,
      });
    } else {
      const soot = stage >= 2 ? 0.42 : 0.62;
      pushSprite(state, {
        pos: [
          pos[0] + n[0] * 0.22 + right[0] * randRange(state, -0.25, 0.25),
          pos[1] + randRange(state, -0.15, 0.25),
          pos[2] + n[2] * 0.22 + right[2] * randRange(state, -0.25, 0.25),
        ],
        vel: [n[0] * randRange(state, 2.4, 4.8), randRange(state, 1.2, 2.8), n[2] * randRange(state, 2.4, 4.8)],
        gravity: -0.95,
        drag: 1.6,
        size0: 0.55,
        size1: 1.95,
        rot: 0,
        rotVel: 0,
        frame0: 0,
        frame1: 0,
        framePow: 1,
        tint: [soot, soot * 0.96, soot * 0.94],
        alpha: 0.72,
        additive: 0,
        role: 1,
        preset: 2,
        dir: [0, 1, 0],
        seed: randRange(state, 0, 100),
        bounce: 0,
        groundY: 0,
        age: 0,
        dur: randRange(state, 1.25, 2.15),
        slowLinger: false,
      });
    }
  }
}

export function spawnBuildingBreach(
  state: BlastSimState,
  pos: readonly [number, number, number],
  normal: readonly [number, number, number] | null,
  radius: number,
  debrisCount: number,
  groundY = 0,
  material: BreachMaterial = 'concrete',
): void {
  if (debrisCount > 0) {
    spawnDebris(state, pos, normal, radius, Math.min(debrisCount, 36), groundY, true, material);
  }
  const { n, right } = orthonormalBasis(normal);
  const curtain = 6;
  for (let i = 0; i < curtain; i++) {
    const off = (i / Math.max(1, curtain - 1) - 0.5) * 3.8;
    const c = randRange(state, 0.54, 0.76);
    pushSprite(state, {
      pos: [
        pos[0] + right[0] * off + n[0] * 0.35,
        Math.max(groundY + 0.5, pos[1] + randRange(state, -0.4, 1.6)),
        pos[2] + right[2] * off + n[2] * 0.35,
      ],
      vel: [
        n[0] * randRange(state, 1.4, 3.8) + right[0] * randRange(state, -0.8, 0.8),
        randRange(state, 0.45, 1.85),
        n[2] * randRange(state, 1.4, 3.8) + right[2] * randRange(state, -0.8, 0.8),
      ],
      gravity: -0.22,
      drag: 1.05,
      size0: randRange(state, 1.6, 2.6),
      size1: randRange(state, 3.8, 6.2),
      rot: 0,
      rotVel: 0,
      frame0: 0,
      frame1: 0,
      framePow: 1,
      tint: [c * 1.02, c * 0.98, c * 0.92],
      alpha: 0.72,
      additive: 0,
      role: 1,
      preset: 3,
      dir: [0, 1, 0],
      seed: randRange(state, 0, 100),
      bounce: 0,
      groundY,
      age: 0,
      dur: randRange(state, 6.5, 11.5),
      slowLinger: false,
    });
  }
  state.pendingEvents.push({ type: 'breach', pos: [pos[0], pos[1], pos[2]], preset: 3, intensity: 1.35 });
}

export function queueBurnSite(
  state: BlastSimState,
  pos: readonly [number, number, number],
  durationS = 30,
): void {
  if (state.burnSites.length >= 12) {
    state.burnSites.shift();
  }
  state.burnSites.push({
    pos: [pos[0], pos[1], pos[2]],
    remain: clamp(durationS, 10, 60),
    fireAccum: 0.14,
    smokeAccum: 0.25,
    seed: randRange(state, 1, 999),
  });
}

function emitBurnFlame(state: BlastSimState, s: BurnSite): void {
  const ox = randRange(state, -0.55, 0.55);
  const oy = randRange(state, -0.1, 0.35);
  const oz = randRange(state, -0.35, 0.35);
  pushSprite(state, {
    pos: [s.pos[0] + ox, s.pos[1] + oy, s.pos[2] + oz],
    vel: [randRange(state, -0.25, 0.25), randRange(state, 0.9, 1.85), randRange(state, -0.25, 0.25)],
    gravity: -0.35,
    drag: 0.85,
    size0: randRange(state, 1.05, 1.75),
    size1: randRange(state, 1.8, 2.75),
    rot: 0,
    rotVel: 0,
    frame0: randRange(state, 10, 28),
    frame1: randRange(state, 118, 165),
    framePow: 0.92,
    tint: [1.18, 0.92, 0.65],
    alpha: 0.86,
    additive: 0,
    role: 0,
    preset: 2,
    dir: [0, 1, 0],
    seed: s.seed + randRange(state, 0, 12),
    bounce: 0,
    groundY: 0,
    age: 0,
    dur: randRange(state, 0.95, 1.55),
    slowLinger: false,
  });
}

function emitBurnSmoke(state: BlastSimState, s: BurnSite): void {
  const c = randRange(state, 0.22, 0.38);
  pushSprite(state, {
    pos: [s.pos[0] + randRange(state, -0.75, 0.75), s.pos[1] + randRange(state, 0.4, 0.95), s.pos[2] + randRange(state, -0.45, 0.45)],
    vel: [randRange(state, -0.45, 0.45), randRange(state, 1.3, 2.45), randRange(state, -0.45, 0.45)],
    gravity: -0.18,
    drag: 0.55,
    size0: randRange(state, 1.35, 2.15),
    size1: randRange(state, 4.2, 6.4),
    rot: randRange(state, 0, TWO_PI),
    rotVel: randRange(state, -0.4, 0.4),
    frame0: 0,
    frame1: 0,
    framePow: 1,
    tint: [c, c * 0.98, c * 0.95],
    alpha: 0.62,
    additive: 0,
    role: 1,
    preset: 2,
    dir: [0, 1, 0],
    seed: randRange(state, 0, 100),
    bounce: 0,
    groundY: 0,
    age: 0,
    dur: randRange(state, 3.8, 6.2),
    slowLinger: false,
  });
}

export function applyWallWeaponHit(
  state: BlastSimState,
  hitPos: readonly [number, number, number],
  normal: readonly [number, number, number],
  weapon: WeaponTestProfile,
  groundY = 0,
  explosiveWall = true,
): { stage: 0 | 1 | 2 | 3; destroyed: boolean; hpPct: number } {
  if (weapon.explosive && weapon.radius > 0) {
    spawnBlastFx(state, hitPos, weapon.radius, 1, 1.05, normal, groundY);
  }
  if (state.wall.destroyed) {
    return { stage: 3, destroyed: true, hpPct: 0 };
  }

  state.wall.hp = Math.max(0, state.wall.hp - weapon.damage);
  const dmgFrac = 1 - state.wall.hp / state.wall.maxHp;
  const hpPct = Math.round((state.wall.hp / state.wall.maxHp) * 100);

  if (state.wall.hp <= 0) {
    state.wall.stage = 3;
    state.wall.destroyed = true;
    if (explosiveWall) {
      // Explosive Construction: rigged fuel-conduit building erupts with chained blast + structural rubble + lingering fire & smoke
      const blastPreset: BlastPresetId = weapon.damage >= 110 ? 3 : 2;
      spawnBlastFx(state, hitPos, weapon.damage >= 110 ? 10.5 : 8.0, blastPreset, 1.25, normal, groundY);
      spawnBuildingBreach(state, hitPos, normal, 9.5, 28, groundY, 'concrete');
      const { right } = orthonormalBasis(normal);
      queueBurnSite(state, [hitPos[0], Math.max(groundY + 0.65, hitPos[1] * 0.45), hitPos[2]], 34);
      queueBurnSite(state, [hitPos[0] - right[0] * 1.9, groundY + 0.85, hitPos[2] - right[2] * 1.9], 28);
      queueBurnSite(state, [hitPos[0] + right[0] * 1.9, groundY + 1.05, hitPos[2] + right[2] * 1.9], 28);
    } else {
      // Realistic Destruction: authentic Black-style structural crumbling into concrete/brick rubble + dust curtain (NO forced mega-blast)
      spawnBuildingBreach(state, hitPos, normal, 8.8, 32, groundY, 'concrete');
    }
    return { stage: 3, destroyed: true, hpPct: 0 };
  }

  const nextStage: 0 | 1 | 2 = dmgFrac >= 0.65 ? 2 : dmgFrac >= 0.30 ? 1 : 0;
  if (nextStage > 0) {
    state.wall.stage = nextStage;
    if (explosiveWall) {
      if (state.wall.leakPoints.length < 3) {
        state.wall.leakPoints.push({
          pos: [hitPos[0], hitPos[1], hitPos[2]],
          normal: [normal[0], normal[1], normal[2]],
        });
      }
      spawnFuelWarningFx(state, hitPos, normal, nextStage);
      state.pendingEvents.push({
        type: 'warning',
        pos: [hitPos[0], hitPos[1], hitPos[2]],
        preset: 2,
        intensity: nextStage === 2 ? 0.9 : 0.55,
        stage: nextStage,
      });
    } else {
      spawnFuelWarningFx(state, hitPos, normal, 1);
    }
  } else {
    spawnFuelWarningFx(state, hitPos, normal, explosiveWall ? 0 : 1);
  }
  return { stage: state.wall.stage, destroyed: false, hpPct };
}

export function tickBlastFx(state: BlastSimState, rawDt: number): void {
  const dt = clamp(rawDt, 0.0005, 0.05);
  state.elapsed += dt;

  // Periodic pressurized leak hiss/flames when building fuel conduit is damaged (Stage 1 / 2)
  if (!state.wall.destroyed && state.wall.stage > 0 && state.wall.leakPoints.length > 0) {
    state.wall.leakEmitAccum += dt;
    const step = state.wall.stage >= 2 ? 0.24 : 0.48;
    if (state.wall.leakEmitAccum >= step) {
      state.wall.leakEmitAccum = 0;
      const pt = state.wall.leakPoints[state.wall.leakPoints.length - 1];
      spawnFuelWarningFx(state, pt.pos, pt.normal, state.wall.stage);
    }
  }

  // Lingering fire & rising smoke on exploded structures (mirrors native Black burning buildings)
  for (let i = state.burnSites.length - 1; i >= 0; i--) {
    const s = state.burnSites[i];
    s.remain -= dt;
    if (s.remain <= 0) {
      state.burnSites.splice(i, 1);
      continue;
    }
    s.fireAccum += dt;
    s.smokeAccum += dt;
    if (s.fireAccum >= 0.22) {
      s.fireAccum = 0;
      emitBurnFlame(state, s);
    }
    if (s.smokeAccum >= 0.36) {
      s.smokeAccum = 0;
      emitBurnSmoke(state, s);
    }
  }

  // 1. Scheduled rolling bursts
  for (let i = state.bursts.length - 1; i >= 0; i--) {
    const b = state.bursts[i];
    b.delay -= dt;
    if (b.delay <= 0) {
      const scale = clamp(b.radius * 0.31, 1.05, 4.4);
      spawnCoreBlast(state, b.pos, b.normal, scale, b.radius, b.preset, b.intensity, b.groundY, false);
      state.pendingEvents.push({
        type: 'secondary',
        pos: [b.pos[0], b.pos[1], b.pos[2]],
        preset: b.preset,
        intensity: b.intensity * 0.9,
      });
      state.bursts.splice(i, 1);
    }
  }

  // 2. Dynamic lights
  for (let i = state.lights.length - 1; i >= 0; i--) {
    const lt = state.lights[i];
    lt.age += dt;
    if (lt.age >= lt.dur) state.lights.splice(i, 1);
  }

  // 3. Ballistic pyrotechnic tendrils
  for (let i = state.jets.length - 1; i >= 0; i--) {
    const j = state.jets[i];
    if (j.delay > 0) {
      j.delay -= dt;
      continue;
    }
    j.age += dt;
    if (j.age >= j.dur) {
      state.jets.splice(i, 1);
      continue;
    }
    const damp = Math.exp(-j.drag * dt);
    j.vel[0] *= damp;
    j.vel[1] = j.vel[1] * damp - j.gravity * dt;
    j.vel[2] *= damp;
    j.pos[0] += j.vel[0] * dt;
    j.pos[1] += j.vel[1] * dt;
    j.pos[2] += j.vel[2] * dt;
    if (j.pos[1] < j.groundY) {
      j.pos[1] = j.groundY;
      j.vel[1] = Math.abs(j.vel[1]) * 0.28;
      j.vel[0] *= 0.72;
      j.vel[2] *= 0.72;
    }
    j.emitAccum += dt;
    let safety = 0;
    while (j.emitAccum >= j.emitStep && safety < 3) {
      j.emitAccum -= j.emitStep;
      emitJetTrailParticle(state, j, j.age / j.dur);
      safety++;
    }
  }

  // 4. Sprites & sparks
  for (let i = state.sprites.length - 1; i >= 0; i--) {
    const p = state.sprites[i];
    p.age += dt;
    if (p.age >= p.dur) {
      state.sprites.splice(i, 1);
      continue;
    }
    const damp = Math.exp(-p.drag * dt);
    p.vel[0] *= damp;
    p.vel[1] = p.vel[1] * damp - p.gravity * dt;
    p.vel[2] *= damp;
    p.pos[0] += p.vel[0] * dt;
    p.pos[1] += p.vel[1] * dt;
    p.pos[2] += p.vel[2] * dt;
    if (p.bounce > 0 && p.pos[1] < p.groundY + 0.04) {
      p.pos[1] = p.groundY + 0.04;
      if (p.vel[1] < -0.5) {
        p.vel[1] = -p.vel[1] * p.bounce;
        p.vel[0] *= 0.72;
        p.vel[2] *= 0.72;
      }
    }
    if (p.role === 4) {
      p.dir = normalize3([p.vel[0], p.vel[1], p.vel[2]], [0, 1, 0]);
    }
    p.rot += p.rotVel * dt;
  }

  // 5. Concrete/brick rubble & rebar debris
  for (let i = state.debris.length - 1; i >= 0; i--) {
    const d = state.debris[i];
    d.age += dt;
    if (d.age >= d.dur) {
      state.debris.splice(i, 1);
      continue;
    }
    d.prevPos[0] = d.pos[0];
    d.prevPos[1] = d.pos[1];
    d.prevPos[2] = d.pos[2];
    d.hot = Math.max(0, d.hot - dt * 0.25);

    d.vel[1] -= 15.2 * dt;
    d.pos[0] += d.vel[0] * dt;
    d.pos[1] += d.vel[1] * dt;
    d.pos[2] += d.vel[2] * dt;
    d.rot[0] += d.rotVel[0] * dt;
    d.rot[1] += d.rotVel[1] * dt;
    d.rot[2] += d.rotVel[2] * dt;

    const floorH = d.groundY + d.halfExt[1] * 0.7;
    if (d.pos[1] < floorH) {
      d.pos[1] = floorH;
      if (d.vel[1] < -2.0 && d.bounces < 3) {
        d.vel[1] = -d.vel[1] * 0.34;
        d.vel[0] *= 0.62;
        d.vel[2] *= 0.62;
        d.rotVel[0] *= 0.45;
        d.rotVel[1] *= 0.45;
        d.rotVel[2] *= 0.45;
        d.bounces++;
        const dirB = normalize3([d.vel[0], d.vel[1], d.vel[2]], [0, 1, 0]);
        emitDebrisTrailAt(state, d, d.pos, dirB);
      } else {
        d.vel[1] = 0;
        const f = Math.exp(-6.0 * dt);
        d.vel[0] *= f;
        d.vel[2] *= f;
        d.rotVel[0] *= f;
        d.rotVel[1] *= f;
        d.rotVel[2] *= f;
      }
    }

    const dirV = normalize3([d.vel[0], d.vel[1], d.vel[2]], [0, 1, 0]);
    const speed2 = d.vel[0] * d.vel[0] + d.vel[1] * d.vel[1] + d.vel[2] * d.vel[2];
    const dx = d.pos[0] - d.prevPos[0];
    const dy = d.pos[1] - d.prevPos[1];
    const dz = d.pos[2] - d.prevPos[2];
    const stepDist = Math.hypot(dx, dy, dz);
    if (speed2 > 6.5 && stepDist > 1e-4) {
      d.trailDist += stepDist;
      const stepSpacing = 0.34;
      let emitted = 0;
      while (d.trailDist >= stepSpacing && emitted < 6) {
        d.trailDist -= stepSpacing;
        const t = clamp(1 - d.trailDist / Math.max(stepDist, 1e-4), 0, 1);
        emitDebrisTrailAt(
          state,
          d,
          [d.prevPos[0] + dx * t, d.prevPos[1] + dy * t, d.prevPos[2] + dz * t],
          dirV,
        );
        emitted++;
      }
    }
  }
}

export function buildBlastRenderData(
  state: BlastSimState,
  cameraPos: readonly [number, number, number] = [0, 3.8, 17],
  cameraForward: readonly [number, number, number] = [0, -0.12, -1],
): BlastDrawBatch {
  const lights: BlastLightInstance[] = [];
  for (const lt of state.lights) {
    const u = clamp(lt.age / Math.max(lt.dur, 0.01), 0, 1);
    const rise = Math.min(1, 0.72 + (lt.age / 0.02) * 0.28);
    const decay = Math.pow(1 - u, 1.65);
    const flicker = 0.90 + 0.10 * Math.sin(lt.age * 46 + lt.seed);
    const intensity = lt.peak * rise * decay * flicker;
    if (intensity <= 0.03) continue;
    lights.push({
      pos: [...lt.pos],
      radius: lt.radius * (0.80 + 0.20 * rise),
      color: [...lt.color],
      intensity,
    });
  }
  lights.sort((a, b) => b.intensity - a.intensity);
  if (lights.length > MAX_EXPORT_LIGHTS) lights.length = MAX_EXPORT_LIGHTS;

  const debris: BlastDebrisInstance[] = [];
  for (const d of state.debris) {
    const u = clamp(d.age / Math.max(d.dur, 0.01), 0, 1);
    const fade = u < 0.78 ? 1 : clamp((1 - u) / 0.22, 0, 1);
    if (fade <= 0.02) continue;
    debris.push({
      pos: [...d.pos],
      halfExt: [...d.halfExt],
      rot: [...d.rot],
      shade: [...d.shade],
      alpha: fade,
      hot: d.hot,
      seed: d.seed,
      kind: d.kind,
    });
  }

  const fwd = normalize3([cameraForward[0], cameraForward[1], cameraForward[2]], [0, 0, -1]);
  const viewDepth = (p: readonly [number, number, number]) =>
    (p[0] - cameraPos[0]) * fwd[0] + (p[1] - cameraPos[1]) * fwd[1] + (p[2] - cameraPos[2]) * fwd[2];

  const sprites: BlastSpriteInstance[] = [];
  for (const p of state.sprites) {
    const z = viewDepth(p.pos);
    if (z < -p.size1) continue;
    const u = clamp(p.age / Math.max(p.dur, 0.01), 0, 1);
    const fadeIn = p.role >= 2 ? Math.min(1, u / 0.025) : Math.min(1, p.age / 0.07);

    let alpha = 0;
    let grow = 0;
    let frame = u;
    let cool = 1;

    if (p.role === 0 && p.slowLinger) {
      // Crisp two-phase UV animation:
      // Phase 1 (0..1.05s): brisk fireball eruption (frame0..106)
      // Phase 2 (1.05s..3.4s): cubic ease-out deceleration across smoke frames -> STOP at frame1 (~238)
      // Phase 3 (3.4s..dur ~7.2-11.5s): held briefly on final frame 238, fading smoothly without dragging on
      const fireEnd = Math.min(1.05, p.dur * 0.14);
      const smokeEnd = Math.min(3.40, p.dur * 0.42);
      const smokeFrame = Math.min(106, p.frame0 + (p.frame1 - p.frame0) * 0.445);
      if (p.age <= fireEnd) {
        const tF = clamp(p.age / Math.max(fireEnd, 0.05), 0, 1);
        frame = p.frame0 + (smokeFrame - p.frame0) * Math.pow(tF, 0.84);
      } else if (p.age <= smokeEnd) {
        const tS = clamp((p.age - fireEnd) / Math.max(smokeEnd - fireEnd, 0.1), 0, 1);
        const ease = 1 - Math.pow(1 - tS, 2.5);
        frame = smokeFrame + (p.frame1 - smokeFrame) * ease;
      } else {
        frame = p.frame1;
      }
      frame = clamp(frame, 0, MAX_SPRITE_FRAME);

      const fadeStart = Math.min(1.85, p.dur * 0.24);
      const fadeU = p.age <= fadeStart ? 0 : clamp((p.age - fadeStart) / Math.max(p.dur - fadeStart, 0.5), 0, 1);
      const fadeOut = Math.pow(1 - fadeU, 1.55);
      alpha = clamp(p.alpha * fadeIn * fadeOut, 0, 1);
      grow = 1 - Math.exp(-u * 6.2);
      cool = clamp(1 - Math.min(1, p.age / 3.8) * 0.14, 0.86, 1.0);
    } else {
      const fadePow = p.role === 3 ? 1.15 : p.additive > 0.5 ? 1.45 : p.role === 5 ? 1.40 : 1.65;
      const fadeOut = 1 - Math.pow(u, fadePow);
      alpha = clamp(p.alpha * fadeIn * fadeOut, 0, 1);
      grow =
        p.role === 3
          ? 1 - Math.pow(1 - u, 2.2)
          : p.role === 1
            ? 1 - Math.exp(-u * 5.0)
            : 1 - (1 - u) * (1 - u);
      if (p.role === 0) {
        frame = clamp(p.frame0 + (p.frame1 - p.frame0) * Math.pow(u, p.framePow), 0, MAX_SPRITE_FRAME);
        cool = clamp(1 - u * 0.22, 0.78, 1);
      }
    }

    if (alpha <= 0.005) continue;

    sprites.push({
      pos: [...p.pos],
      size: p.size0 + (p.size1 - p.size0) * grow,
      rot: p.role === 0 ? 0 : p.rot,
      frame,
      alpha,
      additive: p.additive,
      role: p.role,
      preset: p.preset,
      dir: [...p.dir],
      tint: [p.tint[0] * cool, p.tint[1] * (p.role === 0 ? cool : 1), p.tint[2] * (p.role === 0 ? cool : 1)],
      seed: p.seed,
      viewZ: z,
    });
  }

  for (const j of state.jets) {
    if (j.delay > 0) continue;
    const u = clamp(j.age / Math.max(j.dur, 0.01), 0, 1);
    if (u > 0.68) continue;
    const z = viewDepth(j.pos);
    if (z < -1) continue;
    sprites.push({
      pos: [...j.pos],
      size: j.sizeScale * 1.15 * (1 - u * 0.45),
      rot: 0,
      frame: 6 + u * 64,
      alpha: (1 - u / 0.68) * 0.9,
      additive: 1,
      role: 0,
      preset: j.preset,
      dir: [0, 1, 0],
      tint: [2.1 * j.intensity, 1.25 * j.intensity, 0.55],
      seed: u * 13,
      viewZ: z,
    });
  }

  // Back-to-front ordering
  sprites.sort((a, b) => b.viewZ - a.viewZ);
  return { sprites, debris, lights };
}

/**
 * Priority-bucketed sprite selection when a renderer hits its per-frame instance budget.
 * Guarantees ALL active main fireball sprite sheets (role 0), flashes (2), and shockwaves (3)
 * survive multi-blast overlap ahead of excess smoke puffs (1), debris trails (5), and sparks (4).
 */
export function selectSpritesWithinBudget(
  sprites: BlastSpriteInstance[],
  budget: number,
): BlastSpriteInstance[] {
  if (sprites.length <= budget) return sprites;
  const primary: BlastSpriteInstance[] = [];
  const smoke: BlastSpriteInstance[] = [];
  const fx: BlastSpriteInstance[] = [];
  for (const s of sprites) {
    if (s.role === 0 || s.role === 2 || s.role === 3) primary.push(s);
    else if (s.role === 1) smoke.push(s);
    else fx.push(s);
  }
  const pickEven = (src: BlastSpriteInstance[], maxN: number, out: BlastSpriteInstance[]) => {
    if (src.length <= maxN) {
      for (const item of src) out.push(item);
      return;
    }
    if (maxN <= 0) return;
    for (let i = 0; i < maxN; i++) {
      out.push(src[Math.floor((i * src.length) / maxN)]);
    }
  };
  const kept: BlastSpriteInstance[] = [];
  pickEven(primary, budget, kept);
  const rem = Math.max(0, budget - kept.length);
  let smokeCap = Math.min(smoke.length, Math.floor((rem * 55) / 100));
  const fxCap = Math.min(fx.length, rem - smokeCap);
  if (smokeCap + fxCap < rem) {
    smokeCap = Math.min(smoke.length, rem - fxCap);
  }
  pickEven(smoke, smokeCap, kept);
  pickEven(fx, fxCap, kept);
  kept.sort((a, b) => b.viewZ - a.viewZ);
  return kept;
}
