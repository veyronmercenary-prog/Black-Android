// Exact data models & defaults ported from src/common/options.h, src/game/effects.h,
// src/game/weapons.cpp, native/gyro.cpp, native/touch.cpp, and src/common/menu.cpp.

export type LanguageCode = 'int' | 'fra' | 'deu' | 'ita' | 'esp' | 'ind';

export const LANGUAGES: LanguageCode[] = ['int', 'fra', 'deu', 'ita', 'esp', 'ind'];

export const LANGUAGE_NAMES: Record<LanguageCode, string> = {
  int: 'ENGLISH',
  fra: 'FRENCH',
  deu: 'GERMAN',
  ita: 'ITALIAN',
  esp: 'SPANISH',
  ind: 'INDONESIAN',
};

export interface GameOptions {
  // General
  skip_intros: boolean;
  audio_output: number; // 0 auto, 1 mono, 2 stereo, 3 surround
  language: LanguageCode;

  // Display & Graphics
  render_percent: number; // 20..200 step 5 (default 67 on phone)
  fov: number; // 45..140 (default 70)
  viewmodel_fov: number; // 45..140 (default 70)
  fmv_scale: number; // 0 FILL, 1 4:3
  screen_filter: number; // 0..8
  vsync: boolean; // default false on phone
  fps_cap: number; // 0 unlimited, 1 refresh rate, else explicit fps
  fps_counter: boolean;
  dynamic_resolution: boolean;
  dynamic_target_fps: number; // 30, 45, 60, 90, 120
  dynamic_min_percent: number; // 20..max
  dynamic_max_percent: number; // min..200
  dynamic_hold: number; // 1..30 s
  aniso: number; // 0, 2, 4, 8, 16
  draw_distance: number; // 1, 2, 4, 8
  reload_blur: boolean;
  bloom: boolean;
  fog: boolean;
  anti_aliasing: number; // 0 OFF, 1 FXAA, 2 SSAA 2X
  hdr: boolean;

  // Touch & Controller
  touch_sensitivity: number; // 0.1..5.0
  left_deadzone: number; // 0..50
  right_deadzone: number; // 0..50
  left_sensitivity: number; // 0.1..3.0
  right_sensitivity: number; // 0.1..3.0

  // Mouse & Keyboard
  mouse_sensitivity: number; // 0.1..5.0
  invert_mouse: boolean;
  hold_aim: boolean;
  walk_speed: number; // 10..100
  keys: Record<string, string>;

  // Cheats
  infinite_ammo: boolean;
  infinite_grenades: boolean;
  grenade_no_cooldown: boolean;
  grenade_count: number; // 1..10
  rapid_fire: number; // 1 (off)..20
  explosive_auto: boolean;
  explosive_rpm: number; // 60..1800 step 60 (default 600 ~ Uzi)
  explosive_bullets: boolean;
  explosive_type: number; // 0..6
  explosive_radius: number; // 2..12 m
  blast_sound_rand: number; // 0..100% step 10 (default 80)
  airstrike: boolean;
  bomber: boolean;
  icbm: boolean;
  icbm_radius: number; // 10..80 m
  icbm_count: number; // 10..60
  icbm_type: number; // 0..6
  realistic_physics: number; // 0 off, 1 realistic, 2 cinematic
  realistic_destruction: boolean;
  explosive_construction: boolean;
  spawner_item: number; // 0..6
  spawner_mode: number; // 0 auto, 1 prop only, 2 blast only
  no_recoil: boolean;
  god_mode: boolean;
  infinite_medkits: boolean;
  one_hit_kill: boolean;
  speed_boost: number; // 100..400 step 25
  aim_assist: number; // 0 off, 1 low, 2 medium, 3 high
  aimbot: boolean;
  aimbot_headshot: boolean;
  esp: boolean;
  esp_box: boolean;
  esp_size: number; // 0 small, 1 medium, 2 big
  enemy_bars: number; // 0 off, 1 on hit, 2 always
  game_speed: number; // 25..200 step 25
  unlock_levels: boolean;
  unlock_black_ops: boolean;

  // Visual effects bitmask (1 = pruned/off)
  effects_off: number;
}

export interface AndroidSettings {
  gyro: number; // 0 OFF, 1 ALWAYS, 2 WHILE FIRING
  gyro_sensitivity: number; // 0.1..5.0
  gyro_invert_x: boolean;
  gyro_invert_y: boolean;
  startup_update_check: boolean;
  skipped_tag: string | null;
}

export type TouchPresetId = 'default' | 'three' | 'four' | 'custom';
export type TouchSkinId = 'classic' | 'xbox' | 'clean';
export type StickModeId = 'floating' | 'fixed';

export interface ControlPlace {
  x: number; // 0..1 screen width share
  y: number; // 0..1 screen height share
  r: number; // radius in screen heights
  hidden?: boolean;
}

export interface TouchControlMeta {
  id: string;
  label: string;
  when: 'play' | 'menus' | 'game' | 'always';
  keep?: boolean;
  skinPart?: string;
}

export interface LayoutSettings {
  preset: TouchPresetId;
  opacity: number; // 0.2..1.0
  scale: number; // 0.5..1.5
  skin: TouchSkinId;
  stick: StickModeId;
  controls: Record<string, ControlPlace>;
}

export interface WeaponDef {
  code: string;
  label: string;
  type: number;
  suppressorSupported: boolean;
  clipSize: number;
}

export interface WeaponState {
  inLevel: boolean;
  levelName: string;
  slot0: number | null;
  slot1: number | null;
  activeSlot: 0 | 1;
  suppressedByWeapon: Record<number, boolean>;
  ammoReserve: number;
  maxAmmo: number;
  medkits: number;
  maxMedkits: number;
  status: string;
}

export interface UpdateRelease {
  tag: string;
  name: string;
  page: string;
  apk: string | null;
  changes: string;
}

export const ANISO_VALUES = [0, 2, 4, 8, 16] as const;
export const ANISO_NAMES = ['GAME DEFAULT', '2x', '4x', '8x', '16x'] as const;

export const DISTANCE_VALUES = [1, 2, 4, 8] as const;
export const DISTANCE_NAMES = ['GAME DEFAULT', '2x', '4x', '8x'] as const;

export const AA_VALUES = [0, 1, 2] as const;
export const AA_NAMES = ['OFF', 'FXAA', 'SSAA 2X'] as const;

export const FMV_VALUES = [0, 1] as const;
export const FMV_NAMES = ['FILL', '4:3'] as const;

export const FILTER_VALUES = [0, 1, 2, 3, 4, 5, 6, 7, 8] as const;
export const FILTER_NAMES = [
  'OFF',
  'CRT LIGHT',
  'CRT STRONG',
  'SHARPEN',
  'VIBRANT',
  'NOIR',
  'SEPIA',
  'NIGHT VISION',
  'VHS',
] as const;

export const AUDIO_VALUES = [0, 1, 2, 3] as const;
export const AUDIO_NAMES = ['AUTOMATIC', 'MONO', '2.0 STEREO', '5.1 SURROUND'] as const;

export const FPS_CAPS = [30, 60, 75, 90, 120, 144, 165, 240, 360, 1, 0] as const;
export const DYNAMIC_TARGETS = [30, 45, 60, 90, 120] as const;

export const ESP_SIZES = ['SMALL', 'MEDIUM', 'BIG'] as const;
export const ENEMY_BAR_MODES = ['OFF', 'ON HIT', 'ALWAYS'] as const;
export const AIM_ASSIST_LEVELS = ['OFF', 'LOW', 'MEDIUM', 'HIGH'] as const;
export const EXPLOSIVE_TYPES = [
  'NORMAL',
  'RPG',
  'FUEL',
  'FUEL TANK',
  'TRUCK (TIVLIZ)',
  'OIL BARREL',
  'CAR',
] as const;
export const PHYSICS_MODES = ['OFF', 'REALISTIC', 'CINEMATIC'] as const;
export const GYRO_MODES = ['OFF', 'ALWAYS', 'WHILE FIRING'] as const;

// 20 Visual effects from src/game/effects.h
export const EFFECT_LABELS = [
  'LAMP GLOW AND BLOOM',
  'EXPLOSION FIRE',
  'SMOKE PARTICLES',
  'ROCKET AND DEBRIS TRAILS',
  'EXPLOSION FLARES',
  'WALL IMPACT DUST',
  'BULLET TRACERS',
  'MUZZLE FLASH',
  'BULLET HOLES',
  'GLASS DEBRIS',
  'SHELL CASINGS',
  'WEATHER EFFECTS',
  'GRASS AND BUSHES',
  'DISTANCE FOG',
  'SCREEN BLUR AND DISTORTION',
  'DROP SHADOWS',
  'SPECULAR LIGHTING',
  'TRILINEAR TEXTURE FILTER',
  'FULL DETAIL LOD',
  'FULL PHYSICS',
] as const;

export const ALL_EFFECTS_MASK = (1 << EFFECT_LABELS.length) - 1;

const bits = (indices: number[]) => indices.reduce((acc, idx) => acc | (1 << idx), 0);

// Medium: kLampGlow(0), kScreenBlur(14), kWeatherFx(11), kExplosionFlares(4), kDropShadows(15), kShellCasings(10), kFastPhysicsSleep(19)
export const EFFECTS_MEDIUM_OFF = bits([0, 4, 10, 11, 14, 15, 19]);
// Low adds: kSmokeParticles(2), kRibbonTrails(3), kWallImpactDust(5), kBulletHoles(8), kGlassDebris(9), kGroundCover(12), kSpecularLighting(16), kLightTextureFilter(17)
export const EFFECTS_LOW_OFF =
  EFFECTS_MEDIUM_OFF | bits([2, 3, 5, 8, 9, 12, 16, 17]);

export type EffectQuality = 'LOWEST' | 'LOW' | 'MEDIUM' | 'HIGH' | 'CUSTOM';

export const EFFECT_QUALITIES: EffectQuality[] = ['LOWEST', 'LOW', 'MEDIUM', 'HIGH'];

export function getEffectQuality(effectsOff: number): EffectQuality {
  const masked = effectsOff & ALL_EFFECTS_MASK;
  if (masked === ALL_EFFECTS_MASK) return 'LOWEST';
  if (masked === EFFECTS_LOW_OFF) return 'LOW';
  if (masked === EFFECTS_MEDIUM_OFF) return 'MEDIUM';
  if (masked === 0) return 'HIGH';
  return 'CUSTOM';
}

export function getEffectsOffForQuality(q: EffectQuality): number {
  switch (q) {
    case 'LOWEST':
      return ALL_EFFECTS_MASK;
    case 'LOW':
      return EFFECTS_LOW_OFF;
    case 'MEDIUM':
      return EFFECTS_MEDIUM_OFF;
    case 'HIGH':
    default:
      return 0;
  }
}

export const KEY_ACTIONS: Array<{ id: string; label: string; defaultKey: string }> = [
  { id: 'move_forward', label: 'MOVE FORWARD', defaultKey: 'W' },
  { id: 'move_back', label: 'MOVE BACK', defaultKey: 'S' },
  { id: 'strafe_left', label: 'STRAFE LEFT', defaultKey: 'A' },
  { id: 'strafe_right', label: 'STRAFE RIGHT', defaultKey: 'D' },
  { id: 'walk', label: 'WALK', defaultKey: 'Alt' },
  { id: 'crouch', label: 'CROUCH', defaultKey: 'C' },
  { id: 'fire', label: 'FIRE', defaultKey: 'LMB' },
  { id: 'aim', label: 'AIM', defaultKey: 'RMB' },
  { id: 'melee', label: 'MELEE', defaultKey: 'V' },
  { id: 'reload', label: 'RELOAD', defaultKey: 'R' },
  { id: 'interact', label: 'INTERACT', defaultKey: 'F' },
  { id: 'grenade', label: 'THROW GRENADE', defaultKey: 'G' },
  { id: 'weapon_up', label: 'CHANGE WEAPON UP', defaultKey: 'E,Wheel Up' },
  { id: 'weapon_down', label: 'CHANGE WEAPON DOWN', defaultKey: 'Q,Wheel Down' },
  { id: 'suppressor', label: 'TOGGLE SUPPRESSOR', defaultKey: 'T' },
  { id: 'firing_mode', label: 'FIRING MODE / SCOPE ZOOM', defaultKey: 'X' },
  { id: 'health_pack', label: 'HEALTH PACK', defaultKey: 'H' },
  { id: 'next_track', label: 'NEXT MUSIC TRACK', defaultKey: 'N' },
  { id: 'back', label: 'OBJECTIVES', defaultKey: 'Tab' },
  { id: 'pause', label: 'PAUSE MENU', defaultKey: 'Escape' },
  { id: 'hide_hud', label: 'TOGGLE HUD', defaultKey: '' },
  { id: 'settings_panel', label: 'SETTINGS PANEL', defaultKey: 'F10' },
  { id: 'look_up', label: 'LOOK UP', defaultKey: 'Up' },
  { id: 'look_down', label: 'LOOK DOWN', defaultKey: 'Down' },
  { id: 'look_left', label: 'LOOK LEFT', defaultKey: 'Left' },
  { id: 'look_right', label: 'LOOK RIGHT', defaultKey: 'Right' },
];

export const CREDITS: Array<{ heading?: string; label: string; value?: string; url?: string }> = [
  { heading: 'CONTRIBUTORS', label: 'CONTRIBUTORS' },
  { label: 'Rangga Casper', value: 'ANDROID PORT', url: 'https://github.com/RanggaCasper' },
  { label: 'DATFOOLDIVE', value: 'FEATURES AND FIXES', url: 'https://github.com/datfooldive' },
  { label: 'BAGASROMADON', value: 'BUTTON SKIN', url: 'https://github.com/bagasromadon' },
  { label: 'Zukiru', value: 'HDR SHADER' },
  { label: 'UNKNUW', value: 'SUPPRESSOR + MEDKITS', url: 'https://github.com/UnknuwProjects' },
  { heading: 'BUILT WITH', label: 'BUILT WITH' },
  { label: 'XboxXBERecomp', value: 'TGP482' },
  { label: 'SDL3, GLSLANG, TOML++', value: 'LIBRARIES' },
  { label: 'DEAR IMGUI', value: 'LIBRARY' },
  { label: 'XEMU, CXBX-RELOADED', value: 'REFERENCES' },
  { heading: 'LINKS', label: 'LINKS' },
  { label: 'GITHUB', value: 'OPEN', url: 'https://github.com/RanggaCasper' },
  { label: 'SUPPORT', value: 'OPEN', url: 'https://sociabuzz.com/racas/tribe' },
];

// Weapons table from src/game/weapons.cpp
export const WEAPON_LIST: WeaponDef[] = [
  { code: 'AK1', label: 'AK-47', type: 5, suppressorSupported: true, clipSize: 30 },
  { code: 'ASR', label: 'G36C', type: 8, suppressorSupported: true, clipSize: 30 },
  { code: 'GK1', label: 'Glock', type: 14, suppressorSupported: true, clipSize: 18 },
  { code: 'GRL', label: 'Grenade launcher', type: 15, suppressorSupported: false, clipSize: 1 },
  { code: 'HVY', label: 'M249', type: 12, suppressorSupported: false, clipSize: 100 },
  { code: 'SM3', label: 'MAC-10', type: 3, suppressorSupported: true, clipSize: 32 },
  { code: 'M16', label: 'M16', type: 9, suppressorSupported: true, clipSize: 30 },
  { code: 'BNS', label: 'M16A2 + M203', type: 16, suppressorSupported: true, clipSize: 30 },
  { code: 'MGN', label: 'Magnum', type: 1, suppressorSupported: false, clipSize: 6 },
  { code: 'MP1', label: 'MP5', type: 4, suppressorSupported: true, clipSize: 30 },
  { code: 'P90', label: 'P90', type: 6, suppressorSupported: true, clipSize: 50 },
  { code: 'PST', label: 'Pistol', type: 0, suppressorSupported: true, clipSize: 12 },
  { code: 'RM1', label: 'Remington 870', type: 11, suppressorSupported: false, clipSize: 8 },
  { code: 'RPG', label: 'RPG', type: 13, suppressorSupported: false, clipSize: 1 },
  { code: 'SHG', label: 'SPAS 12', type: 10, suppressorSupported: false, clipSize: 8 },
  { code: 'SMG', label: 'Uzi', type: 2, suppressorSupported: true, clipSize: 32 },
  { code: 'SNR', label: 'Walther 2000', type: 7, suppressorSupported: false, clipSize: 6 },
].sort((a, b) => a.label.localeCompare(b.label));

export const LEVELS = [
  'Level 01 · Veblensk Street',
  'Level 02 · Treneska Border Crossing',
  'Level 03 · Naszran Town',
  'Level 04 · Naszran Foundry',
  'Level 05 · Tivliz Asylum',
  'Level 06 · Vratska Dockyard',
  'Level 07 · Graznei Bridge',
  'Level 08 · Spetriniv Gulag',
];

// Touch controls metadata & presets from native/touch.cpp
export const TOUCH_CONTROLS_META: TouchControlMeta[] = [
  { id: 'fire', label: 'Fire', when: 'play', skinPart: 'fire' },
  { id: 'fire_left', label: 'Fire (left)', when: 'play', skinPart: 'fire' },
  { id: 'aim', label: 'Aim', when: 'play', skinPart: 'aim' },
  { id: 'mode', label: 'Firing mode', when: 'play', skinPart: 'mode' },
  { id: 'melee', label: 'Melee', when: 'play', skinPart: 'melee' },
  { id: 'use', label: 'Use', when: 'play', skinPart: 'use' },
  { id: 'grenade', label: 'Grenade', when: 'play', skinPart: 'grenade' },
  { id: 'reload', label: 'Reload', when: 'play', skinPart: 'reload' },
  { id: 'crouch', label: 'Crouch', when: 'play', skinPart: 'crouch' },
  { id: 'weapon', label: 'Weapon', when: 'play', skinPart: 'weapon' },
  { id: 'health', label: 'Health pack', when: 'play', skinPart: 'health' },
  { id: 'map', label: 'Objectives', when: 'play', skinPart: 'objectives' },
  { id: 'pause', label: 'Pause', when: 'game', skinPart: 'pause' },
  { id: 'gyro', label: 'Gyroscope', when: 'play', skinPart: 'gyro' },
  { id: 'back', label: 'Back', when: 'menus', keep: true, skinPart: 'back' },
  { id: 'suppressor', label: 'Suppressor', when: 'play', skinPart: 'suppressor' },
  { id: 'dpad_up', label: 'Up', when: 'menus' },
  { id: 'dpad_down', label: 'Down', when: 'menus' },
  { id: 'dpad_left', label: 'Left', when: 'menus' },
  { id: 'dpad_right', label: 'Right', when: 'menus' },
  { id: 'panel', label: 'Panel', when: 'always', keep: true },
  { id: 'enter', label: 'Enter', when: 'menus' },
  { id: 'zoom', label: 'Scope zoom', when: 'play' },
  { id: 'stick', label: 'Analog stick', when: 'play', keep: true, skinPart: 'stick' },
];

export const TOUCH_PRESETS: Record<Exclude<TouchPresetId, 'custom'>, Record<string, ControlPlace>> = {
  default: {
    fire: { x: 0.924, y: 0.66, r: 0.095 },
    fire_left: { x: 0.059, y: 0.4, r: 0.065 },
    aim: { x: 0.969, y: 0.4, r: 0.065 },
    mode: { x: 0.91, y: 0.4, r: 0.045 },
    melee: { x: 0.843, y: 0.56, r: 0.05 },
    use: { x: 0.789, y: 0.4, r: 0.055 },
    grenade: { x: 0.784, y: 0.7, r: 0.05 },
    reload: { x: 0.838, y: 0.84, r: 0.055 },
    crouch: { x: 0.964, y: 0.88, r: 0.05 },
    weapon: { x: 0.5, y: 0.9, r: 0.05 },
    health: { x: 0.559, y: 0.9, r: 0.045 },
    map: { x: 0.473, y: 0.07, r: 0.04 },
    pause: { x: 0.527, y: 0.07, r: 0.04 },
    gyro: { x: 0.419, y: 0.07, r: 0.04 },
    back: { x: 0.036, y: 0.08, r: 0.045 },
    suppressor: { x: 0.7, y: 0.56, r: 0.042 },
    dpad_up: { x: 0.11, y: 0.6, r: 0.048 },
    dpad_down: { x: 0.11, y: 0.8, r: 0.048 },
    dpad_left: { x: 0.064, y: 0.7, r: 0.048 },
    dpad_right: { x: 0.156, y: 0.7, r: 0.048 },
    panel: { x: 0.581, y: 0.07, r: 0.04 },
    enter: { x: 0.92, y: 0.78, r: 0.07 },
    zoom: { x: 0.715, y: 0.4, r: 0.05 },
    stick: { x: 0.108, y: 0.7, r: 0.12 },
  },
  three: {
    fire: { x: 0.9, y: 0.68, r: 0.08 },
    fire_left: { x: 0.07, y: 0.32, r: 0.085 },
    aim: { x: 0.955, y: 0.42, r: 0.06 },
    mode: { x: 0.875, y: 0.42, r: 0.042 },
    melee: { x: 0.8, y: 0.6, r: 0.045 },
    use: { x: 0.765, y: 0.4, r: 0.05 },
    grenade: { x: 0.745, y: 0.76, r: 0.045 },
    reload: { x: 0.84, y: 0.87, r: 0.05 },
    crouch: { x: 0.955, y: 0.88, r: 0.05 },
    weapon: { x: 0.5, y: 0.9, r: 0.05 },
    health: { x: 0.559, y: 0.9, r: 0.045 },
    map: { x: 0.473, y: 0.07, r: 0.04 },
    pause: { x: 0.527, y: 0.07, r: 0.04 },
    gyro: { x: 0.419, y: 0.07, r: 0.04 },
    back: { x: 0.036, y: 0.08, r: 0.045 },
    suppressor: { x: 0.69, y: 0.56, r: 0.042 },
    dpad_up: { x: 0.11, y: 0.6, r: 0.048 },
    dpad_down: { x: 0.11, y: 0.8, r: 0.048 },
    dpad_left: { x: 0.064, y: 0.7, r: 0.048 },
    dpad_right: { x: 0.156, y: 0.7, r: 0.048 },
    panel: { x: 0.581, y: 0.07, r: 0.04 },
    enter: { x: 0.92, y: 0.78, r: 0.07 },
    zoom: { x: 0.69, y: 0.4, r: 0.045 },
    stick: { x: 0.13, y: 0.72, r: 0.12 },
  },
  four: {
    fire: { x: 0.9, y: 0.7, r: 0.075 },
    fire_left: { x: 0.07, y: 0.32, r: 0.085 },
    aim: { x: 0.93, y: 0.3, r: 0.07 },
    mode: { x: 0.97, y: 0.55, r: 0.04 },
    melee: { x: 0.78, y: 0.55, r: 0.045 },
    use: { x: 0.73, y: 0.38, r: 0.05 },
    grenade: { x: 0.72, y: 0.75, r: 0.045 },
    reload: { x: 0.8, y: 0.87, r: 0.05 },
    crouch: { x: 0.83, y: 0.24, r: 0.05 },
    weapon: { x: 0.5, y: 0.9, r: 0.05 },
    health: { x: 0.559, y: 0.9, r: 0.045 },
    map: { x: 0.473, y: 0.07, r: 0.04 },
    pause: { x: 0.527, y: 0.07, r: 0.04 },
    gyro: { x: 0.419, y: 0.07, r: 0.04 },
    back: { x: 0.036, y: 0.08, r: 0.045 },
    suppressor: { x: 0.655, y: 0.55, r: 0.042 },
    dpad_up: { x: 0.11, y: 0.6, r: 0.048 },
    dpad_down: { x: 0.11, y: 0.8, r: 0.048 },
    dpad_left: { x: 0.064, y: 0.7, r: 0.048 },
    dpad_right: { x: 0.156, y: 0.7, r: 0.048 },
    panel: { x: 0.581, y: 0.07, r: 0.04 },
    enter: { x: 0.92, y: 0.78, r: 0.07 },
    zoom: { x: 0.655, y: 0.38, r: 0.045 },
    stick: { x: 0.13, y: 0.72, r: 0.12 },
  },
};

export const SKIN_PARTS_ORDER = [
  'fire',
  'aim',
  'mode',
  'reload',
  'crouch',
  'melee',
  'use',
  'grenade',
  'weapon',
  'health',
  'objectives',
  'pause',
  'gyro',
  'back',
  'suppressor',
  'stick_base',
  'stick_knob',
] as const;

export const SKIN_CELL_W = 192;
export const SKIN_CELL_H = 209;
export const SKIN_COLUMNS = 6;
export const SKIN_TOTAL_ROWS = Math.ceil((SKIN_PARTS_ORDER.length * 2) / SKIN_COLUMNS);

export function defaultGameOptions(): GameOptions {
  return {
    skip_intros: false,
    audio_output: 0,
    language: 'int',
    render_percent: 67,
    fov: 70,
    viewmodel_fov: 70,
    fmv_scale: 0,
    screen_filter: 0,
    vsync: false,
    fps_cap: 0,
    fps_counter: false,
    dynamic_resolution: false,
    dynamic_target_fps: 60,
    dynamic_min_percent: 40,
    dynamic_max_percent: 100,
    dynamic_hold: 5,
    aniso: 0,
    draw_distance: 1,
    reload_blur: true,
    bloom: true,
    fog: true,
    anti_aliasing: 0,
    hdr: false,
    touch_sensitivity: 1.0,
    left_deadzone: 0,
    right_deadzone: 0,
    left_sensitivity: 1.0,
    right_sensitivity: 1.0,
    mouse_sensitivity: 1.0,
    invert_mouse: false,
    hold_aim: true,
    walk_speed: 50,
    keys: {},
    infinite_ammo: false,
    infinite_grenades: false,
    grenade_no_cooldown: false,
    grenade_count: 1,
    rapid_fire: 1,
    explosive_auto: false,
    explosive_rpm: 600,
    explosive_bullets: false,
    explosive_type: 0,
    explosive_radius: 4,
    blast_sound_rand: 80,
    airstrike: false,
    bomber: false,
    icbm: false,
    icbm_radius: 25,
    icbm_count: 20,
    icbm_type: 1,
    realistic_physics: 0,
    realistic_destruction: false,
    explosive_construction: false,
    spawner_item: 0,
    spawner_mode: 0,
    no_recoil: false,
    god_mode: false,
    infinite_medkits: false,
    one_hit_kill: false,
    speed_boost: 100,
    aim_assist: 0,
    aimbot: false,
    aimbot_headshot: false,
    esp: false,
    esp_box: false,
    esp_size: 1,
    enemy_bars: 0,
    game_speed: 100,
    unlock_levels: false,
    unlock_black_ops: false,
    effects_off: 0,
  };
}

export function defaultAndroidSettings(): AndroidSettings {
  return {
    gyro: 0,
    gyro_sensitivity: 1.5,
    gyro_invert_x: false,
    gyro_invert_y: false,
    startup_update_check: true,
    skipped_tag: null,
  };
}

export function cloneControls(src: Record<string, ControlPlace>): Record<string, ControlPlace> {
  const out: Record<string, ControlPlace> = {};
  for (const [k, v] of Object.entries(src)) {
    out[k] = { ...v };
  }
  return out;
}

export function defaultLayoutSettings(): LayoutSettings {
  return {
    preset: 'default',
    opacity: 0.85,
    scale: 1.0,
    skin: 'xbox',
    stick: 'floating',
    controls: cloneControls(TOUCH_PRESETS.default),
  };
}

export function defaultWeaponState(): WeaponState {
  return {
    inLevel: true,
    levelName: LEVELS[0],
    slot0: 5, // AK-47
    slot1: 14, // Glock
    activeSlot: 0,
    suppressedByWeapon: { 14: true },
    ammoReserve: 150,
    maxAmmo: 999,
    medkits: 2,
    maxMedkits: 3,
    status: '',
  };
}

export const INSTALLED_VERSION = '1.8.2';
export const GITHUB_REPO = 'RanggaCasper/Black-Android';
