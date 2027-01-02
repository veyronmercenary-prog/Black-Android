import { useEffect, useMemo, useRef, useState } from 'react';
import {
  ChevronLeft,
  ChevronRight,
  Crosshair,
  Download,
  Eye,
  EyeOff,
  FileCheck2,
  Flame,
  Gamepad2,
  Monitor,
  RefreshCw,
  RotateCcw,
  Settings,
  ShieldAlert,
  Sparkles,
  Upload,
} from 'lucide-react';
import { BlastPreviewView } from './blast/BlastPreviewView';
import {
  AA_NAMES,
  AA_VALUES,
  AIM_ASSIST_LEVELS,
  ANISO_NAMES,
  ANISO_VALUES,
  AUDIO_NAMES,
  AUDIO_VALUES,
  DISTANCE_NAMES,
  DISTANCE_VALUES,
  DYNAMIC_TARGETS,
  EFFECT_LABELS,
  EFFECT_QUALITIES,
  ENEMY_BAR_MODES,
  ESP_SIZES,
  EXPLOSIVE_TYPES,
  FILTER_NAMES,
  PHYSICS_MODES,
  FILTER_VALUES,
  FMV_NAMES,
  FMV_VALUES,
  FPS_CAPS,
  GYRO_MODES,
  INSTALLED_VERSION,
  LANGUAGE_NAMES,
  LANGUAGES,
  LEVELS,
  TOUCH_CONTROLS_META,
  TOUCH_PRESETS,
  WEAPON_LIST,
  cloneControls,
  defaultAndroidSettings,
  defaultGameOptions,
  defaultLayoutSettings,
  defaultWeaponState,
  getEffectQuality,
  getEffectsOffForQuality,
  type AndroidSettings,
  type GameOptions,
  type LanguageCode,
  type LayoutSettings,
  type TouchPresetId,
  type TouchSkinId,
  type UpdateRelease,
  type WeaponState,
} from './types';
import { uiText } from './translations';
import {
  checkLatestRelease,
  exportSettingsBackupZip,
  readSettingsBackupZip,
  serializeBlackToml,
  validateXboxIso,
  type IsoCheckResult,
} from './utils';

type TabId = 'preview' | 'cheats' | 'weapons' | 'touch' | 'graphics' | 'general' | 'effects';

const STORAGE_KEY = 'black_android_web_state_v2';

function loadStoredState(): {
  options: GameOptions;
  android: AndroidSettings;
  layout: LayoutSettings;
  weapons: WeaponState;
} {
  try {
    const raw = localStorage.getItem(STORAGE_KEY);
    if (raw) {
      const parsed = JSON.parse(raw) as {
        options?: Partial<GameOptions>;
        android?: Partial<AndroidSettings>;
        layout?: Partial<LayoutSettings>;
        weapons?: Partial<WeaponState>;
      };
      return {
        options: { ...defaultGameOptions(), ...(parsed.options ?? {}) },
        android: { ...defaultAndroidSettings(), ...(parsed.android ?? {}) },
        layout: {
          ...defaultLayoutSettings(),
          ...(parsed.layout ?? {}),
          controls: parsed.layout?.controls ?? cloneControls(TOUCH_PRESETS.default),
        },
        weapons: { ...defaultWeaponState(), ...(parsed.weapons ?? {}) },
      };
    }
  } catch {
    // ignore corrupt localStorage
  }
  return {
    options: defaultGameOptions(),
    android: defaultAndroidSettings(),
    layout: defaultLayoutSettings(),
    weapons: defaultWeaponState(),
  };
}

function stepArray<T>(list: readonly T[], current: T, delta: number): T {
  const idx = list.indexOf(current);
  const start = idx < 0 ? 0 : idx;
  const next = (start + delta + list.length) % list.length;
  return list[next];
}

function stepRange(value: number, min: number, max: number, step: number, delta: number): number {
  const count = Math.floor((max - min) / step) + 1;
  const clamped = Math.min(max, Math.max(min, value));
  const idx = Math.round((clamped - min) / step);
  const next = (idx + delta + count) % count;
  return min + next * step;
}

function Heading({ label, lang }: { label: string; lang: LanguageCode }) {
  return (
    <div className="mt-5 mb-2 flex items-center gap-3 first:mt-0">
      <h3 className="font-display text-xs font-semibold tracking-[0.18em] text-[#dbb057]">
        {uiText(label, lang, true)}
      </h3>
      <div className="h-px flex-1 bg-[#2b2419]" />
    </div>
  );
}

function Row({
  label,
  value,
  onPrev,
  onNext,
  disabled = false,
  lang,
  badge,
}: {
  label: string;
  value: string;
  onPrev: () => void;
  onNext: () => void;
  disabled?: boolean;
  lang: LanguageCode;
  badge?: string;
}) {
  return (
    <div
      className={`flex items-center justify-between gap-3 rounded border border-[#241e15] bg-[#120f0b] px-3.5 py-2.5 transition-colors ${
        disabled ? 'opacity-45' : 'hover:border-[#4b3d25]'
      }`}
    >
      <div className="flex min-w-0 items-center gap-2">
        <span className="truncate text-sm font-medium tracking-wide text-[#e6e0d6]">
          {uiText(label, lang, true)}
        </span>
        {badge && (
          <span className="rounded bg-[#2b2212] px-1.5 py-0.5 font-mono-tech text-[10px] font-semibold tracking-wider text-[#dbb057]">
            {badge}
          </span>
        )}
      </div>
      <div className="flex shrink-0 items-center gap-1.5">
        <button
          type="button"
          disabled={disabled}
          onClick={onPrev}
          aria-label={`Decrease ${label}`}
          className="flex h-7 w-7 items-center justify-center rounded border border-[#30281c] bg-[#19150f] text-[#b9ae9a] transition hover:border-[#dbb057] hover:text-[#dbb057] disabled:cursor-not-allowed"
        >
          <ChevronLeft className="h-4 w-4" />
        </button>
        <button
          type="button"
          disabled={disabled}
          onClick={onNext}
          className="min-w-[118px] rounded border border-[#2e261b] bg-[#0c0a07] px-2.5 py-1 text-center font-mono-tech text-xs font-medium tracking-wider text-[#f1e5c8] transition hover:border-[#dbb057] disabled:cursor-not-allowed"
        >
          {uiText(value, lang, true)}
        </button>
        <button
          type="button"
          disabled={disabled}
          onClick={onNext}
          aria-label={`Increase ${label}`}
          className="flex h-7 w-7 items-center justify-center rounded border border-[#30281c] bg-[#19150f] text-[#b9ae9a] transition hover:border-[#dbb057] hover:text-[#dbb057] disabled:cursor-not-allowed"
        >
          <ChevronRight className="h-4 w-4" />
        </button>
      </div>
    </div>
  );
}

export default function App() {
  const initial = useMemo(loadStoredState, []);
  const [options, setOptions] = useState<GameOptions>(initial.options);
  const [android, setAndroid] = useState<AndroidSettings>(initial.android);
  const [layout, setLayout] = useState<LayoutSettings>(initial.layout);
  const [weapons, setWeapons] = useState<WeaponState>(initial.weapons);
  const [tab, setTab] = useState<TabId>('preview');
  const [toast, setToast] = useState<string>('');
  const [selectedControl, setSelectedControl] = useState<string>('fire');
  const [isoResult, setIsoResult] = useState<IsoCheckResult | null>(null);
  const [updateInfo, setUpdateInfo] = useState<{
    checking: boolean;
    message: string;
    release: UpdateRelease | null;
  }>({ checking: false, message: '', release: null });
  const stageRef = useRef<HTMLDivElement | null>(null);
  const draggingRef = useRef<string | null>(null);
  const backupInputRef = useRef<HTMLInputElement | null>(null);
  const isoInputRef = useRef<HTMLInputElement | null>(null);

  const lang = options.language;

  useEffect(() => {
    try {
      localStorage.setItem(STORAGE_KEY, JSON.stringify({ options, android, layout, weapons }));
    } catch {
      // ignore storage quota issues
    }
  }, [options, android, layout, weapons]);

  useEffect(() => {
    if (!toast) return;
    const t = window.setTimeout(() => setToast(''), 3000);
    return () => window.clearTimeout(t);
  }, [toast]);

  const setOpt = <K extends keyof GameOptions>(key: K, value: GameOptions[K]) => {
    setOptions((prev) => ({ ...prev, [key]: value }));
  };

  const restoreCheatsDefaults = () => {
    const def = defaultGameOptions();
    setOptions((prev) => ({
      ...prev,
      infinite_ammo: def.infinite_ammo,
      infinite_grenades: def.infinite_grenades,
      grenade_no_cooldown: def.grenade_no_cooldown,
      grenade_count: def.grenade_count,
      rapid_fire: def.rapid_fire,
      explosive_auto: def.explosive_auto,
      explosive_rpm: def.explosive_rpm,
      explosive_bullets: def.explosive_bullets,
      explosive_type: def.explosive_type,
      explosive_radius: def.explosive_radius,
      blast_sound_rand: def.blast_sound_rand,
      airstrike: def.airstrike,
      bomber: def.bomber,
      icbm: def.icbm,
      icbm_radius: def.icbm_radius,
      icbm_count: def.icbm_count,
      icbm_type: def.icbm_type,
      realistic_physics: def.realistic_physics,
      realistic_destruction: def.realistic_destruction,
      explosive_construction: def.explosive_construction,
      spawner_item: def.spawner_item,
      spawner_mode: def.spawner_mode,
      no_recoil: def.no_recoil,
      god_mode: def.god_mode,
      infinite_medkits: def.infinite_medkits,
      one_hit_kill: def.one_hit_kill,
      speed_boost: def.speed_boost,
      aim_assist: def.aim_assist,
      aimbot: def.aimbot,
      aimbot_headshot: def.aimbot_headshot,
      esp: def.esp,
      esp_box: def.esp_box,
      esp_size: def.esp_size,
      enemy_bars: def.enemy_bars,
      game_speed: def.game_speed,
      unlock_levels: def.unlock_levels,
      unlock_black_ops: def.unlock_black_ops,
    }));
    setToast('Cheats restored to defaults');
  };

  const restoreEffectsDefaults = () => {
    setOpt('effects_off', 0);
    setToast('Effects restored to defaults');
  };

  const giveWeapon = (type: number) => {
    const def = WEAPON_LIST.find((w) => w.type === type);
    if (!def) return;
    setWeapons((prev) => {
      if (prev.slot0 === type) return { ...prev, activeSlot: 0, status: `${def.label} is already in hand` };
      if (prev.slot1 === type) return { ...prev, activeSlot: 1, status: `Switched to ${def.label}` };
      const replaceSlot = prev.activeSlot === 0 ? 1 : 0;
      return {
        ...prev,
        slot0: replaceSlot === 0 ? type : prev.slot0,
        slot1: replaceSlot === 1 ? type : prev.slot1,
        activeSlot: replaceSlot,
        status: `${def.label} given`,
      };
    });
  };

  const toggleSuppressor = () => {
    const heldType = weapons.activeSlot === 0 ? weapons.slot0 : weapons.slot1;
    const def = WEAPON_LIST.find((w) => w.type === heldType);
    if (!def || !def.suppressorSupported) {
      setWeapons((prev) => ({ ...prev, status: 'Active weapon does not support a suppressor' }));
      return;
    }
    setWeapons((prev) => {
      const next = !prev.suppressedByWeapon[def.type];
      return {
        ...prev,
        suppressedByWeapon: { ...prev.suppressedByWeapon, [def.type]: next },
        status: `${def.label} suppressor ${next ? 'attached' : 'removed'}`,
      };
    });
  };

  const handleExportZip = async () => {
    const file = await exportSettingsBackupZip(options, android, layout);
    setToast(`Exported ${file}`);
  };

  const handleImportZip = async (file: File) => {
    try {
      const result = await readSettingsBackupZip(file);
      if (result.optionsPatch) setOptions((prev) => ({ ...prev, ...result.optionsPatch }));
      if (result.androidPatch) setAndroid((prev) => ({ ...prev, ...result.androidPatch }));
      if (result.layoutPatch) setLayout((prev) => ({ ...prev, ...result.layoutPatch }));
      setToast(`Restored: ${result.filesFound.join(', ') || 'none'}`);
    } catch (err) {
      setToast(err instanceof Error ? err.message : 'Failed to import backup');
    }
  };

  const handleIsoCheck = async (file: File) => {
    const res = await validateXboxIso(file);
    setIsoResult(res);
  };

  const handleUpdateCheck = async () => {
    setUpdateInfo({ checking: true, message: 'Checking GitHub releases...', release: null });
    const res = await checkLatestRelease(true, android.skipped_tag);
    if (res.failed) {
      setUpdateInfo({ checking: false, message: 'Could not reach GitHub API.', release: null });
    } else if (res.release) {
      setUpdateInfo({
        checking: false,
        message: `Update available: ${res.release.tag}`,
        release: res.release,
      });
    } else {
      setUpdateInfo({
        checking: false,
        message: `Up to date (v${INSTALLED_VERSION}${res.latestTag ? ` · latest ${res.latestTag}` : ''})`,
        release: null,
      });
    }
  };

  const handleStagePointerMove = (e: React.PointerEvent<HTMLDivElement>) => {
    const id = draggingRef.current;
    const rect = stageRef.current?.getBoundingClientRect();
    if (!id || !rect) return;
    const x = Math.min(1, Math.max(0, (e.clientX - rect.left) / rect.width));
    const y = Math.min(1, Math.max(0, (e.clientY - rect.top) / rect.height));
    setLayout((prev) => ({
      ...prev,
      preset: 'custom',
      controls: {
        ...prev.controls,
        [id]: { ...prev.controls[id], x, y },
      },
    }));
  };

  const selectedMeta = TOUCH_CONTROLS_META.find((c) => c.id === selectedControl);
  const selectedPlace = layout.controls[selectedControl];
  const effectQuality = getEffectQuality(options.effects_off);

  const tabs: Array<{ id: TabId; label: string; icon: typeof ShieldAlert }> = [
    { id: 'preview', label: '3D PREVIEW', icon: Flame },
    { id: 'cheats', label: 'CHEATS', icon: ShieldAlert },
    { id: 'weapons', label: 'WEAPONS', icon: Crosshair },
    { id: 'touch', label: 'TOUCH', icon: Gamepad2 },
    { id: 'graphics', label: 'GRAPHICS', icon: Monitor },
    { id: 'general', label: 'GENERAL', icon: Settings },
    { id: 'effects', label: 'EFFECTS', icon: Sparkles },
  ];

  const copyToml = async () => {
    try {
      await navigator.clipboard.writeText(serializeBlackToml(options));
      setToast('black.toml copied to clipboard');
    } catch {
      setToast('Could not copy to clipboard');
    }
  };

  return (
    <div className="min-h-screen bg-[#090806] text-[#e6e0d6]">
      <header className="sticky top-0 z-20 border-b border-[#251f16] bg-[#0d0b08]">
        <div className="mx-auto flex max-w-6xl items-center justify-between gap-4 px-4 py-3">
          <div className="flex items-center gap-3">
            <img
              src="/assets/ic_launcher_art.png"
              alt="Black Android"
              className="h-9 w-9 rounded border border-[#3c3221] object-cover"
            />
            <div>
              <h1 className="font-display text-xl font-bold tracking-[0.14em] text-[#f4ead5]">
                BLACK ANDROID
              </h1>
              <p className="font-mono-tech text-[11px] tracking-wider text-[#9c907b]">
                v{INSTALLED_VERSION} · MOD MENU &amp; CONFIG
              </p>
            </div>
          </div>

          <div className="flex items-center gap-2">
            <button
              type="button"
              onClick={copyToml}
              className="rounded border border-[#3a3020] bg-[#16120c] px-3 py-1.5 font-mono-tech text-[11px] font-medium tracking-wider text-[#dbb057] transition hover:border-[#dbb057] hover:bg-[#211a10]"
            >
              COPY black.toml
            </button>
            <button
              type="button"
              onClick={handleExportZip}
              className="flex items-center gap-1.5 rounded border border-[#dbb057]/70 bg-[#2d2312] px-3 py-1.5 font-mono-tech text-[11px] font-semibold tracking-wider text-[#f3d48c] transition hover:bg-[#3e3018]"
            >
              <Download className="h-3.5 w-3.5" />
              {uiText('BACK UP SETTINGS', lang, true)}
            </button>
          </div>
        </div>

        <nav className="mx-auto flex max-w-6xl gap-1 overflow-x-auto px-4 pb-2">
          {tabs.map((item) => {
            const Icon = item.icon;
            const active = tab === item.id;
            return (
              <button
                key={item.id}
                type="button"
                onClick={() => setTab(item.id)}
                className={`flex shrink-0 items-center gap-1.5 rounded-t border-b-2 px-3.5 py-2 font-display text-sm font-semibold tracking-[0.14em] transition ${
                  active
                    ? 'border-[#dbb057] bg-[#19140d] text-[#f5dfb0]'
                    : 'border-transparent text-[#8f8370] hover:bg-[#14100b] hover:text-[#dfd5c5]'
                }`}
              >
                <Icon className="h-3.5 w-3.5" />
                {uiText(item.label, lang, true)}
              </button>
            );
          })}
        </nav>
      </header>

      <main className="mx-auto max-w-6xl px-4 py-4">
        {tab === 'preview' && <BlastPreviewView blastSoundRand={options.blast_sound_rand} />}
        {tab === 'cheats' && (
          <div className="space-y-2">
            <div className="mb-4 flex items-center justify-between">
              <p className="text-xs text-[#9c907b]">
                Synced with Android C++ mod menu options (saved to <span className="font-mono-tech text-[#dbb057]">black.toml</span>).
              </p>
              <button
                type="button"
                onClick={restoreCheatsDefaults}
                className="flex items-center gap-1.5 rounded border border-[#32291c] bg-[#15110c] px-3 py-1.5 font-mono-tech text-[11px] tracking-wider text-[#cfc4b2] transition hover:border-[#dbb057] hover:text-[#dbb057]"
              >
                <RotateCcw className="h-3.5 w-3.5" />
                {uiText('RESTORE DEFAULTS', lang, true)}
              </button>
            </div>

            <Heading label="WEAPONS" lang={lang} />
            <Row
              label="INFINITE AMMO"
              value={options.infinite_ammo ? 'ON' : 'OFF'}
              onPrev={() => setOpt('infinite_ammo', !options.infinite_ammo)}
              onNext={() => setOpt('infinite_ammo', !options.infinite_ammo)}
              lang={lang}
            />
            <Row
              label="RAPID FIRE"
              value={options.rapid_fire <= 1 ? 'OFF' : `${options.rapid_fire}X`}
              onPrev={() => setOpt('rapid_fire', stepRange(options.rapid_fire, 1, 20, 1, -1))}
              onNext={() => setOpt('rapid_fire', stepRange(options.rapid_fire, 1, 20, 1, 1))}
              lang={lang}
              badge="UP TO 20X"
            />
            <Row
              label="EXPLOSIVE AUTO FIRE"
              value={options.explosive_auto ? 'ON' : 'OFF'}
              onPrev={() => setOpt('explosive_auto', !options.explosive_auto)}
              onNext={() => setOpt('explosive_auto', !options.explosive_auto)}
              lang={lang}
              badge="RPG / GRL / M203"
            />
            <Row
              label="EXPLOSIVE FIRE RATE"
              value={options.explosive_rpm === 600 ? '600 RPM (DEFAULT)' : `${options.explosive_rpm} RPM`}
              onPrev={() => setOpt('explosive_rpm', stepRange(options.explosive_rpm, 60, 1800, 60, -1))}
              onNext={() => setOpt('explosive_rpm', stepRange(options.explosive_rpm, 60, 1800, 60, 1))}
              disabled={!options.explosive_auto}
              lang={lang}
            />
            <Row
              label="EXPLOSIVE BULLETS"
              value={options.explosive_bullets ? 'ON' : 'OFF'}
              onPrev={() => setOpt('explosive_bullets', !options.explosive_bullets)}
              onNext={() => setOpt('explosive_bullets', !options.explosive_bullets)}
              lang={lang}
              badge="SPLASH"
            />
            <Row
              label="EXPLOSION TYPE"
              value={EXPLOSIVE_TYPES[options.explosive_type] ?? 'NORMAL'}
              onPrev={() => setOpt('explosive_type', stepRange(options.explosive_type, 0, 6, 1, -1))}
              onNext={() => setOpt('explosive_type', stepRange(options.explosive_type, 0, 6, 1, 1))}
              disabled={!options.explosive_bullets}
              lang={lang}
            />
            <Row
              label="BLAST RADIUS"
              value={`${options.explosive_radius} M`}
              onPrev={() => setOpt('explosive_radius', stepRange(options.explosive_radius, 2, 12, 1, -1))}
              onNext={() => setOpt('explosive_radius', stepRange(options.explosive_radius, 2, 12, 1, 1))}
              disabled={!options.explosive_bullets && !options.airstrike}
              lang={lang}
            />
            <Row
              label="BLAST SOUND RANDOM"
              value={
                options.blast_sound_rand === 0
                  ? 'OFF'
                  : options.blast_sound_rand === 80
                    ? '80% (DEFAULT)'
                    : `${options.blast_sound_rand}%`
              }
              onPrev={() => setOpt('blast_sound_rand', stepRange(options.blast_sound_rand, 0, 100, 10, -1))}
              onNext={() => setOpt('blast_sound_rand', stepRange(options.blast_sound_rand, 0, 100, 10, 1))}
              lang={lang}
              badge="SFX"
            />
            <Row
              label="AIR STRIKE (PISTOL)"
              value={options.airstrike ? 'ON' : 'OFF'}
              onPrev={() => setOpt('airstrike', !options.airstrike)}
              onNext={() => setOpt('airstrike', !options.airstrike)}
              lang={lang}
              badge="PST"
            />
            <Row
              label="BOMBER (PISTOL)"
              value={options.bomber ? 'ON' : 'OFF'}
              onPrev={() => setOpt('bomber', !options.bomber)}
              onNext={() => setOpt('bomber', !options.bomber)}
              lang={lang}
              badge="NEW"
            />
            <Row
              label="ICBM (GLOCK)"
              value={options.icbm ? 'ON' : 'OFF'}
              onPrev={() => setOpt('icbm', !options.icbm)}
              onNext={() => setOpt('icbm', !options.icbm)}
              lang={lang}
              badge="GK1"
            />
            <Row
              label="ICBM RADIUS"
              value={`${options.icbm_radius} M`}
              onPrev={() => setOpt('icbm_radius', stepRange(options.icbm_radius, 10, 80, 5, -1))}
              onNext={() => setOpt('icbm_radius', stepRange(options.icbm_radius, 10, 80, 5, 1))}
              disabled={!options.icbm}
              lang={lang}
            />
            <Row
              label="ICBM ROCKETS"
              value={`${options.icbm_count}`}
              onPrev={() => setOpt('icbm_count', stepRange(options.icbm_count, 10, 60, 5, -1))}
              onNext={() => setOpt('icbm_count', stepRange(options.icbm_count, 10, 60, 5, 1))}
              disabled={!options.icbm}
              lang={lang}
            />
            <Row
              label="ICBM EXPLOSION TYPE"
              value={EXPLOSIVE_TYPES[options.icbm_type] ?? 'RPG'}
              onPrev={() => setOpt('icbm_type', stepRange(options.icbm_type, 0, 6, 1, -1))}
              onNext={() => setOpt('icbm_type', stepRange(options.icbm_type, 0, 6, 1, 1))}
              disabled={!options.icbm}
              lang={lang}
            />
            <Row
              label="NO RECOIL"
              value={options.no_recoil ? 'ON' : 'OFF'}
              onPrev={() => setOpt('no_recoil', !options.no_recoil)}
              onNext={() => setOpt('no_recoil', !options.no_recoil)}
              lang={lang}
            />

            <Heading label="GRENADES" lang={lang} />
            <Row
              label="INFINITE GRENADES"
              value={options.infinite_grenades ? 'ON' : 'OFF'}
              onPrev={() => setOpt('infinite_grenades', !options.infinite_grenades)}
              onNext={() => setOpt('infinite_grenades', !options.infinite_grenades)}
              lang={lang}
            />
            <Row
              label="NO GRENADE COOLDOWN"
              value={options.grenade_no_cooldown ? 'ON' : 'OFF'}
              onPrev={() => setOpt('grenade_no_cooldown', !options.grenade_no_cooldown)}
              onNext={() => setOpt('grenade_no_cooldown', !options.grenade_no_cooldown)}
              lang={lang}
              badge="HOLD SPAM"
            />
            <Row
              label="GRENADE COUNT"
              value={`${options.grenade_count}`}
              onPrev={() => setOpt('grenade_count', stepRange(options.grenade_count, 1, 10, 1, -1))}
              onNext={() => setOpt('grenade_count', stepRange(options.grenade_count, 1, 10, 1, 1))}
              lang={lang}
            />

            <Heading label="PLAYER" lang={lang} />
            <Row
              label="GOD MODE"
              value={options.god_mode ? 'ON' : 'OFF'}
              onPrev={() => setOpt('god_mode', !options.god_mode)}
              onNext={() => setOpt('god_mode', !options.god_mode)}
              lang={lang}
            />
            <Row
              label="INFINITE MEDKITS"
              value={options.infinite_medkits ? 'ON' : 'OFF'}
              onPrev={() => setOpt('infinite_medkits', !options.infinite_medkits)}
              onNext={() => setOpt('infinite_medkits', !options.infinite_medkits)}
              lang={lang}
            />
            <Row
              label="ONE-HIT KILL"
              value={options.one_hit_kill ? 'ON' : 'OFF'}
              onPrev={() => setOpt('one_hit_kill', !options.one_hit_kill)}
              onNext={() => setOpt('one_hit_kill', !options.one_hit_kill)}
              lang={lang}
            />
            <Row
              label="SPEED BOOST"
              value={options.speed_boost === 100 ? '100% (DEFAULT)' : `${options.speed_boost}%`}
              onPrev={() => setOpt('speed_boost', stepRange(options.speed_boost, 100, 400, 25, -1))}
              onNext={() => setOpt('speed_boost', stepRange(options.speed_boost, 100, 400, 25, 1))}
              lang={lang}
              badge="NEW"
            />

            <Heading label="AIM" lang={lang} />
            <Row
              label="AIM ASSIST"
              value={AIM_ASSIST_LEVELS[options.aim_assist] ?? 'OFF'}
              onPrev={() => setOpt('aim_assist', stepRange(options.aim_assist, 0, 3, 1, -1))}
              onNext={() => setOpt('aim_assist', stepRange(options.aim_assist, 0, 3, 1, 1))}
              lang={lang}
            />
            <Row
              label="AIMBOT (WHILE AIMING IN)"
              value={options.aimbot ? 'ON' : 'OFF'}
              onPrev={() => setOpt('aimbot', !options.aimbot)}
              onNext={() => setOpt('aimbot', !options.aimbot)}
              lang={lang}
            />
            <Row
              label="AIMBOT (HEADSHOT)"
              value={options.aimbot_headshot ? 'ON' : 'OFF'}
              onPrev={() => setOpt('aimbot_headshot', !options.aimbot_headshot)}
              onNext={() => setOpt('aimbot_headshot', !options.aimbot_headshot)}
              lang={lang}
              badge="HEAD"
            />

            <Heading label="ESP" lang={lang} />
            <Row
              label="ESP LINES"
              value={options.esp ? 'ON' : 'OFF'}
              onPrev={() => setOpt('esp', !options.esp)}
              onNext={() => setOpt('esp', !options.esp)}
              lang={lang}
            />
            <Row
              label="ESP BOX"
              value={options.esp_box ? 'ON' : 'OFF'}
              onPrev={() => setOpt('esp_box', !options.esp_box)}
              onNext={() => setOpt('esp_box', !options.esp_box)}
              lang={lang}
            />
            <Row
              label="ESP LINE SIZE"
              value={ESP_SIZES[options.esp_size] ?? 'MEDIUM'}
              onPrev={() => setOpt('esp_size', stepRange(options.esp_size, 0, 2, 1, -1))}
              onNext={() => setOpt('esp_size', stepRange(options.esp_size, 0, 2, 1, 1))}
              disabled={!options.esp && !options.esp_box}
              lang={lang}
            />
            <Row
              label="ENEMY HEALTH BAR"
              value={ENEMY_BAR_MODES[options.enemy_bars] ?? 'OFF'}
              onPrev={() => setOpt('enemy_bars', stepRange(options.enemy_bars, 0, 2, 1, -1))}
              onNext={() => setOpt('enemy_bars', stepRange(options.enemy_bars, 0, 2, 1, 1))}
              lang={lang}
            />

            <Heading label="GAME" lang={lang} />
            <Row
              label="REALISTIC RAGDOLL & PHYSICS"
              value={PHYSICS_MODES[options.realistic_physics] ?? 'OFF'}
              onPrev={() => setOpt('realistic_physics', stepRange(options.realistic_physics, 0, 2, 1, -1))}
              onNext={() => setOpt('realistic_physics', stepRange(options.realistic_physics, 0, 2, 1, 1))}
              lang={lang}
              badge="NEW"
            />
            <Row
              label="REALISTIC DESTRUCTION"
              value={options.realistic_destruction ? 'ON' : 'OFF'}
              onPrev={() => setOpt('realistic_destruction', !options.realistic_destruction)}
              onNext={() => setOpt('realistic_destruction', !options.realistic_destruction)}
              lang={lang}
              badge="NEW"
            />
            <Row
              label="EXPLOSIVE CONSTRUCTION"
              value={options.explosive_construction ? 'ON' : 'OFF'}
              onPrev={() => setOpt('explosive_construction', !options.explosive_construction)}
              onNext={() => setOpt('explosive_construction', !options.explosive_construction)}
              lang={lang}
              badge="NEW"
            />
            <Row
              label="GAME SPEED"
              value={options.game_speed === 100 ? '100% (DEFAULT)' : `${options.game_speed}%`}
              onPrev={() => setOpt('game_speed', stepRange(options.game_speed, 25, 200, 25, -1))}
              onNext={() => setOpt('game_speed', stepRange(options.game_speed, 25, 200, 25, 1))}
              lang={lang}
            />
            <Row
              label="UNLOCK ALL MISSIONS"
              value={options.unlock_levels ? 'ON' : 'OFF'}
              onPrev={() => setOpt('unlock_levels', !options.unlock_levels)}
              onNext={() => setOpt('unlock_levels', !options.unlock_levels)}
              lang={lang}
            />
            <Row
              label="UNLOCK BLACK OPS"
              value={options.unlock_black_ops ? 'ON' : 'OFF'}
              onPrev={() => setOpt('unlock_black_ops', !options.unlock_black_ops)}
              onNext={() => setOpt('unlock_black_ops', !options.unlock_black_ops)}
              lang={lang}
            />

            <Heading label="SPAWNER" lang={lang} />
            <Row
              label="SPAWN ITEM"
              value={(['OIL BARREL', 'FUEL TANK', 'CAR', 'TRUCK (TIVLIZ)', 'FUEL', 'RPG', 'NORMAL'] as const)[options.spawner_item] ?? 'OIL BARREL'}
              onPrev={() => setOpt('spawner_item', stepRange(options.spawner_item, 0, 6, 1, -1))}
              onNext={() => setOpt('spawner_item', stepRange(options.spawner_item, 0, 6, 1, 1))}
              lang={lang}
              badge="NEW"
            />
            <Row
              label="SPAWN MODE"
              value={(['AUTO', 'PROP ONLY', 'BLAST ONLY'] as const)[options.spawner_mode] ?? 'AUTO'}
              onPrev={() => setOpt('spawner_mode', stepRange(options.spawner_mode, 0, 2, 1, -1))}
              onNext={() => setOpt('spawner_mode', stepRange(options.spawner_mode, 0, 2, 1, 1))}
              lang={lang}
              badge="NEW"
            />
          </div>
        )}

        {tab === 'weapons' && (
          <div className="grid gap-6 lg:grid-cols-[320px_1fr]">
            <div className="space-y-4 rounded border border-[#251f16] bg-[#120f0b] p-4">
              <div>
                <label className="mb-1.5 block font-display text-xs tracking-[0.16em] text-[#dbb057]">
                  ACTIVE MISSION
                </label>
                <select
                  value={weapons.levelName}
                  onChange={(e) => setWeapons((p) => ({ ...p, levelName: e.target.value }))}
                  className="w-full rounded border border-[#32291c] bg-[#0b0906] px-2.5 py-2 text-xs text-[#ece3d2] focus:border-[#dbb057] focus:outline-none"
                >
                  {LEVELS.map((lv) => (
                    <option key={lv} value={lv}>
                      {lv}
                    </option>
                  ))}
                </select>
              </div>

              <div className="space-y-2">
                {([0, 1] as const).map((slot) => {
                  const type = slot === 0 ? weapons.slot0 : weapons.slot1;
                  const w = WEAPON_LIST.find((x) => x.type === type);
                  const active = weapons.activeSlot === slot;
                  return (
                    <button
                      key={slot}
                      type="button"
                      onClick={() => setWeapons((p) => ({ ...p, activeSlot: slot }))}
                      className={`w-full rounded border px-3 py-2.5 text-left transition ${
                        active
                          ? 'border-[#dbb057] bg-[#21190d]'
                          : 'border-[#2a2318] bg-[#0c0a07] hover:border-[#493b25]'
                      }`}
                    >
                      <div className="font-mono-tech text-[10px] tracking-widest text-[#9d907a]">
                        SLOT {slot + 1} {active ? '· IN HAND' : ''}
                      </div>
                      <div className="mt-0.5 text-sm font-semibold text-[#f3e5c7]">
                        {w ? `${w.label} (${w.code})` : 'Empty'}
                      </div>
                    </button>
                  );
                })}
              </div>

              <div className="grid grid-cols-2 gap-2">
                <button
                  type="button"
                  onClick={() =>
                    setWeapons((p) => ({ ...p, ammoReserve: p.maxAmmo, status: 'Ammunition full' }))
                  }
                  className="rounded border border-[#3a3020] bg-[#1a150e] px-2.5 py-2 font-mono-tech text-[11px] font-medium text-[#dbb057] hover:border-[#dbb057]"
                >
                  {uiText('FILL AMMUNITION', lang, true)}
                </button>
                <button
                  type="button"
                  onClick={() =>
                    setWeapons((p) => ({
                      ...p,
                      medkits: p.maxMedkits,
                      status: `Medkits filled (${p.maxMedkits}/${p.maxMedkits})`,
                    }))
                  }
                  className="rounded border border-[#3a3020] bg-[#1a150e] px-2.5 py-2 font-mono-tech text-[11px] font-medium text-[#dbb057] hover:border-[#dbb057]"
                >
                  {uiText('FILL MEDKITS', lang, true)}
                </button>
              </div>
              <button
                type="button"
                onClick={toggleSuppressor}
                className="w-full rounded border border-[#3a3020] bg-[#1a150e] px-3 py-2 font-mono-tech text-[11px] font-medium text-[#e6e0d6] hover:border-[#dbb057]"
              >
                {uiText('TOGGLE SUPPRESSOR', lang, true)}
              </button>

              <div className="rounded border border-[#241e15] bg-[#0b0906] px-3 py-2 font-mono-tech text-xs text-[#b9ab94]">
                AMMO: {weapons.ammoReserve}/{weapons.maxAmmo} · MEDKITS: {weapons.medkits}/{weapons.maxMedkits}
                {weapons.status && <div className="mt-1 text-[#dbb057]">{weapons.status}</div>}
              </div>
            </div>

            <div className="grid gap-2 sm:grid-cols-2 lg:grid-cols-3">
              {WEAPON_LIST.map((w) => {
                const held = weapons.slot0 === w.type || weapons.slot1 === w.type;
                const explosive = w.code === 'RPG' || w.code === 'GRL' || w.code === 'BNS';
                return (
                  <button
                    key={w.code}
                    type="button"
                    onClick={() => giveWeapon(w.type)}
                    className={`flex flex-col justify-between rounded border px-3.5 py-3 text-left transition ${
                      held
                        ? 'border-[#dbb057] bg-[#21190c]'
                        : 'border-[#262016] bg-[#120f0b] hover:border-[#514229]'
                    }`}
                  >
                    <div className="flex items-start justify-between gap-2">
                      <span className="text-sm font-semibold text-[#f0e5ce]">{w.label}</span>
                      <span className="font-mono-tech text-[10px] text-[#9e917a]">{w.code}</span>
                    </div>
                    <div className="mt-2 flex flex-wrap gap-1.5 font-mono-tech text-[10px]">
                      <span className="rounded bg-[#1a150e] px-1.5 py-0.5 text-[#c8b99d]">
                        CLIP {w.clipSize}
                      </span>
                      {w.suppressorSupported && (
                        <span className="rounded bg-[#172219] px-1.5 py-0.5 text-[#7ec285]">
                          SUPPRESSOR
                        </span>
                      )}
                      {explosive && (
                        <span className="rounded bg-[#2b1d12] px-1.5 py-0.5 text-[#e69853]">
                          EXPLOSIVE
                        </span>
                      )}
                    </div>
                  </button>
                );
              })}
            </div>
          </div>
        )}

        {tab === 'touch' && (
          <div className="space-y-4">
            <div className="grid gap-3 md:grid-cols-2">
              <Row
                label="CONTROLS LAYOUT"
                value={layout.preset.toUpperCase()}
                onPrev={() => {
                  const presets: TouchPresetId[] = ['default', 'three', 'four'];
                  const next = stepArray(presets, layout.preset === 'custom' ? 'default' : layout.preset, -1);
                  if (next !== 'custom') setLayout((p) => ({ ...p, preset: next, controls: cloneControls(TOUCH_PRESETS[next]) }));
                }}
                onNext={() => {
                  const presets: TouchPresetId[] = ['default', 'three', 'four'];
                  const next = stepArray(presets, layout.preset === 'custom' ? 'default' : layout.preset, 1);
                  if (next !== 'custom') setLayout((p) => ({ ...p, preset: next, controls: cloneControls(TOUCH_PRESETS[next]) }));
                }}
                lang={lang}
              />
              <Row
                label="BUTTON STYLE"
                value={layout.skin.toUpperCase()}
                onPrev={() =>
                  setLayout((p) => ({
                    ...p,
                    skin: stepArray(['classic', 'xbox', 'clean'] as TouchSkinId[], p.skin, -1),
                  }))
                }
                onNext={() =>
                  setLayout((p) => ({
                    ...p,
                    skin: stepArray(['classic', 'xbox', 'clean'] as TouchSkinId[], p.skin, 1),
                  }))
                }
                lang={lang}
              />
              <Row
                label="CONTROLS OPACITY"
                value={`${Math.round(layout.opacity * 100)}%`}
                onPrev={() =>
                  setLayout((p) => ({ ...p, opacity: Math.max(0.2, +(p.opacity - 0.1).toFixed(2)) }))
                }
                onNext={() =>
                  setLayout((p) => ({ ...p, opacity: Math.min(1, +(p.opacity + 0.1).toFixed(2)) }))
                }
                lang={lang}
              />
              <Row
                label="GYROSCOPE"
                value={GYRO_MODES[android.gyro] ?? 'OFF'}
                onPrev={() =>
                  setAndroid((p) => ({ ...p, gyro: stepRange(p.gyro, 0, 2, 1, -1) }))
                }
                onNext={() =>
                  setAndroid((p) => ({ ...p, gyro: stepRange(p.gyro, 0, 2, 1, 1) }))
                }
                lang={lang}
              />
            </div>

            <div className="rounded border border-[#2a2319] bg-[#120f0b] p-3">
              <div className="mb-2 flex flex-wrap items-center justify-between gap-2 text-xs text-[#a59983]">
                <span>Drag any control to reposition. Selected: <strong className="text-[#dbb057]">{selectedMeta?.label ?? selectedControl}</strong></span>
                <div className="flex items-center gap-2">
                  {selectedPlace && (
                    <>
                      <button
                        type="button"
                        onClick={() =>
                          setLayout((p) => ({
                            ...p,
                            preset: 'custom',
                            controls: {
                              ...p.controls,
                              [selectedControl]: {
                                ...selectedPlace,
                                r: Math.max(0.025, +(selectedPlace.r - 0.008).toFixed(3)),
                              },
                            },
                          }))
                        }
                        className="rounded border border-[#32291c] bg-[#1a150e] px-2.5 py-1 font-mono-tech text-xs hover:border-[#dbb057]"
                      >
                        -
                      </button>
                      <button
                        type="button"
                        onClick={() =>
                          setLayout((p) => ({
                            ...p,
                            preset: 'custom',
                            controls: {
                              ...p.controls,
                              [selectedControl]: {
                                ...selectedPlace,
                                r: Math.min(0.2, +(selectedPlace.r + 0.008).toFixed(3)),
                              },
                            },
                          }))
                        }
                        className="rounded border border-[#32291c] bg-[#1a150e] px-2.5 py-1 font-mono-tech text-xs hover:border-[#dbb057]"
                      >
                        +
                      </button>
                      <button
                        type="button"
                        onClick={() =>
                          setLayout((p) => ({
                            ...p,
                            preset: 'custom',
                            controls: {
                              ...p.controls,
                              [selectedControl]: {
                                ...selectedPlace,
                                hidden: !selectedPlace.hidden,
                              },
                            },
                          }))
                        }
                        className="flex items-center gap-1 rounded border border-[#32291c] bg-[#1a150e] px-2.5 py-1 font-mono-tech text-xs hover:border-[#dbb057]"
                      >
                        {selectedPlace.hidden ? <Eye className="h-3.5 w-3.5" /> : <EyeOff className="h-3.5 w-3.5" />}
                        {selectedPlace.hidden ? uiText('SHOW', lang, true) : uiText('HIDE', lang, true)}
                      </button>
                    </>
                  )}
                  <button
                    type="button"
                    onClick={() => setLayout(defaultLayoutSettings())}
                    className="rounded border border-[#32291c] bg-[#1a150e] px-2.5 py-1 font-mono-tech text-xs text-[#cfc4b2] hover:border-[#dbb057]"
                  >
                    {uiText('RESET', lang, true)}
                  </button>
                </div>
              </div>

              <div
                ref={stageRef}
                onPointerMove={handleStagePointerMove}
                onPointerUp={() => {
                  draggingRef.current = null;
                }}
                onPointerLeave={() => {
                  draggingRef.current = null;
                }}
                className="relative aspect-[16/9] w-full overflow-hidden rounded border border-[#322819] bg-[radial-gradient(circle_at_center,#1b1710_0%,#080705_100%)] select-none"
              >
                {TOUCH_CONTROLS_META.map((meta) => {
                  const place = layout.controls[meta.id];
                  if (!place) return null;
                  const sizePct = place.r * 200 * layout.scale;
                  const selected = meta.id === selectedControl;
                  return (
                    <button
                      key={meta.id}
                      type="button"
                      onPointerDown={(e) => {
                        e.currentTarget.setPointerCapture(e.pointerId);
                        setSelectedControl(meta.id);
                        draggingRef.current = meta.id;
                      }}
                      style={{
                        left: `${place.x * 100}%`,
                        top: `${place.y * 100}%`,
                        width: `${Math.max(4, sizePct)}%`,
                        aspectRatio: '1 / 1',
                        opacity: place.hidden ? 0.25 : layout.opacity,
                        transform: 'translate(-50%, -50%)',
                      }}
                      className={`absolute flex items-center justify-center rounded-full border text-[9px] font-semibold tracking-wider uppercase transition-colors ${
                        selected
                          ? 'border-[#dbb057] bg-[#dbb057]/25 text-[#fff0c6]'
                          : 'border-[#7c6d53]/70 bg-[#1a1610]/70 text-[#d8ceb9]'
                      }`}
                    >
                      <span className="truncate px-1">{meta.label}</span>
                    </button>
                  );
                })}
              </div>
            </div>
          </div>
        )}

        {tab === 'graphics' && (
          <div className="space-y-2">
            <Heading label="DISPLAY" lang={lang} />
            <Row
              label="RENDER RESOLUTION"
              value={`${options.render_percent}%`}
              onPrev={() => setOpt('render_percent', stepRange(options.render_percent, 20, 200, 5, -1))}
              onNext={() => setOpt('render_percent', stepRange(options.render_percent, 20, 200, 5, 1))}
              disabled={options.dynamic_resolution}
              lang={lang}
            />
            <Row
              label="FIELD OF VIEW"
              value={options.fov === 70 ? '70 (DEFAULT)' : `${options.fov}`}
              onPrev={() => setOpt('fov', stepRange(options.fov, 45, 140, 1, -1))}
              onNext={() => setOpt('fov', stepRange(options.fov, 45, 140, 1, 1))}
              lang={lang}
            />
            <Row
              label="VIEWMODEL FIELD OF VIEW"
              value={options.viewmodel_fov === 70 ? '70 (DEFAULT)' : `${options.viewmodel_fov}`}
              onPrev={() => setOpt('viewmodel_fov', stepRange(options.viewmodel_fov, 45, 140, 1, -1))}
              onNext={() => setOpt('viewmodel_fov', stepRange(options.viewmodel_fov, 45, 140, 1, 1))}
              lang={lang}
            />
            <Row
              label="FMV SCALE"
              value={FMV_NAMES[FMV_VALUES.indexOf(options.fmv_scale as 0 | 1)] ?? 'FILL'}
              onPrev={() => setOpt('fmv_scale', stepArray(FMV_VALUES, options.fmv_scale as 0 | 1, -1))}
              onNext={() => setOpt('fmv_scale', stepArray(FMV_VALUES, options.fmv_scale as 0 | 1, 1))}
              lang={lang}
            />
            <Row
              label="SCREEN FILTER"
              value={FILTER_NAMES[options.screen_filter] ?? 'OFF'}
              onPrev={() =>
                setOpt('screen_filter', stepArray(FILTER_VALUES, options.screen_filter as (typeof FILTER_VALUES)[number], -1))
              }
              onNext={() =>
                setOpt('screen_filter', stepArray(FILTER_VALUES, options.screen_filter as (typeof FILTER_VALUES)[number], 1))
              }
              lang={lang}
            />

            <Heading label="PERFORMANCE" lang={lang} />
            <Row
              label="VERTICAL SYNC"
              value={options.vsync ? 'ON' : 'OFF'}
              onPrev={() => setOpt('vsync', !options.vsync)}
              onNext={() => setOpt('vsync', !options.vsync)}
              lang={lang}
            />
            <Row
              label="MAX FRAME RATE"
              value={
                options.fps_cap === 0
                  ? 'UNLIMITED'
                  : options.fps_cap === 1
                    ? 'REFRESH RATE'
                    : `${options.fps_cap}`
              }
              onPrev={() =>
                setOpt('fps_cap', stepArray(FPS_CAPS, options.fps_cap as (typeof FPS_CAPS)[number], -1))
              }
              onNext={() =>
                setOpt('fps_cap', stepArray(FPS_CAPS, options.fps_cap as (typeof FPS_CAPS)[number], 1))
              }
              lang={lang}
            />
            <Row
              label="FPS COUNTER"
              value={options.fps_counter ? 'ON' : 'OFF'}
              onPrev={() => setOpt('fps_counter', !options.fps_counter)}
              onNext={() => setOpt('fps_counter', !options.fps_counter)}
              lang={lang}
            />
            <Row
              label="DYNAMIC RESOLUTION"
              value={options.dynamic_resolution ? 'ON' : 'OFF'}
              onPrev={() => setOpt('dynamic_resolution', !options.dynamic_resolution)}
              onNext={() => setOpt('dynamic_resolution', !options.dynamic_resolution)}
              lang={lang}
            />
            <Row
              label="TARGET FRAME RATE"
              value={`${options.dynamic_target_fps} FPS`}
              onPrev={() =>
                setOpt(
                  'dynamic_target_fps',
                  stepArray(DYNAMIC_TARGETS, options.dynamic_target_fps as (typeof DYNAMIC_TARGETS)[number], -1)
                )
              }
              onNext={() =>
                setOpt(
                  'dynamic_target_fps',
                  stepArray(DYNAMIC_TARGETS, options.dynamic_target_fps as (typeof DYNAMIC_TARGETS)[number], 1)
                )
              }
              disabled={!options.dynamic_resolution}
              lang={lang}
            />

            <Heading label="QUALITY" lang={lang} />
            <Row
              label="ANISOTROPIC FILTERING"
              value={ANISO_NAMES[Math.max(0, ANISO_VALUES.indexOf(options.aniso as (typeof ANISO_VALUES)[number]))]}
              onPrev={() => setOpt('aniso', stepArray(ANISO_VALUES, options.aniso as (typeof ANISO_VALUES)[number], -1))}
              onNext={() => setOpt('aniso', stepArray(ANISO_VALUES, options.aniso as (typeof ANISO_VALUES)[number], 1))}
              lang={lang}
            />
            <Row
              label="DRAW DISTANCE"
              value={
                DISTANCE_NAMES[
                  Math.max(0, DISTANCE_VALUES.indexOf(options.draw_distance as (typeof DISTANCE_VALUES)[number]))
                ]
              }
              onPrev={() =>
                setOpt(
                  'draw_distance',
                  stepArray(DISTANCE_VALUES, options.draw_distance as (typeof DISTANCE_VALUES)[number], -1)
                )
              }
              onNext={() =>
                setOpt(
                  'draw_distance',
                  stepArray(DISTANCE_VALUES, options.draw_distance as (typeof DISTANCE_VALUES)[number], 1)
                )
              }
              lang={lang}
            />
            <Row
              label="RELOAD BLUR"
              value={options.reload_blur ? 'ON' : 'OFF'}
              onPrev={() => setOpt('reload_blur', !options.reload_blur)}
              onNext={() => setOpt('reload_blur', !options.reload_blur)}
              lang={lang}
            />
            <Row
              label="BLOOM"
              value={options.bloom ? 'ON' : 'OFF'}
              onPrev={() => setOpt('bloom', !options.bloom)}
              onNext={() => setOpt('bloom', !options.bloom)}
              lang={lang}
            />
            <Row
              label="FOG"
              value={options.fog ? 'ON' : 'OFF'}
              onPrev={() => setOpt('fog', !options.fog)}
              onNext={() => setOpt('fog', !options.fog)}
              lang={lang}
            />
            <Row
              label="ANTI-ALIASING"
              value={AA_NAMES[options.anti_aliasing] ?? 'OFF'}
              onPrev={() =>
                setOpt('anti_aliasing', stepArray(AA_VALUES, options.anti_aliasing as (typeof AA_VALUES)[number], -1))
              }
              onNext={() =>
                setOpt('anti_aliasing', stepArray(AA_VALUES, options.anti_aliasing as (typeof AA_VALUES)[number], 1))
              }
              lang={lang}
            />
            <Row
              label="HDR"
              value={options.hdr ? 'ON' : 'OFF'}
              onPrev={() => setOpt('hdr', !options.hdr)}
              onNext={() => setOpt('hdr', !options.hdr)}
              lang={lang}
            />
          </div>
        )}

        {tab === 'general' && (
          <div className="space-y-6">
            <div className="space-y-2">
              <Row
                label="LANGUAGE"
                value={LANGUAGE_NAMES[options.language]}
                onPrev={() => setOpt('language', stepArray(LANGUAGES, options.language, -1))}
                onNext={() => setOpt('language', stepArray(LANGUAGES, options.language, 1))}
                lang={lang}
              />
              <Row
                label="SKIP INTROS"
                value={options.skip_intros ? 'ON' : 'OFF'}
                onPrev={() => setOpt('skip_intros', !options.skip_intros)}
                onNext={() => setOpt('skip_intros', !options.skip_intros)}
                lang={lang}
              />
              <Row
                label="AUDIO OUTPUT"
                value={AUDIO_NAMES[options.audio_output] ?? 'AUTOMATIC'}
                onPrev={() =>
                  setOpt('audio_output', stepArray(AUDIO_VALUES, options.audio_output as (typeof AUDIO_VALUES)[number], -1))
                }
                onNext={() =>
                  setOpt('audio_output', stepArray(AUDIO_VALUES, options.audio_output as (typeof AUDIO_VALUES)[number], 1))
                }
                lang={lang}
              />
            </div>

            <div className="grid gap-4 md:grid-cols-3">
              <div className="rounded border border-[#251f16] bg-[#120f0b] p-4">
                <h3 className="font-display text-sm font-semibold tracking-[0.14em] text-[#dbb057]">
                  {uiText('SETTINGS BACKUP', lang, true)}
                </h3>
                <p className="mt-1 text-xs text-[#9d917c]">
                  Export or restore <span className="font-mono-tech">black.toml</span>,{' '}
                  <span className="font-mono-tech">android.toml</span>, and{' '}
                  <span className="font-mono-tech">layout.toml</span> as a zip.
                </p>
                <div className="mt-3 flex gap-2">
                  <button
                    type="button"
                    onClick={handleExportZip}
                    className="flex flex-1 items-center justify-center gap-1.5 rounded border border-[#dbb057]/60 bg-[#261e11] px-2.5 py-2 font-mono-tech text-[11px] font-medium text-[#f2d692] hover:bg-[#342816]"
                  >
                    <Download className="h-3.5 w-3.5" />
                    EXPORT
                  </button>
                  <button
                    type="button"
                    onClick={() => backupInputRef.current?.click()}
                    className="flex flex-1 items-center justify-center gap-1.5 rounded border border-[#3a3020] bg-[#18140e] px-2.5 py-2 font-mono-tech text-[11px] font-medium text-[#e6e0d6] hover:border-[#dbb057]"
                  >
                    <Upload className="h-3.5 w-3.5" />
                    IMPORT
                  </button>
                  <input
                    ref={backupInputRef}
                    type="file"
                    accept=".zip"
                    className="hidden"
                    onChange={(e) => {
                      const f = e.target.files?.[0];
                      if (f) handleImportZip(f);
                      e.target.value = '';
                    }}
                  />
                </div>
              </div>

              <div className="rounded border border-[#251f16] bg-[#120f0b] p-4">
                <h3 className="font-display text-sm font-semibold tracking-[0.14em] text-[#dbb057]">
                  ISO VALIDATOR (XDVDFS)
                </h3>
                <p className="mt-1 text-xs text-[#9d917c]">
                  Verify an Xbox disc image locally in your browser without uploading.
                </p>
                <button
                  type="button"
                  onClick={() => isoInputRef.current?.click()}
                  className="mt-3 flex w-full items-center justify-center gap-1.5 rounded border border-[#3a3020] bg-[#18140e] px-3 py-2 font-mono-tech text-[11px] font-medium text-[#e6e0d6] hover:border-[#dbb057]"
                >
                  <FileCheck2 className="h-3.5 w-3.5" />
                  SELECT .ISO FILE
                </button>
                <input
                  ref={isoInputRef}
                  type="file"
                  accept=".iso"
                  className="hidden"
                  onChange={(e) => {
                    const f = e.target.files?.[0];
                    if (f) handleIsoCheck(f);
                    e.target.value = '';
                  }}
                />
                {isoResult && (
                  <p
                    className={`mt-2 text-xs ${
                      isoResult.valid ? 'text-[#7ec285]' : 'text-[#e07a67]'
                    }`}
                  >
                    {isoResult.message}
                  </p>
                )}
              </div>

              <div className="rounded border border-[#251f16] bg-[#120f0b] p-4">
                <h3 className="font-display text-sm font-semibold tracking-[0.14em] text-[#dbb057]">
                  {uiText('UPDATES', lang, true)}
                </h3>
                <p className="mt-1 text-xs text-[#9d917c]">
                  Check upstream GitHub releases against v{INSTALLED_VERSION}.
                </p>
                <button
                  type="button"
                  disabled={updateInfo.checking}
                  onClick={handleUpdateCheck}
                  className="mt-3 flex w-full items-center justify-center gap-1.5 rounded border border-[#3a3020] bg-[#18140e] px-3 py-2 font-mono-tech text-[11px] font-medium text-[#e6e0d6] hover:border-[#dbb057] disabled:opacity-50"
                >
                  <RefreshCw className={`h-3.5 w-3.5 ${updateInfo.checking ? 'animate-spin' : ''}`} />
                  {uiText('CHECK FOR UPDATES', lang, true)}
                </button>
                {updateInfo.message && (
                  <p className="mt-2 text-xs text-[#c7baa3]">{updateInfo.message}</p>
                )}
              </div>
            </div>
          </div>
        )}

        {tab === 'effects' && (
          <div className="space-y-2">
            <div className="mb-3 flex items-center justify-between">
              <p className="text-xs text-[#9c907b]">
                Toggle individual engine visual effects or pick a preset quality tier.
              </p>
              <button
                type="button"
                onClick={restoreEffectsDefaults}
                className="flex items-center gap-1.5 rounded border border-[#32291c] bg-[#15110c] px-3 py-1.5 font-mono-tech text-[11px] tracking-wider text-[#cfc4b2] transition hover:border-[#dbb057] hover:text-[#dbb057]"
              >
                <RotateCcw className="h-3.5 w-3.5" />
                {uiText('RESTORE DEFAULTS', lang, true)}
              </button>
            </div>
            <Row
              label="EFFECTS QUALITY"
              value={effectQuality}
              onPrev={() => {
                const idx = EFFECT_QUALITIES.indexOf(effectQuality === 'CUSTOM' ? 'HIGH' : effectQuality);
                const next = EFFECT_QUALITIES[(idx - 1 + EFFECT_QUALITIES.length) % EFFECT_QUALITIES.length];
                setOpt('effects_off', getEffectsOffForQuality(next));
              }}
              onNext={() => {
                const idx = EFFECT_QUALITIES.indexOf(effectQuality === 'CUSTOM' ? 'LOWEST' : effectQuality);
                const next = EFFECT_QUALITIES[(idx + 1) % EFFECT_QUALITIES.length];
                setOpt('effects_off', getEffectsOffForQuality(next));
              }}
              lang={lang}
            />
            <Heading label="EFFECTS" lang={lang} />
            <div className="grid gap-2 md:grid-cols-2">
              {EFFECT_LABELS.map((label, idx) => {
                const bit = 1 << idx;
                const on = (options.effects_off & bit) === 0;
                return (
                  <Row
                    key={label}
                    label={label}
                    value={on ? 'ON' : 'OFF'}
                    onPrev={() => setOpt('effects_off', options.effects_off ^ bit)}
                    onNext={() => setOpt('effects_off', options.effects_off ^ bit)}
                    lang={lang}
                  />
                );
              })}
            </div>
          </div>
        )}
      </main>

      {toast && (
        <div className="fixed right-4 bottom-4 z-50 rounded border border-[#dbb057]/70 bg-[#1a140c] px-4 py-2 font-mono-tech text-xs text-[#f4dfb0] shadow-lg">
          {toast}
        </div>
      )}
    </div>
  );
}
