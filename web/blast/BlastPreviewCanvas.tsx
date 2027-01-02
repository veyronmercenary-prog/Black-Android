import { useEffect, useRef } from 'react';
import * as THREE from 'three';
import { RoomEnvironment } from 'three/examples/jsm/environments/RoomEnvironment.js';
import { OrbitControls } from 'three/examples/jsm/controls/OrbitControls.js';
import {
  applyWallWeaponHit,
  buildBlastRenderData,
  selectSpritesWithinBudget,
  spawnBlastFx,
  tickBlastFx,
  type BlastPresetId,
  type BlastSimState,
  type WeaponTestProfile,
} from './blastSim';
import { blastAudioWeb } from './blastAudioWeb';

export type EnvLightingMode = 'night' | 'dusk' | 'day';
export type InteractionMode = 'detonate' | 'shoot';

export interface BlastPreviewCanvasProps {
  simRef: React.MutableRefObject<BlastSimState>;
  preset: BlastPresetId;
  radius: number;
  lighting: EnvLightingMode;
  interactionMode: InteractionMode;
  explosiveWall: boolean;
  weapon: WeaponTestProfile;
  paused: boolean;
  timeScale: number;
  onSimUpdate: (stats: {
    sprites: number;
    debris: number;
    lights: number;
    wallHpPct: number;
    wallStage: number;
    wallDestroyed: boolean;
    fps: number;
    clipLabel: string;
  }) => void;
  onCameraSync?: (pos: [number, number, number]) => void;
  stepSignal: number;
}

const MAX_LIGHTS = 4;
const MAX_SPRITES = 2200;
const MAX_DEBRIS = 240;

function makeConcreteTextures() {
  const cAlbedo = document.createElement('canvas');
  cAlbedo.width = 256;
  cAlbedo.height = 256;
  const ctxA = cAlbedo.getContext('2d')!;
  ctxA.fillStyle = '#5c5850';
  ctxA.fillRect(0, 0, 256, 256);

  const cBump = document.createElement('canvas');
  cBump.width = 256;
  cBump.height = 256;
  const ctxB = cBump.getContext('2d')!;
  ctxB.fillStyle = '#808080';
  ctxB.fillRect(0, 0, 256, 256);

  let s = 1337;
  const rnd = () => {
    s = (s * 1664525 + 1013904223) >>> 0;
    return s / 4294967296;
  };
  for (let i = 0; i < 3200; i++) {
    const x = rnd() * 256;
    const y = rnd() * 256;
    const sz = 1 + rnd() * 5;
    const v = Math.floor(68 + rnd() * 52);
    ctxA.fillStyle = `rgb(${v},${v - 2},${v - 5})`;
    ctxA.fillRect(x, y, sz, sz);
    const b = Math.floor(96 + rnd() * 68);
    ctxB.fillStyle = `rgb(${b},${b},${b})`;
    ctxB.fillRect(x, y, sz, sz);
  }
  // Panel joints & grunge
  ctxA.strokeStyle = 'rgba(20,18,15,0.45)';
  ctxA.lineWidth = 2;
  ctxB.strokeStyle = '#303030';
  ctxB.lineWidth = 3;
  for (let g = 64; g < 256; g += 64) {
    ctxA.beginPath();
    ctxA.moveTo(0, g);
    ctxA.lineTo(256, g);
    ctxA.stroke();
    ctxB.beginPath();
    ctxB.moveTo(0, g);
    ctxB.lineTo(256, g);
    ctxB.stroke();
  }

  const map = new THREE.CanvasTexture(cAlbedo);
  map.wrapS = map.wrapT = THREE.RepeatWrapping;
  map.colorSpace = THREE.SRGBColorSpace;
  const bump = new THREE.CanvasTexture(cBump);
  bump.wrapS = bump.wrapT = THREE.RepeatWrapping;
  return { map, bump };
}

function makeAsphaltTextures() {
  const c = document.createElement('canvas');
  c.width = 256;
  c.height = 256;
  const ctx = c.getContext('2d')!;
  ctx.fillStyle = '#252320';
  ctx.fillRect(0, 0, 256, 256);

  let s = 9001;
  const rnd = () => {
    s = (s * 1664525 + 1013904223) >>> 0;
    return s / 4294967296;
  };
  for (let i = 0; i < 4200; i++) {
    const x = rnd() * 256;
    const y = rnd() * 256;
    const v = Math.floor(26 + rnd() * 28);
    ctx.fillStyle = `rgb(${v},${v},${v - 2})`;
    ctx.fillRect(x, y, 2, 2);
  }
  // Tactical yard grid lines
  ctx.strokeStyle = 'rgba(210,165,68,0.18)';
  ctx.lineWidth = 2;
  ctx.strokeRect(2, 2, 252, 252);

  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  tex.repeat.set(16, 16);
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

function makeHazardStripeTexture() {
  const c = document.createElement('canvas');
  c.width = 128;
  c.height = 128;
  const ctx = c.getContext('2d')!;
  ctx.fillStyle = '#d9a226';
  ctx.fillRect(0, 0, 128, 128);
  ctx.fillStyle = '#1b1915';
  for (let i = -128; i < 256; i += 32) {
    ctx.beginPath();
    ctx.moveTo(i, 0);
    ctx.lineTo(i + 16, 0);
    ctx.lineTo(i + 144, 128);
    ctx.lineTo(i + 128, 128);
    ctx.closePath();
    ctx.fill();
  }
  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  tex.colorSpace = THREE.SRGBColorSpace;
  return tex;
}

function makeSmokeVolumeTexture() {
  const size = 192;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;
  const img = ctx.createImageData(size, size);
  const data = img.data;

  const hash = (ix: number, iy: number) => {
    const n = Math.sin(ix * 127.1 + iy * 311.7) * 43758.5453123;
    return n - Math.floor(n);
  };
  const vnoise = (x: number, y: number, period: number) => {
    const xi = Math.floor(x);
    const yi = Math.floor(y);
    const xf = x - xi;
    const yf = y - yi;
    const u = xf * xf * (3 - 2 * xf);
    const v = yf * yf * (3 - 2 * yf);
    const x0 = ((xi % period) + period) % period;
    const x1 = (x0 + 1) % period;
    const y0 = ((yi % period) + period) % period;
    const y1 = (y0 + 1) % period;
    const a = hash(x0, y0);
    const b = hash(x1, y0);
    const d = hash(x0, y1);
    const e = hash(x1, y1);
    return a + (b - a) * u + (d - a) * v + (a - b - d + e) * u * v;
  };
  const fbm = (x: number, y: number) => {
    let sum = 0;
    let amp = 0.5;
    let freq = 4;
    for (let o = 0; o < 4; o++) {
      sum += amp * vnoise(x * freq, y * freq, freq);
      freq *= 2;
      amp *= 0.5;
    }
    return sum;
  };

  for (let py = 0; py < size; py++) {
    for (let px = 0; px < size; px++) {
      const u = px / size;
      const v = py / size;
      const cx = u * 2 - 1;
      const cy = v * 2 - 1;
      const r = Math.hypot(cx, cy);
      const n = fbm(u, v);
      const nx = fbm(u + 0.02, v) - n;
      const ny = fbm(u, v + 0.02) - n;
      const radial = Math.max(0, Math.min(1, 1 - (r - 0.25 + (0.5 - n) * 0.42) / 0.72));
      const idx = (py * size + px) * 4;
      data[idx] = Math.max(0, Math.min(255, Math.round((0.5 + nx * 3.5) * 255)));
      data[idx + 1] = Math.max(0, Math.min(255, Math.round((0.5 + ny * 3.5) * 255)));
      data[idx + 2] = Math.max(0, Math.min(255, Math.round((0.42 + n * 0.58) * 255)));
      data[idx + 3] = Math.max(0, Math.min(255, Math.round(radial * radial * (0.55 + n * 0.45) * 255)));
    }
  }
  ctx.putImageData(img, 0, 0);
  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = tex.wrapT = THREE.RepeatWrapping;
  return tex;
}

function makeDebrisTrailTexture() {
  // 512x512 HD 2x2 atlas of domain-warped ragged billowing cauliflower smoke puffs with baked normals
  // RGB: (nx, ny, depth/billow height), A: crisp turbulent irregular silhouette (no smooth hose!)
  const size = 512;
  const half = size / 2;
  const c = document.createElement('canvas');
  c.width = size;
  c.height = size;
  const ctx = c.getContext('2d')!;
  const img = ctx.createImageData(size, size);
  const data = img.data;

  const hash2 = (ix: number, iy: number, seed: number) => {
    const n = Math.sin(ix * 127.1 + iy * 311.7 + seed * 74.7) * 43758.5453123;
    return n - Math.floor(n);
  };
  const vnoise = (fx: number, fy: number, seed: number) => {
    const ix = Math.floor(fx);
    const iy = Math.floor(fy);
    let ux = fx - ix;
    let uy = fy - iy;
    ux = ux * ux * (3 - 2 * ux);
    uy = uy * uy * (3 - 2 * uy);
    const a = hash2(ix, iy, seed);
    const b = hash2(ix + 1, iy, seed);
    const d = hash2(ix, iy + 1, seed);
    const e = hash2(ix + 1, iy + 1, seed);
    return a + (b - a) * ux + (d - a) * uy + (a - b - d + e) * ux * uy;
  };
  const fbm = (fx: number, fy: number, seed: number) => {
    let sum = 0;
    let amp = 0.5;
    let freq = 1;
    for (let o = 0; o < 5; o++) {
      sum += amp * vnoise(fx * freq, fy * freq, seed + o * 13.3);
      freq *= 2.04;
      amp *= 0.5;
    }
    return sum;
  };

  for (let ty = 0; ty < 2; ty++) {
    for (let tx = 0; tx < 2; tx++) {
      const tileSeed = (ty * 2 + tx) * 19.7 + 3.1;
      // 3-4 overlapping irregular sub-lobes per puff variant for organic cauliflower silhouette
      const lobes = [
        { ox: -0.22 + (hash2(tx, ty, 1) - 0.5) * 0.14, oy: -0.14 + (hash2(tx, ty, 2) - 0.5) * 0.18, r: 0.54 },
        { ox: 0.22 + (hash2(tx, ty, 3) - 0.5) * 0.14, oy: 0.10 + (hash2(tx, ty, 4) - 0.5) * 0.18, r: 0.50 },
        { ox: (hash2(tx, ty, 5) - 0.5) * 0.26, oy: -0.22 + (hash2(tx, ty, 6) - 0.5) * 0.16, r: 0.46 },
        { ox: (hash2(tx, ty, 7) - 0.5) * 0.18, oy: 0.22 + (hash2(tx, ty, 8) - 0.5) * 0.14, r: 0.42 },
      ];

      const sampleDensity = (cx: number, cy: number) => {
        const wx = (fbm(cx * 2.1 + 3.4, cy * 2.1 - 1.7, tileSeed) - 0.5) * 0.44;
        const wy = (fbm(cx * 2.1 - 2.3, cy * 2.1 + 4.1, tileSeed + 7.7) - 0.5) * 0.44;
        const px = cx + wx;
        const py = cy + wy;
        let maxLobe = 0;
        for (const l of lobes) {
          const d = Math.hypot(px - l.ox, py - l.oy) / l.r;
          const v = Math.max(0, 1 - d);
          if (v > maxLobe) maxLobe = v;
        }
        const detail = fbm(px * 4.8 + 11.2, py * 4.8 - 6.5, tileSeed + 31.1);
        const crisp = fbm(px * 9.5 - 4.1, py * 9.5 + 8.3, tileSeed + 53.7);
        const edgeDist = Math.hypot(cx, cy);
        const edgeMask = Math.max(0, 1 - Math.max(0, edgeDist - 0.68) / 0.30);
        const raw = (maxLobe * (0.68 + 0.58 * detail) + (crisp - 0.48) * 0.26) * edgeMask;
        return Math.max(0, Math.min(1, raw));
      };

      const heightMap = new Float32Array(half * half);
      for (let py = 0; py < half; py++) {
        const cy = (py / (half - 1)) * 2 - 1;
        for (let px = 0; px < half; px++) {
          const cx = (px / (half - 1)) * 2 - 1;
          heightMap[py * half + px] = sampleDensity(cx, cy);
        }
      }

      for (let py = 0; py < half; py++) {
        const y0 = Math.max(0, py - 1);
        const y1 = Math.min(half - 1, py + 1);
        for (let px = 0; px < half; px++) {
          const x0 = Math.max(0, px - 1);
          const x1 = Math.min(half - 1, px + 1);
          const h = heightMap[py * half + px];
          const dx = (heightMap[py * half + x1] - heightMap[py * half + x0]) * 4.2;
          const dy = (heightMap[y1 * half + px] - heightMap[y0 * half + px]) * 4.2;
          const alpha = Math.max(0, Math.min(1, (h - 0.08) / 0.56));
          const smoothA = alpha * alpha * (3 - 2 * alpha);
          const idx = ((ty * half + py) * size + (tx * half + px)) * 4;
          data[idx] = Math.max(0, Math.min(255, Math.round((0.5 - dx * 0.5) * 255)));
          data[idx + 1] = Math.max(0, Math.min(255, Math.round((0.5 - dy * 0.5) * 255)));
          data[idx + 2] = Math.max(0, Math.min(255, Math.round((0.36 + h * 0.64) * 255)));
          data[idx + 3] = Math.round(smoothA * 255);
        }
      }
    }
  }
  ctx.putImageData(img, 0, 0);
  const tex = new THREE.CanvasTexture(c);
  tex.wrapS = THREE.ClampToEdgeWrapping;
  tex.wrapT = THREE.ClampToEdgeWrapping;
  return tex;
}

function createFracturedRubbleGeometry(): THREE.BufferGeometry {
  // Irregular beveled polyhedron so flying debris looks like real fractured masonry/concrete slabs (never uniform cubes)
  const g = new THREE.BoxGeometry(2, 2, 2, 2, 2, 2);
  const pos = g.attributes.position;
  for (let i = 0; i < pos.count; i++) {
    let x = pos.getX(i);
    let y = pos.getY(i);
    let z = pos.getZ(i);
    const j1 = Math.sin(x * 3.1 + y * 5.7 + z * 2.3) * 0.14;
    const j2 = Math.cos(z * 4.2 + x * 2.8) * 0.14;
    x *= 0.92 + j1;
    y *= 0.90 + j2 * 0.6;
    z *= 0.92 - j1 * 0.7;
    pos.setXYZ(i, x, y, z);
  }
  g.computeVertexNormals();
  return g;
}

const SPRITE_VS = /* glsl */ `
attribute float aFrame;
attribute float aAlpha;
attribute float aAdditive;
attribute float aRole;
attribute float aPreset;
attribute float aSeed;
attribute vec3 aTint;
attribute vec3 aDir;
attribute vec3 aWorldCenter;
attribute float aSize;
attribute float aRot;

varying vec2 vUv;
varying float vFrame;
varying float vAlpha;
varying float vAdditive;
varying float vRole;
varying float vPreset;
varying vec3 vTint;
varying float vSeed;
varying vec3 vWorldPos;

uniform vec3 uCamRight;
uniform vec3 uCamUp;
uniform vec3 uCamPos;

void main() {
  vUv = uv;
  vFrame = aFrame;
  vAlpha = aAlpha;
  vAdditive = aAdditive;
  vRole = aRole;
  vPreset = aPreset;
  vTint = aTint;
  vSeed = aSeed;

  vec2 local = position.xy;
  vec3 worldPos;

  if (aRole > 4.5) {
    // Role 5: Rotating chaotic HD billowing smoke puff quad (no hose/tube stretching)
    float c = cos(aRot);
    float s = sin(aRot);
    float squash = 0.86 + 0.28 * fract(aSeed * 0.137);
    vec2 pLocal = vec2(local.x, local.y * squash);
    vec2 rLocal = vec2(pLocal.x * c - pLocal.y * s, pLocal.x * s + pLocal.y * c);
    worldPos = aWorldCenter + (uCamRight * rLocal.x + uCamUp * rLocal.y) * aSize;
  } else if (aRole > 2.5 && aRole < 3.5) {
    // Role 3: Ground / normal aligned shockwave ring
    vec3 n = normalize(length(aDir) > 0.001 ? aDir : vec3(0.0, 1.0, 0.0));
    vec3 ref = abs(n.y) > 0.85 ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
    vec3 r = normalize(cross(ref, n));
    vec3 u = cross(n, r);
    worldPos = aWorldCenter + (r * local.x + u * local.y) * aSize;
  } else if (aRole > 3.5) {
    // Role 4: Sleek velocity-aligned glowing spark streak & rising thermal embers
    vec3 velDir = normalize(length(aDir) > 0.001 ? aDir : vec3(0.0, 1.0, 0.0));
    vec3 toCam = normalize(uCamPos - aWorldCenter);
    vec3 side = cross(toCam, velDir);
    if (length(side) < 0.001) side = uCamRight;
    worldPos = aWorldCenter + side * (local.x * aSize * 0.16) + velDir * (local.y * aSize * 1.95);
  } else {
    // Upright billboard (role 0 sheet keeps rot = 0)
    float c = cos(aRot);
    float s = sin(aRot);
    vec2 rLocal = vec2(local.x * c - local.y * s, local.x * s + local.y * c);
    float smokeCompact = (aRole > 0.5 && aRole < 1.5) ? 0.78 : 1.0;
    worldPos = aWorldCenter + (uCamRight * rLocal.x + uCamUp * rLocal.y) * (aSize * smokeCompact);
  }

  vWorldPos = worldPos;
  gl_Position = projectionMatrix * viewMatrix * vec4(worldPos, 1.0);
}
`;

const SPRITE_FS = /* glsl */ `
precision highp float;

varying vec2 vUv;
varying float vFrame;
varying float vAlpha;
varying float vAdditive;
varying float vRole;
varying float vPreset;
varying vec3 vTint;
varying float vSeed;
varying vec3 vWorldPos;

uniform sampler2D uSheetTex;
uniform sampler2D uSmokeTex;
uniform sampler2D uTrailTex;
uniform vec3 uAmbient;
uniform vec3 uSunColor;
uniform vec4 uLightPos[4];
uniform vec4 uLightColor[4];
uniform float uSheetReady;

vec4 sampleSheetCell(float frameIdx) {
  float idx = clamp(floor(frameIdx), 0.0, 238.0);
  float col = mod(idx, 16.0);
  float row = floor(idx / 16.0);
  vec2 uvCell = vec2((col + vUv.x) / 16.0, (15.0 - row + vUv.y) / 16.0);
  return texture2D(uSheetTex, uvCell);
}

vec3 evalBlastLights(vec3 wp, vec3 approxN) {
  vec3 sum = vec3(0.0);
  for (int i = 0; i < 4; i++) {
    float rad = uLightPos[i].w;
    if (rad <= 0.01) continue;
    vec3 toL = uLightPos[i].xyz - wp;
    float d = length(toL);
    if (d < rad) {
      float att = pow(1.0 - d / rad, 1.35);
      float ndl = clamp(dot(approxN, normalize(toL)) * 0.55 + 0.45, 0.25, 1.0);
      sum += uLightColor[i].rgb * uLightColor[i].w * att * ndl;
    }
  }
  return sum;
}

void main() {
  vec2 centered = vUv * 2.0 - 1.0;
  float r = length(centered);

  // Role 5: HD 2x2 billowing chaotic debris smoke puff atlas with baked normal shading
  if (vRole > 4.5) {
    float tile = mod(floor(vSeed * 17.3), 4.0);
    float tx = mod(tile, 2.0);
    float ty = floor(tile / 2.0);
    float flipX = mod(floor(vSeed * 7.1), 2.0);
    float flipY = mod(floor(vSeed * 11.7), 2.0);
    vec2 subUv = vec2(flipX > 0.5 ? (1.0 - vUv.x) : vUv.x, flipY > 0.5 ? (1.0 - vUv.y) : vUv.y);
    // Inset slightly inside tile to prevent linear bleeding across atlas borders
    subUv = 0.02 + subUv * 0.96;
    vec2 tuv = vec2((tx + subUv.x) * 0.5, (ty + subUv.y) * 0.5);
    vec4 tr = texture2D(uTrailTex, tuv);
    float circ = 1.0 - smoothstep(0.76, 1.0, r);
    float a = tr.a * circ * vAlpha;
    if (a < 0.006) discard;
    vec3 pbrN = normalize(vec3(
      centered.x * 0.42 + (tr.r - 0.5) * 1.9,
      centered.y * 0.42 + (tr.g - 0.5) * 1.9,
      sqrt(max(0.14, 1.0 - r * r * 0.65))
    ));
    vec3 sunDir = normalize(vec3(0.45, 0.82, 0.35));
    float sunWrap = clamp(dot(pbrN, sunDir) * 0.5 + 0.5, 0.36, 1.0);
    vec3 bGlow = min(evalBlastLights(vWorldPos, pbrN), vec3(1.10, 0.72, 0.36));
    vec3 envLit = max(uAmbient * 1.05, vec3(0.18, 0.17, 0.16)) + uSunColor * sunWrap * 0.62 + bGlow;
    vec3 col = vTint * envLit * (0.62 + tr.b * 0.48);
    gl_FragColor = vec4(col, a);
    return;
  }

  // Role 0: Upright animated blast_sheet.png (0..238) with soft circular silhouette mask
  if (vRole < 0.5) {
    vec4 s0 = sampleSheetCell(vFrame);
    vec4 s1 = sampleSheetCell(min(vFrame + 1.0, 238.0));
    float fracF = fract(vFrame);
    float blendThresh = mix(0.72, 0.15, smoothstep(106.0, 238.0, vFrame));
    float sharpBlend = smoothstep(blendThresh, 1.0, fracF);
    vec4 tex = mix(s0, s1, sharpBlend);
    if (uSheetReady < 0.5) {
      float d = exp(-r * r * 3.5);
      tex = vec4(1.0, 0.65, 0.25, d);
    }
    float roundMask = 1.0 - smoothstep(0.76, 1.02, r);
    float a = tex.a * roundMask * vAlpha;
    if (a < 0.012) discard;
    float luma = dot(tex.rgb, vec3(0.299, 0.587, 0.114));
    float ashPhase = smoothstep(88.0, 178.0, vFrame);
    float flameMask = smoothstep(0.22, 0.70, luma) * (1.0 - ashPhase * 0.90);
    vec3 approxN = normalize(vec3(centered.x, centered.y, 0.65));
    vec3 envLit = max(uAmbient * 1.12, vec3(0.20, 0.19, 0.18)) + uSunColor * 0.56 + min(evalBlastLights(vWorldPos, approxN), vec3(1.25, 0.85, 0.45));
    vec3 sheetTint = mix(vTint, vec3(0.46, 0.43, 0.40), ashPhase * 0.85);
    vec3 smokeCol = tex.rgb * sheetTint * envLit;
    vec3 fireCol = tex.rgb * vTint * (1.25 + 0.75 * flameMask);
    vec3 col = mix(smokeCol, fireCol, flameMask);
    if (vAdditive > 0.5) {
      gl_FragColor = vec4(col * a * 1.15, a);
    } else {
      gl_FragColor = vec4(col, a);
    }
    return;
  }

  // Role 1: Fast PBR Volumetric Curl Smoke Plume (baked normal + density, natural atmospheric brightness)
  if (vRole < 1.5) {
    if (r > 1.0) discard;
    float u = clamp(vFrame, 0.0, 1.0);
    vec2 scrollUv = vUv + vec2(sin(vSeed) * 0.25, cos(vSeed * 1.3) * 0.25 - u * 0.18);
    vec4 sm = texture2D(uSmokeTex, scrollUv);
    float radialFade = 1.0 - smoothstep(0.45, 1.0, r);
    float a = sm.a * radialFade * vAlpha * 0.68;
    if (a < 0.008) discard;

    vec3 pbrN = normalize(vec3(
      centered.x * 0.55 + (sm.r - 0.5) * 1.8,
      centered.y * 0.55 + (sm.g - 0.5) * 1.8,
      sqrt(max(0.12, 1.0 - r * r * 0.65))
    ));
    vec3 sunDir = normalize(vec3(0.45, 0.82, 0.35));
    float sunWrap = clamp(dot(pbrN, sunDir) * 0.5 + 0.5, 0.38, 1.0);
    vec3 blastGlow = min(evalBlastLights(vWorldPos, pbrN), vec3(1.15, 0.76, 0.38));
    float warmCore = smoothstep(0.75, 0.0, r) * (1.0 - u) * 0.42;
    vec3 envSmoke = max(uAmbient * 1.05, vec3(0.18, 0.17, 0.16)) + uSunColor * sunWrap * 0.62 + blastGlow;
    vec3 col = vTint * envSmoke * (0.64 + sm.b * 0.44) + blastGlow * warmCore * 0.24;
    gl_FragColor = vec4(col, a);
    return;
  }

  // Role 2: HDR Optical Flash & Bloom Pulse
  if (vRole < 2.5) {
    if (r > 1.0) discard;
    float core = exp(-r * r * 6.5);
    float anamorphic = exp(-centered.y * centered.y * 28.0) * exp(-abs(centered.x) * 2.4) * 0.42;
    float glow = (core + anamorphic) * (1.0 - smoothstep(0.7, 1.0, r));
    vec3 col = vTint * glow * vAlpha;
    gl_FragColor = vec4(col, glow * vAlpha);
    return;
  }

  // Role 3: Ground Concussion Shockwave Pressure Ring / Ground Dust Wave
  if (vRole < 3.5) {
    if (r > 1.0) discard;
    float u = clamp(vFrame, 0.0, 1.0);
    float ringPos = mix(0.32, 0.88, u);
    float width = mix(0.18, 0.075, u);
    float ring = exp(-pow((r - ringPos) / width, 2.0));
    float a = ring * vAlpha;
    if (a < 0.008) discard;
    if (vAdditive > 0.5) {
      gl_FragColor = vec4(vTint * a * 0.65, a);
    } else {
      vec3 envDust = max(uAmbient * 1.1, vec3(0.30, 0.30, 0.30)) + uSunColor * 0.65;
      gl_FragColor = vec4(vTint * envDust, a);
    }
    return;
  }

  // Role 4: Sleek Ballistic Molten Spark Streak & Floating Embers
  float dX = abs(centered.x);
  float dY = abs(centered.y);
  float streak = exp(-dX * dX * 18.0) * exp(-dY * dY * 3.8);
  if (streak < 0.02) discard;
  gl_FragColor = vec4(vTint * streak * vAlpha * 1.5, streak * vAlpha);
}
`;

const DEBRIS_VS = /* glsl */ `
attribute vec3 aPos;
attribute vec3 aHalfExt;
attribute vec3 aRot;
attribute vec3 aShade;
attribute float aAlpha;
attribute float aHot;
attribute float aKind;

varying vec3 vWorldPos;
varying vec3 vWorldNormal;
varying vec3 vShade;
varying float vAlpha;
varying float vHot;
varying float vKind;
varying vec2 vUv;

mat3 eulerMat(vec3 r) {
  float cx = cos(r.x), sx = sin(r.x);
  float cy = cos(r.y), sy = sin(r.y);
  float cz = cos(r.z), sz = sin(r.z);
  return mat3(
    cy * cz, cx * sz + sx * sy * cz, sx * sz - cx * sy * cz,
    -cy * sz, cx * cz - sx * sy * sz, sx * cz + cx * sy * sz,
    sy, -sx * cy, cx * cy
  );
}

void main() {
  mat3 rm = eulerMat(aRot);
  vec3 localPos = position * aHalfExt;
  vec3 worldPos = aPos + rm * localPos;
  vWorldPos = worldPos;
  vWorldNormal = normalize(rm * normal);
  vShade = aShade;
  vAlpha = aAlpha;
  vHot = aHot;
  vKind = aKind;
  vUv = uv;
  gl_Position = projectionMatrix * viewMatrix * vec4(worldPos, 1.0);
}
`;

const DEBRIS_FS = /* glsl */ `
precision highp float;

varying vec3 vWorldPos;
varying vec3 vWorldNormal;
varying vec3 vShade;
varying float vAlpha;
varying float vHot;
varying float vKind;
varying vec2 vUv;

uniform sampler2D uConcreteTex;
uniform vec3 uCamPos;
uniform vec3 uAmbient;
uniform vec3 uSunColor;
uniform vec4 uLightPos[4];
uniform vec4 uLightColor[4];

void main() {
  vec3 n = normalize(vWorldNormal);
  vec3 viewDir = normalize(uCamPos - vWorldPos);
  vec3 sunDir = normalize(vec3(0.45, 0.85, 0.35));
  float diff = clamp(dot(n, sunDir), 0.0, 1.0);

  float isSteel = step(0.5, vKind) * (1.0 - step(2.5, vKind));
  vec3 tex = texture2D(uConcreteTex, vUv * 1.5).rgb;
  vec3 liftedTex = pow(max(tex, vec3(0.02)), vec3(0.58));
  // Concrete/brick uses architectural grain texture; rebar/metal plates use brushed metal sheen
  vec3 concreteBase = liftedTex * vShade * 1.08;
  vec3 steelBase = mix(vShade, vShade * (0.85 + liftedTex * 0.32), 0.45);
  vec3 base = mix(concreteBase, steelBase, isSteel);

  vec3 lit = base * (max(uAmbient * 1.45, vec3(0.26)) + uSunColor * diff * 1.05);
  if (isSteel > 0.5) {
    vec3 h = normalize(sunDir + viewDir);
    float spec = pow(clamp(dot(n, h), 0.0, 1.0), 28.0);
    lit += uSunColor * spec * 0.45;
  }

  for (int i = 0; i < 4; i++) {
    float rad = uLightPos[i].w;
    if (rad <= 0.01) continue;
    vec3 toL = uLightPos[i].xyz - vWorldPos;
    float d = length(toL);
    if (d < rad) {
      float att = pow(1.0 - d / rad, 1.65);
      vec3 lDir = normalize(toL);
      float ndl = clamp(dot(n, lDir), 0.05, 1.0);
      lit += base * uLightColor[i].rgb * uLightColor[i].w * att * ndl * 0.85;
      if (isSteel > 0.5) {
        vec3 hl = normalize(lDir + viewDir);
        float lSpec = pow(clamp(dot(n, hl), 0.0, 1.0), 22.0);
        lit += uLightColor[i].rgb * uLightColor[i].w * att * lSpec * 0.40;
      }
    }
  }

  float rim = pow(clamp(1.0 - abs(dot(n, viewDir)), 0.0, 1.0), 2.4);
  lit += vec3(1.35, 0.44, 0.08) * vHot * rim * 0.45;
  gl_FragColor = vec4(lit, vAlpha);
}
`;

export function BlastPreviewCanvas({
  simRef,
  preset,
  radius,
  lighting,
  interactionMode,
  explosiveWall,
  weapon,
  paused,
  timeScale,
  onSimUpdate,
  onCameraSync,
  stepSignal,
}: BlastPreviewCanvasProps) {
  const containerRef = useRef<HTMLDivElement | null>(null);
  const propsRef = useRef({
    preset,
    radius,
    lighting,
    interactionMode,
    explosiveWall,
    weapon,
    paused,
    timeScale,
    onSimUpdate,
    onCameraSync,
  });
  propsRef.current = {
    preset,
    radius,
    lighting,
    interactionMode,
    explosiveWall,
    weapon,
    paused,
    timeScale,
    onSimUpdate,
    onCameraSync,
  };

  const stepQueueRef = useRef(0);
  useEffect(() => {
    if (stepSignal > 0) stepQueueRef.current += 1;
  }, [stepSignal]);

  useEffect(() => {
    const container = containerRef.current;
    if (!container) return;

    const isWebDriver = typeof navigator !== 'undefined' && Boolean((navigator as { webdriver?: boolean }).webdriver);
    const renderer = new THREE.WebGLRenderer({
      antialias: !isWebDriver,
      powerPreference: 'high-performance',
      alpha: false,
    });
    const gl = renderer.getContext();
    const dbgInfo = gl.getExtension('WEBGL_debug_renderer_info');
    const rendererStr = dbgInfo
      ? String(gl.getParameter(dbgInfo.UNMASKED_RENDERER_WEBGL))
      : String(gl.getParameter(gl.RENDERER) ?? '');
    const isSoftwareGl = isWebDriver || /swiftshader|llvmpipe|softpipe|software/i.test(rendererStr);

    renderer.setPixelRatio(isSoftwareGl ? 0.75 : Math.min(window.devicePixelRatio || 1, 2));
    renderer.setSize(container.clientWidth || 960, container.clientHeight || 540);
    renderer.toneMapping = THREE.ACESFilmicToneMapping;
    renderer.toneMappingExposure = 1.08;
    renderer.shadowMap.enabled = !isSoftwareGl;
    renderer.shadowMap.type = THREE.PCFSoftShadowMap;
    container.appendChild(renderer.domElement);

    const scene = new THREE.Scene();
    scene.background = new THREE.Color('#09090b');
    scene.fog = new THREE.FogExp2('#0c0c10', 0.016);

    const pmrem = new THREE.PMREMGenerator(renderer);
    const envTex = pmrem.fromScene(new RoomEnvironment(), 0.04).texture;
    scene.environment = envTex;

    const camera = new THREE.PerspectiveCamera(
      52,
      (container.clientWidth || 960) / (container.clientHeight || 540),
      0.1,
      180,
    );
    camera.position.set(6.5, 4.6, 15.5);

    const controls = new OrbitControls(camera, renderer.domElement);
    controls.target.set(0, 2.0, -1.5);
    controls.enableDamping = true;
    controls.dampingFactor = 0.07;
    controls.maxPolarAngle = Math.PI * 0.49;
    controls.minDistance = 5;
    controls.maxDistance = 38;
    controls.update();

    // Lighting rig (updated dynamically by `lighting` prop)
    const hemi = new THREE.HemisphereLight('#5c6f89', '#1b1815', 0.55);
    scene.add(hemi);

    const sun = new THREE.DirectionalLight('#ffd7a8', 1.2);
    sun.position.set(12, 18, 10);
    sun.castShadow = !isSoftwareGl;
    sun.shadow.mapSize.set(1024, 1024);
    sun.shadow.camera.left = -16;
    sun.shadow.camera.right = 16;
    sun.shadow.camera.top = 16;
    sun.shadow.camera.bottom = -16;
    scene.add(sun);

    // 2 warm industrial sodium warehouse lights
    const lamp1 = new THREE.PointLight('#ff9b42', 12, 18, 1.8);
    lamp1.position.set(-7.5, 6.2, -3.5);
    scene.add(lamp1);
    const lamp2 = new THREE.PointLight('#7fa4d6', 9, 18, 1.8);
    lamp2.position.set(8.5, 6.2, -3.5);
    scene.add(lamp2);

    // Procedural PBR & dedicated debris trail textures
    const concrete = makeConcreteTextures();
    const asphalt = makeAsphaltTextures();
    const hazard = makeHazardStripeTexture();
    const smokeVol = makeSmokeVolumeTexture();
    const trailTex = makeDebrisTrailTexture();

    // Ground courtyard
    const floorMat = new THREE.MeshStandardMaterial({
      map: asphalt,
      roughness: 0.86,
      metalness: 0.08,
    });
    const floor = new THREE.Mesh(new THREE.PlaneGeometry(76, 76), floorMat);
    floor.rotation.x = -Math.PI / 2;
    floor.receiveShadow = !isSoftwareGl;
    floor.name = 'ground';
    scene.add(floor);

    // Interactive Target Props & Destructible Warehouse Building Group
    const clickables: THREE.Object3D[] = [floor];

    const concreteMat = new THREE.MeshStandardMaterial({
      map: concrete.map,
      bumpMap: concrete.bump,
      bumpScale: 0.04,
      color: '#9b968d',
      roughness: 0.88,
      metalness: 0.06,
    });
    const darkSteelMat = new THREE.MeshStandardMaterial({
      color: '#2b2e33',
      roughness: 0.44,
      metalness: 0.78,
    });
    const hazardMat = new THREE.MeshStandardMaterial({
      map: hazard,
      roughness: 0.65,
      metalness: 0.25,
    });
    const fuelPipeMat = new THREE.MeshStandardMaterial({
      color: '#b83824',
      roughness: 0.42,
      metalness: 0.65,
    });

    // Destructible Warehouse Facade at z = -6
    const facadeGroup = new THREE.Group();
    scene.add(facadeGroup);

    // Permanent flanking walls + structural columns + upper lintel + roof truss
    const leftWall = new THREE.Mesh(new THREE.BoxGeometry(5.5, 6.2, 0.7), concreteMat);
    leftWall.position.set(-5.75, 3.1, -6);
    leftWall.castShadow = !isSoftwareGl;
    leftWall.receiveShadow = !isSoftwareGl;
    facadeGroup.add(leftWall);
    clickables.push(leftWall);

    const rightWall = new THREE.Mesh(new THREE.BoxGeometry(5.5, 6.2, 0.7), concreteMat);
    rightWall.position.set(5.75, 3.1, -6);
    rightWall.castShadow = !isSoftwareGl;
    rightWall.receiveShadow = !isSoftwareGl;
    facadeGroup.add(rightWall);
    clickables.push(rightWall);

    const topLintel = new THREE.Mesh(new THREE.BoxGeometry(6.2, 1.8, 0.74), concreteMat);
    topLintel.position.set(0, 5.3, -6);
    facadeGroup.add(topLintel);

    // Steel I-beam columns
    for (const bx of [-8.5, -3.1, 3.1, 8.5]) {
      const col = new THREE.Mesh(new THREE.BoxGeometry(0.45, 6.5, 0.85), darkSteelMat);
      col.position.set(bx, 3.25, -5.95);
      facadeGroup.add(col);
    }

    // Overhead steel roof truss & industrial lamp cages
    const roofBeam = new THREE.Mesh(new THREE.BoxGeometry(18.5, 0.5, 1.2), darkSteelMat);
    roofBeam.position.set(0, 6.4, -5.8);
    facadeGroup.add(roofBeam);

    // Interior room behind breachable center bay so shooting through reveals depth
    const backWall = new THREE.Mesh(new THREE.BoxGeometry(8, 6.0, 0.4), concreteMat);
    backWall.position.set(0, 3.0, -9.8);
    facadeGroup.add(backWall);

    // Intact destructible center wall bay + fuel conduit pipes & pressure gauge
    const intactBayGroup = new THREE.Group();
    facadeGroup.add(intactBayGroup);

    const centerWall = new THREE.Mesh(new THREE.BoxGeometry(6.0, 4.4, 0.65), concreteMat);
    centerWall.position.set(0, 2.2, -6);
    centerWall.name = 'destructible_wall';
    intactBayGroup.add(centerWall);
    clickables.push(centerWall);

    const hazardPlinth = new THREE.Mesh(new THREE.BoxGeometry(6.05, 0.42, 0.72), hazardMat);
    hazardPlinth.position.set(0, 0.21, -6);
    hazardPlinth.name = 'destructible_wall';
    intactBayGroup.add(hazardPlinth);
    clickables.push(hazardPlinth);

    // Fuel conduit pipes running across destructible wall
    const fuelPipe = new THREE.Mesh(new THREE.CylinderGeometry(0.16, 0.16, 5.8, 12), fuelPipeMat);
    fuelPipe.rotation.z = Math.PI / 2;
    fuelPipe.position.set(0, 2.1, -5.6);
    fuelPipe.name = 'destructible_wall';
    intactBayGroup.add(fuelPipe);
    clickables.push(fuelPipe);

    const manifoldBox = new THREE.Mesh(new THREE.BoxGeometry(1.1, 1.35, 0.45), hazardMat);
    manifoldBox.position.set(0, 2.1, -5.52);
    manifoldBox.name = 'destructible_wall';
    intactBayGroup.add(manifoldBox);
    clickables.push(manifoldBox);

    // Breached jagged opening edges + bent rebar shown once wall is destroyed
    const breachedGroup = new THREE.Group();
    breachedGroup.visible = false;
    facadeGroup.add(breachedGroup);

    for (const rx of [-2.85, -2.55, 2.55, 2.85]) {
      const rebar = new THREE.Mesh(new THREE.CylinderGeometry(0.03, 0.03, 1.1, 6), darkSteelMat);
      rebar.rotation.z = rx < 0 ? -0.45 : 0.42;
      rebar.position.set(rx * 0.92, 1.9, -5.98);
      breachedGroup.add(rebar);
    }
    const scorchedSill = new THREE.Mesh(new THREE.BoxGeometry(6.0, 0.32, 0.9), darkSteelMat);
    scorchedSill.position.set(0, 0.16, -6);
    breachedGroup.add(scorchedSill);


    // Yard tactical props: Oil Barrel Cluster + Industrial Fuel Tank + Concrete Jersey Barriers
    const makeBarrel = (x: number, z: number, color: string) => {
      const g = new THREE.Group();
      const bodyMat = new THREE.MeshStandardMaterial({ color, roughness: 0.45, metalness: 0.55 });
      const drum = new THREE.Mesh(new THREE.CylinderGeometry(0.42, 0.42, 1.18, 16), bodyMat);
      drum.position.y = 0.59;
      g.add(drum);
      for (const ry of [0.35, 0.85]) {
        const rib = new THREE.Mesh(new THREE.TorusGeometry(0.425, 0.025, 6, 18), darkSteelMat);
        rib.rotation.x = Math.PI / 2;
        rib.position.y = ry;
        g.add(rib);
      }
      const cap = new THREE.Mesh(new THREE.CylinderGeometry(0.06, 0.06, 0.05, 8), hazardMat);
      cap.position.set(0.18, 1.19, 0);
      g.add(cap);
      g.position.set(x, 0, z);
      g.traverse((o) => {
        if ((o as THREE.Mesh).isMesh) {
          o.name = 'prop';
          clickables.push(o);
        }
      });
      scene.add(g);
    };
    makeBarrel(3.8, -0.8, '#a6261b');
    makeBarrel(4.7, -0.3, '#b57b1b');

    // Industrial Fuel Tank on cradle (right flank)
    const tankGroup = new THREE.Group();
    const tankBody = new THREE.Mesh(
      new THREE.CylinderGeometry(0.95, 0.95, 3.2, 20),
      new THREE.MeshStandardMaterial({ color: '#7a756c', roughness: 0.5, metalness: 0.6 }),
    );
    tankBody.rotation.z = Math.PI / 2;
    tankBody.position.set(5.4, 1.45, -2.0);
    tankGroup.add(tankBody);
    const tankBand = new THREE.Mesh(new THREE.CylinderGeometry(0.97, 0.97, 0.45, 20), hazardMat);
    tankBand.rotation.z = Math.PI / 2;
    tankBand.position.set(5.4, 1.45, -2.0);
    tankGroup.add(tankBand);
    for (const sx of [4.3, 6.5]) {
      const leg = new THREE.Mesh(new THREE.BoxGeometry(0.28, 1.1, 1.5), darkSteelMat);
      leg.position.set(sx, 0.55, -2.0);
      tankGroup.add(leg);
    }
    tankGroup.traverse((o) => {
      if ((o as THREE.Mesh).isMesh) {
        o.name = 'prop';
        clickables.push(o);
      }
    });
    scene.add(tankGroup);

    // Jersey Barriers
    for (const [bx, bz, ry] of [
      [-6.8, 2.2, 0.28],
      [6.4, 2.6, -0.35],
    ] as const) {
      const barrier = new THREE.Mesh(new THREE.BoxGeometry(2.4, 0.95, 0.62), concreteMat);
      barrier.position.set(bx, 0.475, bz);
      barrier.rotation.y = ry;
      barrier.name = 'ground';
      scene.add(barrier);
      clickables.push(barrier);
    }

    // Dynamic PointLight pool synced to BlastLight outputs so scene walls flash brilliantly!
    const sceneBlastLights: THREE.PointLight[] = [];
    for (let i = 0; i < MAX_LIGHTS; i++) {
      const pl = new THREE.PointLight('#ff9a3c', 0, 28, 1.5);
      scene.add(pl);
      sceneBlastLights.push(pl);
    }

    // Shared Shader Uniforms for Dynamic Blast Lighting + Fog
    const lightPosUniforms = Array.from({ length: MAX_LIGHTS }, () => new THREE.Vector4(0, 0, 0, 0));
    const lightColUniforms = Array.from({ length: MAX_LIGHTS }, () => new THREE.Vector4(1, 0.6, 0.2, 0));
    const ambientVec = new THREE.Vector3(0.18, 0.19, 0.24);
    const sunColVec = new THREE.Vector3(0.55, 0.48, 0.42);

    // Load blast_sheet.png texture
    const sheetReadyUniform = { value: 0 };
    const texLoader = new THREE.TextureLoader();
    const sheetTex = texLoader.load(
      '/fx/blast_sheet.png',
      () => {
        sheetReadyUniform.value = 1;
      },
      undefined,
      () => {
        sheetReadyUniform.value = 0;
      },
    );
    sheetTex.minFilter = THREE.LinearFilter;
    sheetTex.magFilter = THREE.LinearFilter;
    sheetTex.generateMipmaps = false;

    // 1. Batched InstancedMesh for ALL 3D Explosion Sprites (sorted back-to-front in sim)
    const quadGeo = new THREE.PlaneGeometry(2, 2);
    const instGeo = new THREE.InstancedBufferGeometry();
    instGeo.index = quadGeo.index;
    instGeo.attributes.position = quadGeo.attributes.position;
    instGeo.attributes.uv = quadGeo.attributes.uv;

    const aWorldCenter = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES * 3), 3);
    const aSize = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aRot = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aFrame = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aAlpha = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aAdditive = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aRole = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aPreset = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aSeed = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const aTint = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES * 3), 3);
    const aDir = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES * 3), 3);

    for (const attr of [aWorldCenter, aSize, aRot, aFrame, aAlpha, aAdditive, aRole, aPreset, aSeed, aTint, aDir]) {
      attr.setUsage(THREE.DynamicDrawUsage);
    }
    instGeo.setAttribute('aWorldCenter', aWorldCenter);
    instGeo.setAttribute('aSize', aSize);
    instGeo.setAttribute('aRot', aRot);
    instGeo.setAttribute('aFrame', aFrame);
    instGeo.setAttribute('aAlpha', aAlpha);
    instGeo.setAttribute('aAdditive', aAdditive);
    instGeo.setAttribute('aRole', aRole);
    instGeo.setAttribute('aPreset', aPreset);
    instGeo.setAttribute('aSeed', aSeed);
    instGeo.setAttribute('aTint', aTint);
    instGeo.setAttribute('aDir', aDir);
    instGeo.instanceCount = 0;

    const commonUniforms = {
      uCamRight: { value: new THREE.Vector3(1, 0, 0) },
      uCamUp: { value: new THREE.Vector3(0, 1, 0) },
      uCamPos: { value: new THREE.Vector3() },
      uSheetTex: { value: sheetTex },
      uSmokeTex: { value: smokeVol },
      uTrailTex: { value: trailTex },
      uSheetReady: sheetReadyUniform,
      uConcreteTex: { value: concrete.map },
      uAmbient: { value: ambientVec },
      uSunColor: { value: sunColVec },
      uLightPos: { value: lightPosUniforms },
      uLightColor: { value: lightColUniforms },
    };

    const alphaSpriteMat = new THREE.ShaderMaterial({
      vertexShader: SPRITE_VS,
      fragmentShader: SPRITE_FS,
      uniforms: commonUniforms,
      transparent: true,
      depthWrite: false,
      side: THREE.DoubleSide,
      blending: THREE.NormalBlending,
    });
    const alphaSpritesMesh = new THREE.Mesh(instGeo, alphaSpriteMat);
    alphaSpritesMesh.frustumCulled = false;
    alphaSpritesMesh.renderOrder = 10;
    scene.add(alphaSpritesMesh);

    const addInstGeo = instGeo.clone();
    const addWorldCenter = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES * 3), 3);
    const addSize = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addRot = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addFrame = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addAlpha = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addAdditive = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addRole = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addPreset = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addSeed = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES), 1);
    const addTint = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES * 3), 3);
    const addDir = new THREE.InstancedBufferAttribute(new Float32Array(MAX_SPRITES * 3), 3);
    for (const attr of [addWorldCenter, addSize, addRot, addFrame, addAlpha, addAdditive, addRole, addPreset, addSeed, addTint, addDir]) {
      attr.setUsage(THREE.DynamicDrawUsage);
    }
    addInstGeo.setAttribute('aWorldCenter', addWorldCenter);
    addInstGeo.setAttribute('aSize', addSize);
    addInstGeo.setAttribute('aRot', addRot);
    addInstGeo.setAttribute('aFrame', addFrame);
    addInstGeo.setAttribute('aAlpha', addAlpha);
    addInstGeo.setAttribute('aAdditive', addAdditive);
    addInstGeo.setAttribute('aRole', addRole);
    addInstGeo.setAttribute('aPreset', addPreset);
    addInstGeo.setAttribute('aSeed', addSeed);
    addInstGeo.setAttribute('aTint', addTint);
    addInstGeo.setAttribute('aDir', addDir);
    addInstGeo.instanceCount = 0;

    const addSpriteMat = new THREE.ShaderMaterial({
      vertexShader: SPRITE_VS,
      fragmentShader: SPRITE_FS,
      uniforms: commonUniforms,
      transparent: true,
      depthWrite: false,
      side: THREE.DoubleSide,
      blending: THREE.AdditiveBlending,
    });
    const addSpritesMesh = new THREE.Mesh(addInstGeo, addSpriteMat);
    addSpritesMesh.frustumCulled = false;
    addSpritesMesh.renderOrder = 11;
    scene.add(addSpritesMesh);

    // 2. InstancedMesh for Fractured 3D PBR Debris Rubble
    const rubbleBase = createFracturedRubbleGeometry();
    const debGeo = new THREE.InstancedBufferGeometry();
    debGeo.index = rubbleBase.index;
    debGeo.attributes.position = rubbleBase.attributes.position;
    debGeo.attributes.normal = rubbleBase.attributes.normal;
    debGeo.attributes.uv = rubbleBase.attributes.uv;

    const dPos = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS * 3), 3);
    const dHalfExt = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS * 3), 3);
    const dRot = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS * 3), 3);
    const dShade = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS * 3), 3);
    const dAlpha = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS), 1);
    const dHot = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS), 1);
    const dKind = new THREE.InstancedBufferAttribute(new Float32Array(MAX_DEBRIS), 1);
    for (const attr of [dPos, dHalfExt, dRot, dShade, dAlpha, dHot, dKind]) {
      attr.setUsage(THREE.DynamicDrawUsage);
    }
    debGeo.setAttribute('aPos', dPos);
    debGeo.setAttribute('aHalfExt', dHalfExt);
    debGeo.setAttribute('aRot', dRot);
    debGeo.setAttribute('aShade', dShade);
    debGeo.setAttribute('aAlpha', dAlpha);
    debGeo.setAttribute('aHot', dHot);
    debGeo.setAttribute('aKind', dKind);
    debGeo.instanceCount = 0;

    const debMat = new THREE.ShaderMaterial({
      vertexShader: DEBRIS_VS,
      fragmentShader: DEBRIS_FS,
      uniforms: commonUniforms,
      transparent: true,
    });
    const debrisMesh = new THREE.Mesh(debGeo, debMat);
    debrisMesh.frustumCulled = false;
    scene.add(debrisMesh);

    // Raycast click-to-detonate or shoot wall
    const raycaster = new THREE.Raycaster();
    const pointer = new THREE.Vector2();
    let downX = 0;
    let downY = 0;
    const onPointerDown = (e: PointerEvent) => {
      downX = e.clientX;
      downY = e.clientY;
    };
    const onPointerUp = (e: PointerEvent) => {
      if (Math.hypot(e.clientX - downX, e.clientY - downY) > 6) return;
      void blastAudioWeb.unlockAndPreload();
      const rect = renderer.domElement.getBoundingClientRect();
      pointer.x = ((e.clientX - rect.left) / rect.width) * 2 - 1;
      pointer.y = -((e.clientY - rect.top) / rect.height) * 2 + 1;
      raycaster.setFromCamera(pointer, camera);
      const hits = raycaster.intersectObjects(clickables, false);
      if (hits.length === 0) return;

      const hit = hits[0];
      const worldN: [number, number, number] = hit.face
        ? (() => {
            const n = hit.face.normal.clone().transformDirection(hit.object.matrixWorld);
            return [n.x, n.y, n.z];
          })()
        : [0, 1, 0];
      const p: [number, number, number] = [hit.point.x, Math.max(0.08, hit.point.y), hit.point.z];
      const cur = propsRef.current;

      if (cur.interactionMode === 'shoot' && hit.object.name === 'destructible_wall') {
        const res = applyWallWeaponHit(simRef.current, p, worldN, cur.weapon, 0, cur.explosiveWall);
        blastAudioWeb.playImpactSpark(res.stage);
      } else {
        spawnBlastFx(simRef.current, p, cur.radius, cur.preset, 1.05, worldN, 0);
      }
    };

    renderer.domElement.addEventListener('pointerdown', onPointerDown);
    renderer.domElement.addEventListener('pointerup', onPointerUp);

    const onResize = () => {
      const w = container.clientWidth || 960;
      const h = container.clientHeight || 540;
      camera.aspect = w / h;
      camera.updateProjectionMatrix();
      renderer.setSize(w, h);
    };
    window.addEventListener('resize', onResize);

    // Scratch vectors
    const camRight = new THREE.Vector3();
    const camUp = new THREE.Vector3();
    const camFwd = new THREE.Vector3();
    let shakePower = 0;
    let lastTime = performance.now();
    let uiSyncAccum = 0;
    let frameCount = 0;
    let fpsClock = 0;
    let currentFps = 60;
    let rafId = 0;
    let timeoutId = 0;
    let disposed = false;
    let lastCamKey = '';
    let lastLighting = '';
    let lastWallState = false;
    let lastSimSig = '';

    const scheduleNext = (delayMs: number) => {
      if (disposed) return;
      if (delayMs <= 0) {
        rafId = window.requestAnimationFrame(loop);
      } else {
        timeoutId = window.setTimeout(() => {
          if (!disposed) rafId = window.requestAnimationFrame(loop);
        }, delayMs);
      }
    };

    const loop = (now: number) => {
      if (disposed) return;
      const drawStart = performance.now();
      const rawDt = Math.min(0.05, Math.max(0.001, (now - lastTime) / 1000));
      lastTime = now;

      frameCount++;
      fpsClock += rawDt;
      if (fpsClock >= 0.4) {
        currentFps = Math.round(frameCount / fpsClock);
        frameCount = 0;
        fpsClock = 0;
      }

      const cur = propsRef.current;

      // Step physics
      const sim = simRef.current;
      let didStep = false;
      if (!cur.paused) {
        tickBlastFx(sim, rawDt * cur.timeScale);
        didStep = true;
      } else if (stepQueueRef.current > 0) {
        stepQueueRef.current -= 1;
        tickBlastFx(sim, (1 / 30) * cur.timeScale);
        didStep = true;
      }

      controls.update();
      const camKey = `${camera.position.x.toFixed(3)},${camera.position.y.toFixed(3)},${camera.position.z.toFixed(3)}`;
      const simSig = `${sim.sprites.length}:${sim.debris.length}:${sim.wall.hp}:${sim.wall.destroyed ? 1 : 0}`;
      const needRender =
        didStep ||
        camKey !== lastCamKey ||
        cur.lighting !== lastLighting ||
        sim.wall.destroyed !== lastWallState ||
        simSig !== lastSimSig ||
        lastCamKey === '';

      if (!needRender) {
        scheduleNext(isSoftwareGl ? 180 : 60);
        return;
      }
      const sigChanged = simSig !== lastSimSig;
      lastCamKey = camKey;
      lastLighting = cur.lighting;
      lastWallState = sim.wall.destroyed;
      lastSimSig = simSig;

      // Apply environment lighting mode
      if (cur.lighting === 'night') {
        (scene.background as THREE.Color).set('#07070a');
        (scene.fog as THREE.FogExp2).color.set('#0a0a0f');
        hemi.intensity = 0.28;
        sun.intensity = 0.42;
        sun.color.set('#8caad8');
        lamp1.intensity = 6.5;
        lamp2.intensity = 5.0;
        ambientVec.set(0.11, 0.13, 0.18);
        sunColVec.set(0.35, 0.42, 0.56);
      } else if (cur.lighting === 'dusk') {
        (scene.background as THREE.Color).set('#1b1410');
        (scene.fog as THREE.FogExp2).color.set('#221812');
        hemi.intensity = 0.72;
        sun.intensity = 1.45;
        sun.color.set('#ffaa66');
        lamp1.intensity = 11;
        lamp2.intensity = 7;
        ambientVec.set(0.28, 0.21, 0.17);
        sunColVec.set(0.85, 0.54, 0.34);
      } else {
        (scene.background as THREE.Color).set('#343d48');
        (scene.fog as THREE.FogExp2).color.set('#3d4652');
        hemi.intensity = 1.1;
        sun.intensity = 2.05;
        sun.color.set('#fff3df');
        lamp1.intensity = 4;
        lamp2.intensity = 3;
        ambientVec.set(0.45, 0.48, 0.53);
        sunColVec.set(1.0, 0.94, 0.85);
      }

      // Drain pending audio/shake events
      while (sim.pendingEvents.length > 0) {
        const ev = sim.pendingEvents.shift()!;
        if (ev.type === 'blast' || ev.type === 'secondary' || ev.type === 'breach') {
          blastAudioWeb.playBlast(ev.pos, [camera.position.x, camera.position.y, camera.position.z], ev.preset, ev.intensity);
          shakePower = Math.min(0.42, shakePower + (ev.type === 'blast' ? 0.24 : 0.14) * ev.intensity);
        }
      }

      // Toggle intact vs breached facade geometry cleanly
      intactBayGroup.visible = !sim.wall.destroyed;
      breachedGroup.visible = sim.wall.destroyed;

      // Compute subtle camera shake impulse (applied around single render pass below)
      let shakeX = 0;
      let shakeY = 0;
      if (shakePower > 0.002) {
        shakeX = (Math.random() - 0.5) * shakePower;
        shakeY = (Math.random() - 0.5) * shakePower;
        shakePower *= Math.exp(-9.0 * rawDt);
      } else {
        shakePower = 0;
      }

      camera.updateMatrixWorld();
      camRight.setFromMatrixColumn(camera.matrixWorld, 0).normalize();
      camUp.setFromMatrixColumn(camera.matrixWorld, 1).normalize();
      camera.getWorldDirection(camFwd);

      commonUniforms.uCamRight.value.copy(camRight);
      commonUniforms.uCamUp.value.copy(camUp);
      commonUniforms.uCamPos.value.copy(camera.position);

      const batch = buildBlastRenderData(
        sim,
        [camera.position.x, camera.position.y, camera.position.z],
        [camFwd.x, camFwd.y, camFwd.z],
      );

      // Update dynamic explosion flash lights + surrounding warehouse bounce lighting
      let flashBounce = 0;
      for (let i = 0; i < MAX_LIGHTS; i++) {
        const lt = batch.lights[i];
        const pl = sceneBlastLights[i];
        if (lt) {
          lightPosUniforms[i].set(lt.pos[0], lt.pos[1], lt.pos[2], lt.radius);
          lightColUniforms[i].set(lt.color[0], lt.color[1], lt.color[2], lt.intensity);
          pl.position.set(lt.pos[0], lt.pos[1], lt.pos[2]);
          const maxC = Math.max(lt.color[0], lt.color[1], lt.color[2], 0.01);
          pl.color.setRGB(
            lt.color[0] / maxC,
            (lt.color[1] / maxC) * 0.80,
            (lt.color[2] / maxC) * 0.44,
          );
          pl.intensity = lt.intensity * 48.0;
          pl.distance = lt.radius * 2.1;
          pl.decay = 1.18;
          flashBounce = Math.max(flashBounce, Math.min(0.68, lt.intensity * 0.15));
        } else {
          lightPosUniforms[i].set(0, 0, 0, 0);
          lightColUniforms[i].set(0, 0, 0, 0);
          pl.intensity = 0;
        }
      }
      if (flashBounce > 0.01) {
        hemi.intensity += flashBounce * 0.65;
        ambientVec.x = Math.min(0.95, ambientVec.x + flashBounce * 0.18);
        ambientVec.y = Math.min(0.95, ambientVec.y + flashBounce * 0.12);
        ambientVec.z = Math.min(0.95, ambientVec.z + flashBounce * 0.06);
      }

      // Split sorted sprites into normal-blended & additive-blended instanced batches.
      // Priority-bucketed selection guarantees ALL overlapping explosions keep their main fireballs (role 0),
      // optical flashes (2), and shockwave rings (3) ahead of excess smoke/trails/sparks when capped.
      const spriteBudget = isSoftwareGl ? 420 : MAX_SPRITES;
      const orderedSprites = selectSpritesWithinBudget(batch.sprites, spriteBudget);
      let nAlpha = 0;
      let nAdd = 0;
      for (const s of orderedSprites) {
        if (nAlpha + nAdd >= spriteBudget) break;
        if (s.additive > 0.5) {
          if (nAdd >= MAX_SPRITES) continue;
          addWorldCenter.setXYZ(nAdd, s.pos[0], s.pos[1], s.pos[2]);
          addSize.setX(nAdd, s.size);
          addRot.setX(nAdd, s.rot);
          addFrame.setX(nAdd, s.frame);
          addAlpha.setX(nAdd, s.alpha);
          addAdditive.setX(nAdd, s.additive);
          addRole.setX(nAdd, s.role);
          addPreset.setX(nAdd, s.preset);
          addSeed.setX(nAdd, s.seed);
          addTint.setXYZ(nAdd, s.tint[0], s.tint[1], s.tint[2]);
          addDir.setXYZ(nAdd, s.dir[0], s.dir[1], s.dir[2]);
          nAdd++;
        } else {
          if (nAlpha >= MAX_SPRITES) continue;
          aWorldCenter.setXYZ(nAlpha, s.pos[0], s.pos[1], s.pos[2]);
          aSize.setX(nAlpha, s.size);
          aRot.setX(nAlpha, s.rot);
          aFrame.setX(nAlpha, s.frame);
          aAlpha.setX(nAlpha, s.alpha);
          aAdditive.setX(nAlpha, s.additive);
          aRole.setX(nAlpha, s.role);
          aPreset.setX(nAlpha, s.preset);
          aSeed.setX(nAlpha, s.seed);
          aTint.setXYZ(nAlpha, s.tint[0], s.tint[1], s.tint[2]);
          aDir.setXYZ(nAlpha, s.dir[0], s.dir[1], s.dir[2]);
          nAlpha++;
        }
      }
      for (const attr of [aWorldCenter, aSize, aRot, aFrame, aAlpha, aAdditive, aRole, aPreset, aSeed, aTint, aDir]) {
        attr.needsUpdate = true;
      }
      instGeo.instanceCount = nAlpha;

      for (const attr of [addWorldCenter, addSize, addRot, addFrame, addAlpha, addAdditive, addRole, addPreset, addSeed, addTint, addDir]) {
        attr.needsUpdate = true;
      }
      addInstGeo.instanceCount = nAdd;

      // Upload fractured PBR debris instances
      const nDeb = Math.min(batch.debris.length, MAX_DEBRIS);
      for (let i = 0; i < nDeb; i++) {
        const d = batch.debris[i];
        dPos.setXYZ(i, d.pos[0], d.pos[1], d.pos[2]);
        dHalfExt.setXYZ(i, d.halfExt[0], d.halfExt[1], d.halfExt[2]);
        dRot.setXYZ(i, d.rot[0], d.rot[1], d.rot[2]);
        dShade.setXYZ(i, d.shade[0], d.shade[1], d.shade[2]);
        dAlpha.setX(i, d.alpha);
        dHot.setX(i, d.hot);
        dKind.setX(i, d.kind);
      }
      for (const attr of [dPos, dHalfExt, dRot, dShade, dAlpha, dHot, dKind]) {
        attr.needsUpdate = true;
      }
      debGeo.instanceCount = nDeb;

      if (shakeX !== 0 || shakeY !== 0) {
        camera.position.x += shakeX;
        camera.position.y += shakeY;
        renderer.render(scene, camera);
        camera.position.x -= shakeX;
        camera.position.y -= shakeY;
      } else {
        renderer.render(scene, camera);
      }

      uiSyncAccum += rawDt;
      if (uiSyncAccum >= 0.28 || didStep || sigChanged) {
        if (uiSyncAccum >= 0.28) uiSyncAccum = 0;
        if (uiSyncAccum === 0 || cur.paused || sigChanged) {
          cur.onCameraSync?.([camera.position.x, camera.position.y, camera.position.z]);
          cur.onSimUpdate({
            sprites: batch.sprites.length,
            debris: batch.debris.length,
            lights: batch.lights.length,
            wallHpPct: Math.round((sim.wall.hp / sim.wall.maxHp) * 100),
            wallStage: sim.wall.stage,
            wallDestroyed: sim.wall.destroyed,
            fps: currentFps,
            clipLabel: blastAudioWeb.lastPlayed
              ? `${blastAudioWeb.lastPlayed.clipLabel} (${blastAudioWeb.lastPlayed.pitch}x)`
              : 'READY',
          });
        }
      }

      const drawMs = performance.now() - drawStart;
      // Generous software-GL pacing keeps headless compositor free for Playwright screenshots & clicks
      const delay = isSoftwareGl || drawMs > 24 ? Math.max(135, Math.min(250, drawMs * 1.45)) : 0;
      scheduleNext(delay);
    };

    rafId = window.requestAnimationFrame(loop);

    return () => {
      disposed = true;
      window.cancelAnimationFrame(rafId);
      window.clearTimeout(timeoutId);
      window.removeEventListener('resize', onResize);
      renderer.domElement.removeEventListener('pointerdown', onPointerDown);
      renderer.domElement.removeEventListener('pointerup', onPointerUp);
      controls.dispose();
      pmrem.dispose();
      envTex.dispose();
      concrete.map.dispose();
      concrete.bump.dispose();
      asphalt.dispose();
      hazard.dispose();
      smokeVol.dispose();
      trailTex.dispose();
      sheetTex.dispose();
      renderer.dispose();
      if (renderer.domElement.parentNode === container) {
        container.removeChild(renderer.domElement);
      }
    };
  }, [simRef]);

  return (
    <div
      ref={containerRef}
      className="h-full w-full cursor-crosshair select-none"
      aria-label="3D Black Explosion Preview Viewport"
    />
  );
}
