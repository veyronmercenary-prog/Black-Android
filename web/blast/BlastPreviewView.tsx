import { useCallback, useEffect, useRef, useState } from 'react';
import {
  ChevronDown,
  ChevronUp,
  Crosshair,
  Eye,
  EyeOff,
  Flame,
  Pause,
  Play,
  RotateCcw,
  StepForward,
  Trash2,
  Volume2,
  VolumeX,
} from 'lucide-react';
import {
  BLAST_PRESETS,
  TEST_WEAPONS,
  applyWallWeaponHit,
  clearBlastFx,
  createBlastSim,
  resetWallState,
  spawnBlastFx,
  type BlastPresetId,
  type BlastSimState,
} from './blastSim';
import {
  BlastPreviewCanvas,
  type EnvLightingMode,
  type InteractionMode,
} from './BlastPreviewCanvas';
import { blastAudioWeb } from './blastAudioWeb';

export interface BlastPreviewViewProps {
  blastSoundRand: number;
}

export function BlastPreviewView({ blastSoundRand }: BlastPreviewViewProps) {
  const simRef = useRef<BlastSimState>(createBlastSim(0x517cc1b7));
  const [preset, setPreset] = useState<BlastPresetId>(3); // Start on Fuel Tank showcase
  const [lighting, setLighting] = useState<EnvLightingMode>('night');
  const [interactionMode, setInteractionMode] = useState<InteractionMode>('detonate');
  const [explosiveWall, setExplosiveWall] = useState<boolean>(true);
  const [weaponId, setWeaponId] = useState<string>('pistol');
  const [paused, setPaused] = useState(false);
  const [timeScale, setTimeScale] = useState<number>(1.0);
  const [muted, setMuted] = useState(false);
  const [hudHidden, setHudHidden] = useState(false);
  const [dockCollapsed, setDockCollapsed] = useState(false);
  const [stepSignal, setStepSignal] = useState(0);
  const [stats, setStats] = useState({
    sprites: 0,
    debris: 0,
    lights: 0,
    wallHpPct: 100,
    wallStage: 0,
    wallDestroyed: false,
    fps: 60,
    clipLabel: 'READY',
  });

  const activeMeta = BLAST_PRESETS.find((p) => p.id === preset) ?? BLAST_PRESETS[2];
  const activeWeapon = TEST_WEAPONS.find((w) => w.id === weaponId) ?? TEST_WEAPONS[0];

  useEffect(() => {
    blastAudioWeb.setSoundRand(blastSoundRand);
  }, [blastSoundRand]);

  const triggerCenterDetonation = useCallback(
    (overridePreset?: BlastPresetId) => {
      void blastAudioWeb.unlockAndPreload();
      const targetPreset = overridePreset ?? preset;
      const meta = BLAST_PRESETS.find((p) => p.id === targetPreset) ?? activeMeta;
      const jitterX = (Math.random() - 0.5) * 1.4;
      const jitterZ = (Math.random() - 0.5) * 1.4;
      spawnBlastFx(
        simRef.current,
        [jitterX, 0.25, -0.5 + jitterZ],
        meta.defaultRadius,
        targetPreset,
        1.1,
        [0, 1, 0],
        0,
      );
      if (paused) setPaused(false);
    },
    [activeMeta, paused, preset],
  );

  const triggerTargetShot = useCallback(() => {
    void blastAudioWeb.unlockAndPreload();
    const res = applyWallWeaponHit(
      simRef.current,
      [(Math.random() - 0.5) * 1.6, 2.0 + (Math.random() - 0.5) * 0.6, -5.65],
      [0, 0, 1],
      activeWeapon,
      0,
      explosiveWall,
    );
    blastAudioWeb.playImpactSpark(res.stage);
    if (paused) setPaused(false);
  }, [activeWeapon, explosiveWall, paused]);

  const handleResetScene = useCallback(() => {
    clearBlastFx(simRef.current);
    resetWallState(simRef.current);
    setPaused(false);
  }, []);

  const handleClearFx = useCallback(() => {
    clearBlastFx(simRef.current);
  }, []);

  // Auto-trigger an opening showcase detonation briefly after mount so first view is immediately alive
  useEffect(() => {
    const t = window.setTimeout(() => {
      spawnBlastFx(simRef.current, [0, 0.25, -0.8], 11.0, 3, 1.12, [0, 1, 0], 0);
    }, 180);
    return () => window.clearTimeout(t);
  }, []);

  // Spacebar triggers detonation cleanly
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (e.target instanceof HTMLInputElement || e.target instanceof HTMLSelectElement) return;
      if (e.code === 'Space') {
        e.preventDefault();
        if (interactionMode === 'shoot') triggerTargetShot();
        else triggerCenterDetonation();
      }
    };
    window.addEventListener('keydown', onKey);
    return () => window.removeEventListener('keydown', onKey);
  }, [interactionMode, triggerCenterDetonation, triggerTargetShot]);

  const toggleMute = () => {
    const next = !muted;
    setMuted(next);
    blastAudioWeb.setMuted(next);
    if (!next) void blastAudioWeb.unlockAndPreload();
  };

  const targetStatusText = stats.wallDestroyed
    ? (explosiveWall ? 'BREACHED · BURNING' : 'WALL CRUMBLED')
    : !explosiveWall
      ? `CONCRETE (${stats.wallHpPct}%)`
      : stats.wallStage === 2
        ? `LEAKING FLAME (${stats.wallHpPct}%)`
        : stats.wallStage === 1
          ? `SPARKING CONDUIT (${stats.wallHpPct}%)`
          : `INTACT (${stats.wallHpPct}%)`;

  const anyDamaged = stats.wallStage > 0 || stats.wallDestroyed;

  return (
    <section
      aria-label="Explosion 3D Preview"
      data-testid="blast-preview-root"
      data-preset={preset}
      data-lighting={lighting}
      data-mode={interactionMode}
      data-paused={paused ? 'true' : 'false'}
      data-wall-stage={stats.wallStage}
      data-wall-destroyed={stats.wallDestroyed ? 'true' : 'false'}
      className="relative h-[calc(100dvh-136px)] min-h-[500px] w-full overflow-hidden rounded-lg border border-[#2d2417] bg-[#07070a]"
    >
      <BlastPreviewCanvas
        simRef={simRef}
        preset={preset}
        radius={activeMeta.defaultRadius}
        lighting={lighting}
        interactionMode={interactionMode}
        explosiveWall={explosiveWall}
        weapon={activeWeapon}
        paused={paused}
        timeScale={timeScale}
        onSimUpdate={setStats}
        stepSignal={stepSignal}
      />

      {/* Minimal Top Bar — Solid dark tactical framing, ZERO backdrop-blur over WebGL */}
      {!hudHidden && (
        <div className="pointer-events-none absolute top-2.5 right-2.5 left-2.5 flex flex-wrap items-start justify-between gap-2">
          <div className="pointer-events-auto flex flex-wrap items-center gap-2 rounded border border-[#322819] bg-[#110e0a]/92 px-2.5 py-1">
            <span className="font-display text-xs font-bold tracking-[0.14em] text-[#dbb057]">
              {activeMeta.label.toUpperCase()}
            </span>
            <span className="font-mono-tech text-[10px] text-[#afa38e] sm:text-[11px]">
              {activeMeta.defaultRadius.toFixed(1)}M · {stats.sprites} VFX · {stats.debris} RUBBLE
            </span>
            {interactionMode === 'shoot' && (
              <span
                className={`rounded px-1.5 py-0.5 font-mono-tech text-[10px] font-semibold ${
                  stats.wallDestroyed
                    ? 'bg-[#3b1512] text-[#ff8b78]'
                    : stats.wallStage >= 2
                      ? 'bg-[#3a2010] text-[#ffb55a]'
                      : 'bg-[#1f1a12] text-[#e6d5b1]'
                }`}
              >
                {targetStatusText}
              </span>
            )}
          </div>

          <div className="pointer-events-auto flex items-center gap-1.5">
            {(stats.sprites > 0 || stats.debris > 0) && (
              <button
                type="button"
                onClick={handleClearFx}
                aria-label="Clear smoke and particles"
                className="flex items-center gap-1 rounded border border-[#322819] bg-[#110e0a]/92 px-2 py-1 font-mono-tech text-[10px] text-[#c4b8a2] transition hover:border-[#dbb057] hover:text-[#dbb057] sm:text-[11px]"
              >
                <Trash2 className="h-3.5 w-3.5" />
                CLEAR FX
              </button>
            )}
            {anyDamaged && (
              <button
                type="button"
                onClick={handleResetScene}
                className="flex items-center gap-1 rounded border border-[#322819] bg-[#110e0a]/92 px-2 py-1 font-mono-tech text-[10px] text-[#e4d7be] transition hover:border-[#dbb057] hover:text-[#dbb057] sm:text-[11px]"
              >
                <RotateCcw className="h-3.5 w-3.5" />
                RESET SCENE
              </button>
            )}
            <button
              type="button"
              onClick={toggleMute}
              aria-label={muted ? 'Unmute blast audio' : 'Mute blast audio'}
              className="flex items-center gap-1 rounded border border-[#322819] bg-[#110e0a]/92 px-2 py-1 font-mono-tech text-[11px] text-[#e4d7be] transition hover:border-[#dbb057]"
            >
              {muted ? <VolumeX className="h-3.5 w-3.5 text-[#c86a5a]" /> : <Volume2 className="h-3.5 w-3.5 text-[#dbb057]" />}
              <span className="hidden sm:inline">{muted ? 'MUTED' : stats.clipLabel}</span>
            </button>
            <button
              type="button"
              onClick={() => setHudHidden(true)}
              aria-label="Hide overlay HUD"
              className="flex items-center gap-1 rounded border border-[#322819] bg-[#110e0a]/92 px-2 py-1 font-mono-tech text-[11px] text-[#afa38e] transition hover:border-[#dbb057] hover:text-[#f0e3c6]"
            >
              <EyeOff className="h-3.5 w-3.5" />
            </button>
          </div>
        </div>
      )}

      {hudHidden && (
        <button
          type="button"
          onClick={() => setHudHidden(false)}
          aria-label="Show overlay HUD"
          className="absolute top-3 right-3 flex items-center gap-1.5 rounded border border-[#322819] bg-[#110e0a]/92 px-2.5 py-1.5 font-mono-tech text-[11px] text-[#dbb057] hover:border-[#dbb057]"
        >
          <Eye className="h-3.5 w-3.5" />
          HUD
        </button>
      )}

      {/* Collapsible Bottom Control Dock — Leaves central blast arena completely open */}
      {!hudHidden && (
        <div className="pointer-events-none absolute right-2 bottom-2 left-2 flex flex-col items-center sm:right-3 sm:bottom-3 sm:left-3">
          <div className="pointer-events-auto max-h-[46vh] w-full max-w-5xl overflow-y-auto rounded-md border border-[#352b1b] bg-[#100d09]/95 px-2.5 py-2 shadow-2xl sm:px-3 sm:py-2.5">
            <div className="flex flex-wrap items-center justify-between gap-1.5 sm:gap-2">
              <div className="flex flex-wrap items-center gap-1.5">
                {interactionMode === 'shoot' ? (
                  <button
                    type="button"
                    onClick={triggerTargetShot}
                    className="flex items-center gap-1.5 rounded border border-[#e08b3b] bg-[#4a260f] px-3 py-1 font-display text-xs font-bold tracking-[0.14em] text-[#ffe0bd] transition hover:bg-[#5f3114] sm:px-3.5 sm:py-1.5 sm:text-sm"
                  >
                    <Crosshair className="h-3.5 w-3.5 sm:h-4 sm:w-4" />
                    SHOOT WALL
                  </button>
                ) : (
                  <button
                    type="button"
                    onClick={() => triggerCenterDetonation()}
                    className="flex items-center gap-1.5 rounded border border-[#dbb057] bg-[#3b2c12] px-3 py-1 font-display text-xs font-bold tracking-[0.14em] text-[#fff0c9] transition hover:bg-[#4e3a17] sm:px-3.5 sm:py-1.5 sm:text-sm"
                  >
                    <Flame className="h-3.5 w-3.5 text-[#ffab40] sm:h-4 sm:w-4" />
                    DETONATE
                  </button>
                )}

                <div className="hidden h-5 w-px bg-[#2b2216] sm:block" />

                {/* Presets 1..6 */}
                <div className="flex flex-wrap items-center gap-1" role="group" aria-label="Explosion Presets">
                  {BLAST_PRESETS.map((item) => {
                    const active = item.id === preset;
                    return (
                      <button
                        key={item.id}
                        type="button"
                        onClick={() => {
                          setPreset(item.id);
                          setInteractionMode('detonate');
                          triggerCenterDetonation(item.id);
                        }}
                        className={`rounded border px-1.5 py-0.5 font-mono-tech text-[10px] font-medium tracking-wider transition sm:px-2 sm:py-1 sm:text-[11px] ${
                          active
                            ? 'border-[#dbb057] bg-[#2a200f] text-[#ffe7af]'
                            : 'border-[#2c2317] bg-[#16120c] text-[#b4a792] hover:border-[#6a5430] hover:text-[#eee3cd]'
                        }`}
                      >
                        {item.id} {item.code}
                      </button>
                    );
                  })}
                </div>
              </div>

              <div className="flex items-center gap-1.5">
                <button
                  type="button"
                  onClick={() => setInteractionMode((m) => (m === 'detonate' ? 'shoot' : 'detonate'))}
                  className={`rounded border px-2 py-0.5 font-mono-tech text-[10px] tracking-wider transition sm:px-2.5 sm:py-1 sm:text-[11px] ${
                    interactionMode === 'shoot'
                      ? 'border-[#e08b3b] bg-[#331b0d] text-[#ffd4a6]'
                      : 'border-[#322819] bg-[#16120c] text-[#c4b8a2] hover:border-[#dbb057]'
                  }`}
                >
                  {interactionMode === 'shoot' ? 'MODE: SHOOT' : 'MODE: CLICK BLAST'}
                </button>
                <button
                  type="button"
                  onClick={() => setDockCollapsed((c) => !c)}
                  aria-label={dockCollapsed ? 'Expand controls' : 'Collapse controls'}
                  className="flex h-6 w-6 items-center justify-center rounded border border-[#322819] bg-[#16120c] text-[#b4a792] hover:border-[#dbb057] hover:text-[#dbb057] sm:h-7 sm:w-7"
                >
                  {dockCollapsed ? <ChevronUp className="h-4 w-4" /> : <ChevronDown className="h-4 w-4" />}
                </button>
              </div>
            </div>

            {!dockCollapsed && (
              <div className="mt-1.5 flex flex-wrap items-center justify-between gap-1.5 border-t border-[#241d13] pt-1.5 text-[10px] sm:mt-2 sm:gap-2 sm:pt-2 sm:text-[11px]">
                <div className="flex flex-wrap items-center gap-1.5 sm:gap-2">
                  {/* Playback controls */}
                  <div className="flex items-center gap-1">
                    <button
                      type="button"
                      onClick={() => setPaused((p) => !p)}
                      aria-label={paused ? 'Play simulation' : 'Pause simulation'}
                      className="flex items-center gap-1 rounded border border-[#322819] bg-[#17130d] px-2 py-0.5 font-mono-tech text-[#e6dac3] hover:border-[#dbb057] sm:py-1"
                    >
                      {paused ? <Play className="h-3 w-3 text-[#dbb057]" /> : <Pause className="h-3 w-3" />}
                      {paused ? 'PLAY' : 'PAUSE'}
                    </button>
                    {paused && (
                      <button
                        type="button"
                        onClick={() => setStepSignal((n) => n + 1)}
                        aria-label="Step one frame"
                        className="flex items-center gap-1 rounded border border-[#322819] bg-[#17130d] px-2 py-0.5 font-mono-tech text-[#dbb057] hover:border-[#dbb057] sm:py-1"
                      >
                        <StepForward className="h-3 w-3" />
                        STEP
                      </button>
                    )}
                  </div>

                  {/* Slow-Mo / Time scale */}
                  <div className="flex items-center gap-1" role="group" aria-label="Time Scale">
                    {[0.25, 0.5, 1.0].map((s) => (
                      <button
                        key={s}
                        type="button"
                        onClick={() => setTimeScale(s)}
                        className={`rounded border px-1.5 py-0.5 font-mono-tech sm:px-2 ${
                          timeScale === s
                            ? 'border-[#dbb057] bg-[#2a200f] text-[#ffe7af]'
                            : 'border-[#2c2317] bg-[#16120c] text-[#9b8f7a] hover:text-[#e2d5bc]'
                        }`}
                      >
                        {s}x
                      </button>
                    ))}
                  </div>

                  {/* Environment lighting */}
                  <div className="flex items-center gap-1" role="group" aria-label="Environment Lighting">
                    {(['night', 'dusk', 'day'] as const).map((mode) => (
                      <button
                        key={mode}
                        type="button"
                        onClick={() => setLighting(mode)}
                        className={`rounded border px-1.5 py-0.5 font-mono-tech uppercase sm:px-2 ${
                          lighting === mode
                            ? 'border-[#dbb057] bg-[#2a200f] text-[#ffe7af]'
                            : 'border-[#2c2317] bg-[#16120c] text-[#9b8f7a] hover:text-[#e2d5bc]'
                        }`}
                      >
                        {mode}
                      </button>
                    ))}
                  </div>
                </div>

                <div className="flex flex-wrap items-center gap-2">
                  {interactionMode === 'shoot' && (
                    <>
                      <div className="flex items-center gap-1" role="group" aria-label="Wall Destruction Mode">
                        <button
                          type="button"
                          onClick={() => setExplosiveWall(false)}
                          className={`rounded border px-1.5 py-0.5 font-mono-tech sm:px-2 ${
                            !explosiveWall
                              ? 'border-[#dbb057] bg-[#2a200f] text-[#ffe7af]'
                              : 'border-[#2c2317] bg-[#16120c] text-[#9b8f7a] hover:text-[#e2d5bc]'
                          }`}
                        >
                          DESTRUCT
                        </button>
                        <button
                          type="button"
                          onClick={() => setExplosiveWall(true)}
                          className={`rounded border px-1.5 py-0.5 font-mono-tech sm:px-2 ${
                            explosiveWall
                              ? 'border-[#e08b3b] bg-[#3b1d0d] text-[#ffd4a6]'
                              : 'border-[#2c2317] bg-[#16120c] text-[#9b8f7a] hover:text-[#e2d5bc]'
                          }`}
                        >
                          EXP CONST
                        </button>
                      </div>
                      <label className="flex items-center gap-1.5 font-mono-tech text-[#b4a792]">
                        <span>WEAPON</span>
                        <select
                          value={weaponId}
                          onChange={(e) => setWeaponId(e.target.value)}
                          className="rounded border border-[#322819] bg-[#16120c] px-2 py-0.5 font-mono-tech text-[10px] text-[#f0e3c6] focus:border-[#dbb057] focus:outline-none sm:text-[11px]"
                        >
                          {TEST_WEAPONS.map((w) => (
                            <option key={w.id} value={w.id}>
                              {w.label} ({w.damage} DMG)
                            </option>
                          ))}
                        </select>
                      </label>
                    </>
                  )}
                  <span className="hidden font-mono-tech text-[10px] text-[#847864] lg:inline">
                    {activeMeta.summary} · Drag to orbit · Click target or Space
                  </span>
                </div>
              </div>
            )}
          </div>
        </div>
      )}
    </section>
  );
}
