// TOML serialization, SettingsBackup (.zip), XDVDFS ISO validator, and GitHub UpdateChecker
// Ported from native/main.cpp, native/gyro.cpp, native/touch.cpp, SettingsBackup.java, GameImporter.java, UpdateChecker.java.
import JSZip from 'jszip';
import {
  type AndroidSettings,
  type ControlPlace,
  type GameOptions,
  GITHUB_REPO,
  INSTALLED_VERSION,
  type LayoutSettings,
  type UpdateRelease,
  cloneControls,
  TOUCH_PRESETS,
} from './types';

function tomlBool(v: boolean): string {
  return v ? 'true' : 'false';
}

function tomlStr(v: string): string {
  return `"${v.replace(/\\/g, '\\\\').replace(/"/g, '\\"')}"`;
}

export function serializeBlackToml(o: GameOptions): string {
  const lines: string[] = [
    'display_mode = "fullscreen"',
    'width = 1920',
    'height = 1080',
    `render_percent = ${o.render_percent}`,
    `fps_cap = ${o.fps_cap}`,
    `vsync = ${tomlBool(o.vsync)}`,
    `anisotropic_filtering = ${o.aniso}`,
    'defaults = 2',
    `skip_intros = ${tomlBool(o.skip_intros)}`,
    `fps_counter = ${tomlBool(o.fps_counter)}`,
    `reload_blur = ${tomlBool(o.reload_blur)}`,
    `bloom = ${tomlBool(o.bloom)}`,
    `fog = ${tomlBool(o.fog)}`,
    `anti_aliasing = ${o.anti_aliasing}`,
    `hdr = ${tomlBool(o.hdr)}`,
    `fmv_scale = ${o.fmv_scale}`,
    `screen_filter = ${o.screen_filter}`,
    `invert_mouse = ${tomlBool(o.invert_mouse)}`,
    `hold_aim = ${tomlBool(o.hold_aim)}`,
    `walk_speed = ${o.walk_speed}`,
    `left_stick_deadzone = ${o.left_deadzone}`,
    `right_stick_deadzone = ${o.right_deadzone}`,
    `fov = ${o.fov}`,
    `draw_distance = ${o.draw_distance}`,
    `dynamic_resolution = ${tomlBool(o.dynamic_resolution)}`,
    `dynamic_target_fps = ${o.dynamic_target_fps}`,
    `dynamic_min_percent = ${o.dynamic_min_percent}`,
    `dynamic_max_percent = ${o.dynamic_max_percent}`,
    `dynamic_hold = ${o.dynamic_hold}`,
    `viewmodel_fov = ${o.viewmodel_fov}`,
    `audio_output = ${o.audio_output}`,
    `infinite_ammo = ${tomlBool(o.infinite_ammo)}`,
    `rapid_fire = ${o.rapid_fire}`,
    `explosive_auto = ${tomlBool(o.explosive_auto)}`,
    `explosive_rpm = ${o.explosive_rpm}`,
    `explosive_bullets = ${tomlBool(o.explosive_bullets)}`,
    `explosive_type = ${o.explosive_type}`,
    `explosive_radius = ${o.explosive_radius}`,
    `blast_sound_rand = ${o.blast_sound_rand}`,
    `airstrike = ${tomlBool(o.airstrike)}`,
    `bomber = ${tomlBool(o.bomber)}`,
    `icbm = ${tomlBool(o.icbm)}`,
    `icbm_radius = ${o.icbm_radius}`,
    `icbm_count = ${o.icbm_count}`,
    `icbm_type = ${o.icbm_type}`,
    `realistic_physics = ${o.realistic_physics}`,
    `realistic_destruction = ${tomlBool(o.realistic_destruction)}`,
    `explosive_construction = ${tomlBool(o.explosive_construction)}`,
    `spawner_item = ${o.spawner_item}`,
    `spawner_mode = ${o.spawner_mode}`,
    `no_recoil = ${tomlBool(o.no_recoil)}`,
    `game_speed = ${o.game_speed}`,
    `speed_boost = ${o.speed_boost}`,
    `god_mode = ${tomlBool(o.god_mode)}`,
    `one_hit_kill = ${tomlBool(o.one_hit_kill)}`,
    `infinite_grenades = ${tomlBool(o.infinite_grenades)}`,
    `grenade_no_cooldown = ${tomlBool(o.grenade_no_cooldown)}`,
    `grenade_count = ${o.grenade_count}`,
    `infinite_medkits = ${tomlBool(o.infinite_medkits)}`,
    `unlock_levels = ${tomlBool(o.unlock_levels)}`,
    `unlock_black_ops = ${tomlBool(o.unlock_black_ops)}`,
    `esp = ${tomlBool(o.esp)}`,
    `esp_box = ${tomlBool(o.esp_box)}`,
    `esp_size = ${o.esp_size}`,
    `enemy_bars = ${o.enemy_bars}`,
    `aimbot = ${tomlBool(o.aimbot)}`,
    `aimbot_headshot = ${tomlBool(o.aimbot_headshot)}`,
    `aim_assist = ${o.aim_assist}`,
    `effects_off = ${o.effects_off}`,
    `mouse_sensitivity = ${o.mouse_sensitivity.toFixed(1)}`,
    `touch_sensitivity = ${o.touch_sensitivity.toFixed(1)}`,
    `left_stick_sensitivity = ${o.left_sensitivity.toFixed(1)}`,
    `right_stick_sensitivity = ${o.right_sensitivity.toFixed(1)}`,
    `language = ${tomlStr(o.language)}`,
  ];

  const keyEntries = Object.entries(o.keys);
  if (keyEntries.length > 0) {
    lines.push('', '[keys]');
    for (const [k, v] of keyEntries) {
      lines.push(`${k} = ${tomlStr(v)}`);
    }
  }
  return lines.join('\n') + '\n';
}

export function serializeAndroidToml(a: AndroidSettings): string {
  return [
    `gyro = ${a.gyro}`,
    `gyro_sensitivity = ${a.gyro_sensitivity.toFixed(1)}`,
    `gyro_invert_x = ${tomlBool(a.gyro_invert_x)}`,
    `gyro_invert_y = ${tomlBool(a.gyro_invert_y)}`,
    '',
  ].join('\n');
}

export function serializeLayoutToml(l: LayoutSettings): string {
  const lines: string[] = [
    `preset = ${tomlStr(l.preset === 'custom' ? 'default' : l.preset)}`,
    `opacity = ${l.opacity.toFixed(2)}`,
    `scale = ${l.scale.toFixed(2)}`,
    `skin = ${tomlStr(l.skin)}`,
    `stick = ${tomlStr(l.stick)}`,
  ];
  for (const [id, p] of Object.entries(l.controls)) {
    lines.push(
      '',
      `[controls.${id}]`,
      `x = ${p.x.toFixed(4)}`,
      `y = ${p.y.toFixed(4)}`,
      `r = ${p.r.toFixed(4)}`,
      `hidden = ${tomlBool(Boolean(p.hidden))}`
    );
  }
  return lines.join('\n') + '\n';
}

function parseScalar(raw: string): string | number | boolean {
  const s = raw.trim();
  if (s === 'true') return true;
  if (s === 'false') return false;
  if (s.startsWith('"') && s.endsWith('"')) return s.slice(1, -1).replace(/\\"/g, '"').replace(/\\\\/g, '\\');
  const num = Number(s);
  if (!Number.isNaN(num) && s !== '') return num;
  return s;
}

export function parseSimpleToml(text: string): Record<string, unknown> {
  const root: Record<string, unknown> = {};
  let sectionPath: string[] = [];
  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line || line.startsWith('#')) continue;
    if (line.startsWith('[') && line.endsWith(']')) {
      sectionPath = line.slice(1, -1).split('.').map((p) => p.trim());
      continue;
    }
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    const key = line.slice(0, eq).trim();
    const val = parseScalar(line.slice(eq + 1));
    let target = root;
    for (const part of sectionPath) {
      if (typeof target[part] !== 'object' || target[part] === null) {
        target[part] = {};
      }
      target = target[part] as Record<string, unknown>;
    }
    target[key] = val;
  }
  return root;
}

// SettingsBackup.java: export black.toml, android.toml, layout.toml into a zip
export async function exportSettingsBackupZip(
  options: GameOptions,
  android: AndroidSettings,
  layout: LayoutSettings
): Promise<string> {
  const zip = new JSZip();
  zip.file('black.toml', serializeBlackToml(options));
  zip.file('android.toml', serializeAndroidToml(android));
  zip.file('layout.toml', serializeLayoutToml(layout));
  const blob = await zip.generateAsync({ type: 'blob' });

  const now = new Date();
  const pad = (n: number) => String(n).padStart(2, '0');
  const filename = `black-settings-${now.getFullYear()}${pad(now.getMonth() + 1)}${pad(now.getDate())}-${pad(now.getHours())}${pad(now.getMinutes())}.zip`;

  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  URL.revokeObjectURL(url);
  return filename;
}

// SettingsBackup.java: read only those three TOML files from a backup zip (max 1 MB each)
const BACKUP_FILES = ['black.toml', 'android.toml', 'layout.toml'];
const MAX_BACKUP_FILE_BYTES = 1 << 20;

export async function readSettingsBackupZip(file: File): Promise<{
  optionsPatch?: Partial<GameOptions>;
  androidPatch?: Partial<AndroidSettings>;
  layoutPatch?: Partial<LayoutSettings>;
  filesFound: string[];
}> {
  const zip = await JSZip.loadAsync(file);
  const filesFound: string[] = [];
  let optionsPatch: Partial<GameOptions> | undefined;
  let androidPatch: Partial<AndroidSettings> | undefined;
  let layoutPatch: Partial<LayoutSettings> | undefined;

  for (const name of BACKUP_FILES) {
    const entry = zip.file(name);
    if (!entry || entry.dir) continue;
    const bytes = await entry.async('uint8array');
    if (bytes.length > MAX_BACKUP_FILE_BYTES) {
      throw new Error(`${name} is too big`);
    }
    const text = new TextDecoder().decode(bytes);
    const parsed = parseSimpleToml(text);
    filesFound.push(name);

    if (name === 'black.toml') {
      const p: Partial<GameOptions> = {};
      if (typeof parsed.render_percent === 'number') p.render_percent = Math.min(200, Math.max(20, parsed.render_percent));
      if (typeof parsed.fps_cap === 'number') p.fps_cap = parsed.fps_cap;
      if (typeof parsed.vsync === 'boolean') p.vsync = parsed.vsync;
      if (typeof parsed.anisotropic_filtering === 'number') p.aniso = parsed.anisotropic_filtering;
      if (typeof parsed.skip_intros === 'boolean') p.skip_intros = parsed.skip_intros;
      if (typeof parsed.fps_counter === 'boolean') p.fps_counter = parsed.fps_counter;
      if (typeof parsed.reload_blur === 'boolean') p.reload_blur = parsed.reload_blur;
      if (typeof parsed.bloom === 'boolean') p.bloom = parsed.bloom;
      if (typeof parsed.fog === 'boolean') p.fog = parsed.fog;
      if (typeof parsed.anti_aliasing === 'number') p.anti_aliasing = parsed.anti_aliasing;
      if (typeof parsed.hdr === 'boolean') p.hdr = parsed.hdr;
      if (typeof parsed.fmv_scale === 'number') p.fmv_scale = parsed.fmv_scale;
      if (typeof parsed.screen_filter === 'number') p.screen_filter = parsed.screen_filter;
      if (typeof parsed.invert_mouse === 'boolean') p.invert_mouse = parsed.invert_mouse;
      if (typeof parsed.hold_aim === 'boolean') p.hold_aim = parsed.hold_aim;
      if (typeof parsed.walk_speed === 'number') p.walk_speed = parsed.walk_speed;
      if (typeof parsed.left_stick_deadzone === 'number') p.left_deadzone = parsed.left_stick_deadzone;
      if (typeof parsed.right_stick_deadzone === 'number') p.right_deadzone = parsed.right_stick_deadzone;
      if (typeof parsed.fov === 'number') p.fov = parsed.fov;
      if (typeof parsed.viewmodel_fov === 'number') p.viewmodel_fov = parsed.viewmodel_fov;
      if (typeof parsed.draw_distance === 'number') p.draw_distance = parsed.draw_distance;
      if (typeof parsed.dynamic_resolution === 'boolean') p.dynamic_resolution = parsed.dynamic_resolution;
      if (typeof parsed.dynamic_target_fps === 'number') p.dynamic_target_fps = parsed.dynamic_target_fps;
      if (typeof parsed.dynamic_min_percent === 'number') p.dynamic_min_percent = parsed.dynamic_min_percent;
      if (typeof parsed.dynamic_max_percent === 'number') p.dynamic_max_percent = parsed.dynamic_max_percent;
      if (typeof parsed.dynamic_hold === 'number') p.dynamic_hold = parsed.dynamic_hold;
      if (typeof parsed.audio_output === 'number') p.audio_output = parsed.audio_output;
      if (typeof parsed.infinite_ammo === 'boolean') p.infinite_ammo = parsed.infinite_ammo;
      if (typeof parsed.infinite_grenades === 'boolean') p.infinite_grenades = parsed.infinite_grenades;
      if (typeof parsed.grenade_no_cooldown === 'boolean') p.grenade_no_cooldown = parsed.grenade_no_cooldown;
      if (typeof parsed.grenade_count === 'number') p.grenade_count = Math.min(10, Math.max(1, parsed.grenade_count));
      if (typeof parsed.infinite_medkits === 'boolean') p.infinite_medkits = parsed.infinite_medkits;
      if (typeof parsed.rapid_fire === 'number') p.rapid_fire = Math.min(20, Math.max(1, parsed.rapid_fire));
      if (typeof parsed.explosive_auto === 'boolean') p.explosive_auto = parsed.explosive_auto;
      if (typeof parsed.explosive_rpm === 'number') p.explosive_rpm = Math.min(1800, Math.max(60, parsed.explosive_rpm));
      if (typeof parsed.explosive_bullets === 'boolean') p.explosive_bullets = parsed.explosive_bullets;
      if (typeof parsed.explosive_type === 'number') p.explosive_type = Math.min(6, Math.max(0, parsed.explosive_type));
      if (typeof parsed.explosive_radius === 'number') p.explosive_radius = Math.min(12, Math.max(2, parsed.explosive_radius));
      if (typeof parsed.blast_sound_rand === 'number') p.blast_sound_rand = Math.min(100, Math.max(0, Math.round(parsed.blast_sound_rand / 10) * 10));
      if (typeof parsed.airstrike === 'boolean') p.airstrike = parsed.airstrike;
      if (typeof parsed.bomber === 'boolean') p.bomber = parsed.bomber;
      if (typeof parsed.icbm === 'boolean') p.icbm = parsed.icbm;
      if (typeof parsed.icbm_radius === 'number') p.icbm_radius = Math.min(80, Math.max(10, parsed.icbm_radius));
      if (typeof parsed.icbm_count === 'number') p.icbm_count = Math.min(60, Math.max(10, parsed.icbm_count));
      if (typeof parsed.icbm_type === 'number') p.icbm_type = Math.min(6, Math.max(0, parsed.icbm_type));
      if (typeof parsed.realistic_physics === 'number') p.realistic_physics = Math.min(2, Math.max(0, parsed.realistic_physics));
      if (typeof parsed.realistic_destruction === 'boolean') p.realistic_destruction = parsed.realistic_destruction;
      if (typeof parsed.explosive_construction === 'boolean') p.explosive_construction = parsed.explosive_construction;
      if (typeof parsed.spawner_item === 'number') p.spawner_item = Math.min(6, Math.max(0, parsed.spawner_item));
      if (typeof parsed.spawner_mode === 'number') p.spawner_mode = Math.min(2, Math.max(0, parsed.spawner_mode));
      if (typeof parsed.no_recoil === 'boolean') p.no_recoil = parsed.no_recoil;
      if (typeof parsed.game_speed === 'number') p.game_speed = parsed.game_speed;
      if (typeof parsed.speed_boost === 'number') p.speed_boost = Math.min(400, Math.max(100, parsed.speed_boost));
      if (typeof parsed.god_mode === 'boolean') p.god_mode = parsed.god_mode;
      if (typeof parsed.one_hit_kill === 'boolean') p.one_hit_kill = parsed.one_hit_kill;
      if (typeof parsed.unlock_levels === 'boolean') p.unlock_levels = parsed.unlock_levels;
      if (typeof parsed.unlock_black_ops === 'boolean') p.unlock_black_ops = parsed.unlock_black_ops;
      if (typeof parsed.esp === 'boolean') p.esp = parsed.esp;
      if (typeof parsed.esp_box === 'boolean') p.esp_box = parsed.esp_box;
      if (typeof parsed.esp_size === 'number') p.esp_size = parsed.esp_size;
      if (typeof parsed.enemy_bars === 'number') p.enemy_bars = parsed.enemy_bars;
      if (typeof parsed.aimbot === 'boolean') p.aimbot = parsed.aimbot;
      if (typeof parsed.aimbot_headshot === 'boolean') p.aimbot_headshot = parsed.aimbot_headshot;
      if (typeof parsed.aim_assist === 'number') p.aim_assist = parsed.aim_assist;
      if (typeof parsed.effects_off === 'number') p.effects_off = parsed.effects_off;
      if (typeof parsed.mouse_sensitivity === 'number') p.mouse_sensitivity = parsed.mouse_sensitivity;
      if (typeof parsed.touch_sensitivity === 'number') p.touch_sensitivity = parsed.touch_sensitivity;
      if (typeof parsed.left_stick_sensitivity === 'number') p.left_sensitivity = parsed.left_stick_sensitivity;
      if (typeof parsed.right_stick_sensitivity === 'number') p.right_sensitivity = parsed.right_stick_sensitivity;
      if (typeof parsed.language === 'string' && ['int', 'fra', 'deu', 'ita', 'esp', 'ind'].includes(parsed.language)) {
        p.language = parsed.language as GameOptions['language'];
      }
      if (parsed.keys && typeof parsed.keys === 'object') {
        p.keys = parsed.keys as Record<string, string>;
      }
      optionsPatch = p;
    }

    if (name === 'android.toml') {
      const p: Partial<AndroidSettings> = {};
      if (typeof parsed.gyro === 'number') p.gyro = Math.min(2, Math.max(0, parsed.gyro));
      if (typeof parsed.gyro_sensitivity === 'number') p.gyro_sensitivity = parsed.gyro_sensitivity;
      if (typeof parsed.gyro_invert_x === 'boolean') p.gyro_invert_x = parsed.gyro_invert_x;
      if (typeof parsed.gyro_invert_y === 'boolean') p.gyro_invert_y = parsed.gyro_invert_y;
      androidPatch = p;
    }

    if (name === 'layout.toml') {
      const p: Partial<LayoutSettings> = {};
      if (parsed.preset === 'default' || parsed.preset === 'three' || parsed.preset === 'four') {
        p.preset = parsed.preset;
      }
      if (typeof parsed.opacity === 'number') p.opacity = Math.min(1, Math.max(0.2, parsed.opacity));
      if (typeof parsed.scale === 'number') p.scale = Math.min(1.5, Math.max(0.5, parsed.scale));
      if (parsed.skin === 'classic' || parsed.skin === 'xbox' || parsed.skin === 'clean') p.skin = parsed.skin;
      if (parsed.stick === 'floating' || parsed.stick === 'fixed') p.stick = parsed.stick;
      if (parsed.controls && typeof parsed.controls === 'object') {
        const base = cloneControls(TOUCH_PRESETS[p.preset === 'three' || p.preset === 'four' ? p.preset : 'default']);
        for (const [id, raw] of Object.entries(parsed.controls as Record<string, unknown>)) {
          if (raw && typeof raw === 'object' && base[id]) {
            const c = raw as Partial<ControlPlace>;
            base[id] = {
              x: typeof c.x === 'number' ? Math.min(1, Math.max(0, c.x)) : base[id].x,
              y: typeof c.y === 'number' ? Math.min(1, Math.max(0, c.y)) : base[id].y,
              r: typeof c.r === 'number' ? Math.min(0.25, Math.max(0.02, c.r)) : base[id].r,
              hidden: Boolean(c.hidden),
            };
          }
        }
        p.controls = base;
      }
      layoutPatch = p;
    }
  }

  return { optionsPatch, androidPatch, layoutPatch, filesFound };
}

// GameImporter.java & tools/xdvdfs.py: Xbox disc image (XDVDFS) validation
const XDVDFS_MAGIC = 'MICROSOFT*XBOX*MEDIA';
const XDVDFS_PARTITIONS: Array<{ name: string; offset: number }> = [
  { name: 'Game partition only', offset: 0 },
  { name: 'Redump', offset: 0x18300000 },
  { name: 'XGD3', offset: 0x0fd90000 },
  { name: 'XGD1 video', offset: 0x02080000 },
];

export interface IsoCheckResult {
  valid: boolean;
  fileName: string;
  sizeBytes: number;
  partitionName?: string;
  partitionOffset?: string;
  message: string;
}

export async function validateXboxIso(file: File): Promise<IsoCheckResult> {
  if (!file.name.toLowerCase().endsWith('.iso')) {
    return {
      valid: false,
      fileName: file.name,
      sizeBytes: file.size,
      message: "Choose the game's disc image, a file ending in .iso.",
    };
  }

  const encoder = new TextEncoder();
  const magicBytes = encoder.encode(XDVDFS_MAGIC);

  for (const part of XDVDFS_PARTITIONS) {
    const start = part.offset + 32 * 2048;
    if (start + magicBytes.length > file.size) continue;
    const slice = await file.slice(start, start + magicBytes.length).arrayBuffer();
    const bytes = new Uint8Array(slice);
    let match = true;
    for (let i = 0; i < magicBytes.length; i++) {
      if (bytes[i] !== magicBytes[i]) {
        match = false;
        break;
      }
    }
    if (match) {
      return {
        valid: true,
        fileName: file.name,
        sizeBytes: file.size,
        partitionName: part.name,
        partitionOffset: `0x${part.offset.toString(16).toUpperCase()}`,
        message: `Valid Xbox disc image (${part.name} at 0x${part.offset.toString(16).toUpperCase()}).`,
      };
    }
  }

  return {
    valid: false,
    fileName: file.name,
    sizeBytes: file.size,
    message: `${file.name} is not an Xbox disc image (XDVDFS header not found).`,
  };
}

// UpdateChecker.java: version compare & GitHub API fetch
function versionParts(v: string): number[] {
  let clean = (v || '').trim();
  if (clean.startsWith('v') || clean.startsWith('V')) clean = clean.slice(1);
  const dash = clean.indexOf('-');
  if (dash >= 0) clean = clean.slice(0, dash);
  return clean.split('.').map((s) => {
    const m = s.match(/^\d+/);
    return m ? Number(m[0]) : 0;
  });
}

export function compareVersions(a: string, b: string): number {
  const x = versionParts(a);
  const y = versionParts(b);
  const len = Math.max(x.length, y.length);
  for (let i = 0; i < len; i++) {
    const p = x[i] ?? 0;
    const q = y[i] ?? 0;
    if (p !== q) return p < q ? -1 : 1;
  }
  return 0;
}

function parseWhatsChanged(body: string): string {
  const at = body.indexOf("## What's Changed");
  if (at < 0) return '';
  const out: string[] = [];
  for (const raw of body.slice(at).split(/\r?\n/)) {
    const line = raw.trim();
    if (line.startsWith('**Full Changelog**') || (line.startsWith('## ') && out.length > 0)) break;
    if (!line.startsWith('* ') && !line.startsWith('- ')) continue;
    const cleaned = line
      .slice(2)
      .replace(/ by @\S+ in https:\/\/\S+$/, '')
      .replace(/ in https:\/\/\S+$/, '');
    if (out.length >= 10) {
      out.push('• …');
      break;
    }
    out.push(`• ${cleaned}`);
  }
  return out.join('\n');
}

export async function checkLatestRelease(
  manual: boolean,
  skippedTag: string | null
): Promise<{ release: UpdateRelease | null; failed: boolean; latestTag?: string }> {
  try {
    const res = await fetch(`https://api.github.com/repos/${GITHUB_REPO}/releases/latest`, {
      headers: { Accept: 'application/vnd.github+json' },
    });
    if (!res.ok) {
      if (res.status === 404) return { release: null, failed: false };
      return { release: null, failed: true };
    }
    const json = (await res.json()) as {
      tag_name?: string;
      name?: string;
      html_url?: string;
      body?: string;
      assets?: Array<{ name?: string; browser_download_url?: string }>;
    };
    const tag = json.tag_name ?? '';
    const skipped = !manual && skippedTag && tag === skippedTag;
    if (tag && !skipped && compareVersions(tag, INSTALLED_VERSION) > 0) {
      const apkAsset = json.assets?.find((a) => (a.name ?? '').toLowerCase().endsWith('.apk'));
      return {
        release: {
          tag,
          name: json.name || tag,
          page: json.html_url || `https://github.com/${GITHUB_REPO}/releases/latest`,
          apk: apkAsset?.browser_download_url ?? null,
          changes: parseWhatsChanged(json.body ?? ''),
        },
        failed: false,
        latestTag: tag,
      };
    }
    return { release: null, failed: false, latestTag: tag };
  } catch {
    return { release: null, failed: true };
  }
}
