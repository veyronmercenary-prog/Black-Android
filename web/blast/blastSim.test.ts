import { describe, it } from 'node:test';
import assert from 'node:assert/strict';
import {
  BLAST_PRESETS,
  TEST_WEAPONS,
  applyWallWeaponHit,
  buildBlastRenderData,
  createBlastSim,
  selectSpritesWithinBudget,
  spawnBlastFx,
  spawnBuildingBreach,
  spawnFuelWarningFx,
  tickBlastFx,
} from './blastSim';

describe('blastSim physics and visual invariants', () => {
  it('keeps sprite-sheet fireballs strictly upright (rot === 0), compact/round, and fades naturally over ~7-11.5s', () => {
    const sim = createBlastSim(42);
    spawnBlastFx(sim, [0, 0.2, 0], 7.5, 2, 1.0, [0, 1, 0], 0);

    const earlyFrames: number[] = [];
    // Phase 1 (~0..1.1s): brisk progression across fireball frames
    for (let step = 0; step < 22; step++) {
      tickBlastFx(sim, 0.05);
      const batch = buildBlastRenderData(sim);
      const sheets = batch.sprites.filter((s) => s.role === 0);
      assert.ok(sheets.length > 0, `expected active sheet sprites at step ${step}`);
      for (const s of sheets) {
        assert.equal(s.rot, 0, 'upright sprite sheets must never spin');
        assert.ok(s.frame >= 0 && s.frame <= 238, `frame ${s.frame} out of [0..238]`);
        earlyFrames.push(s.frame);
      }
    }
    const minF = Math.min(...earlyFrames);
    const maxF = Math.max(...earlyFrames);
    assert.ok(maxF - minF > 60, `expected significant UV frame progression in first 1.1s, got ${minF}..${maxF}`);

    // Advance to ~4.0s (past smoke deceleration endpoint ~3.4s) and verify settled frame + compact round footprint
    for (let step = 0; step < 58; step++) tickBlastFx(sim, 0.05);
    const midBatch = buildBlastRenderData(sim);
    const frozenMain = midBatch.sprites.filter((s) => s.role === 0 && s.tint[0] > 0.4);
    assert.ok(frozenMain.length > 0, 'expected active upright smoke sheet sprites around 4.0s');
    const maxMidFrame = Math.max(...frozenMain.map((s) => s.frame));
    assert.ok(maxMidFrame >= 228, `expected decelerated smoke to settle at end frame (~228..238), got ${maxMidFrame}`);
    for (const s of frozenMain) {
      assert.ok(s.tint[0] >= 0.70, `smoke tint should remain bright and not over-darkened, got ${s.tint[0]}`);
      const radialDist = Math.hypot(s.pos[0], s.pos[2]);
      assert.ok(radialDist < 5.5, `fireball lobes should remain clustered/round, got radialDist=${radialDist}`);
    }

    // Advance past 12s total: Fuel preset (9.2s) should have cleanly faded out instead of dragging for 30+ seconds
    for (let step = 0; step < 160; step++) tickBlastFx(sim, 0.05);
    const lateBatch = buildBlastRenderData(sim);
    const lateSheets = lateBatch.sprites.filter((s) => s.role === 0);
    assert.equal(lateSheets.length, 0, 'expected Fuel plume to finish fading cleanly before 12s');
  });

  it('produces zero crater roles and exports all 6 modern VFX roles cleanly (including role 5 debris trail)', () => {
    const sim = createBlastSim(1337);
    spawnBlastFx(sim, [0, 0.2, 0], 11.0, 3, 1.1, [0, 1, 0], 0);
    for (let i = 0; i < 6; i++) tickBlastFx(sim, 0.03);
    const batch = buildBlastRenderData(sim);
    const roles = new Set(batch.sprites.map((s) => s.role));
    assert.ok(roles.has(0), 'missing upright blast_sheet role');
    assert.ok(roles.has(1), 'missing PBR curl smoke role');
    assert.ok(roles.has(2), 'missing HDR optical flash role');
    assert.ok(roles.has(3), 'missing shockwave ring role');
    assert.ok(roles.has(4), 'missing molten sparks/embers role');
    assert.ok(roles.has(5), 'missing dedicated debris trail ribbon role');
    assert.ok(batch.lights.length >= 1, 'expected live dynamic blast light');
  });

  it('keeps debris trail wakes continuous (~0.34m spacing) with randomized puff rotations under heavy multi-blast stress', () => {
    const sim = createBlastSim(2027);
    // Saturate scene with multiple blasts first, then trigger building breach with heavy debris
    spawnBlastFx(sim, [-4, 0.2, 0], 10.5, 3, 1.1, [0, 1, 0], 0);
    spawnBlastFx(sim, [4, 0.2, 0], 10.5, 4, 1.1, [0, 1, 0], 0);
    spawnBuildingBreach(sim, [0, 2.2, -5.5], [0, 0, 1], 9.5, 28, 0);

    for (let step = 0; step < 12; step++) tickBlastFx(sim, 0.035);
    const batch = buildBlastRenderData(sim);
    const trails = batch.sprites.filter((s) => s.role === 5);
    assert.ok(trails.length >= 40, `expected dense continuous debris trails under heavy blast stress, got ${trails.length}`);
    const distinctRots = new Set(trails.map((t) => Math.round(t.rot * 10)));
    assert.ok(distinctRots.size >= 15, `expected chaotic randomized rotations on role 5 smoke puffs, got ${distinctRots.size}`);
  });

  it('differentiates presets 1..6 across jet range, secondary bursts, and spark counts', () => {
    const stats = BLAST_PRESETS.map((meta) => {
      const sim = createBlastSim(777);
      spawnBlastFx(sim, [0, 0.2, 0], meta.defaultRadius, meta.id, 1.0, [0, 1, 0], 0);
      const bursts = sim.bursts.length;
      const initialJets = sim.jets.length;
      const initialSparks = sim.sprites.filter((s) => s.role === 4).length;
      for (let i = 0; i < 40; i++) tickBlastFx(sim, 0.025);
      const maxSpriteDist = Math.max(
        ...sim.sprites.map((s) => Math.hypot(s.pos[0], s.pos[2])),
      );
      return { id: meta.id, bursts, initialJets, initialSparks, maxSpriteDist };
    });

    const rpg = stats.find((s) => s.id === 1)!;
    const tank = stats.find((s) => s.id === 3)!;
    const truck = stats.find((s) => s.id === 4)!;

    assert.equal(rpg.bursts, 0);
    assert.ok(tank.bursts >= 2, 'fuel tank must schedule secondary bursts');
    assert.ok(truck.bursts >= 3, 'truck tivliz must schedule rolling bursts');
    assert.ok(truck.initialSparks > rpg.initialSparks, 'truck should emit more sparks than RPG');
    assert.ok(tank.maxSpriteDist > 12, `expected long-range tendrils >12m, got ${tank.maxSpriteDist}`);
  });

  it('accumulates damage on fuel-conduit wall: Stage 1 sparks, Stage 2 flame leak, then full breach', () => {
    const sim = createBlastSim(99);
    const pistol = TEST_WEAPONS.find((w) => w.id === 'pistol')!;
    const hitPos: [number, number, number] = [0, 2.2, -3.5];
    const normal: [number, number, number] = [0, 0, 1];

    const first = applyWallWeaponHit(sim, hitPos, normal, pistol, 0);
    assert.equal(first.destroyed, false);
    assert.equal(first.stage, 0);

    let reached1 = false;
    let reached2 = false;
    let finalRes = first;
    for (let i = 0; i < 20; i++) {
      finalRes = applyWallWeaponHit(sim, hitPos, normal, pistol, 0);
      if (finalRes.stage === 1) reached1 = true;
      if (finalRes.stage === 2) reached2 = true;
      if (finalRes.destroyed) break;
    }

    assert.ok(reached1, 'expected Stage 1 spark/vapor warning before collapse');
    assert.ok(reached2, 'expected Stage 2 pressurized flame leak before collapse');
    assert.equal(finalRes.destroyed, true);

    tickBlastFx(sim, 0.02);
    const batch = buildBlastRenderData(sim);
    const kinds = new Set(batch.debris.map((d) => d.kind));
    assert.ok(kinds.has(0), 'expected concrete slab rubble');
    assert.ok(kinds.has(1), 'expected structural steel girder rubble');
    assert.ok(kinds.has(3), 'expected fractured masonry rubble');
  });

  it('separates Realistic Destruction crumbling (no mega-blast) from Explosive Construction blasts', () => {
    const sim = createBlastSim(123);
    const rifle = TEST_WEAPONS.find((w) => w.id === 'rifle')!;
    const hitPos: [number, number, number] = [0, 2.2, -3.5];
    const normal: [number, number, number] = [0, 0, 1];

    let res = { stage: 0, destroyed: false, hpPct: 100 };
    for (let i = 0; i < 20; i++) {
      res = applyWallWeaponHit(sim, hitPos, normal, rifle, 0, false);
      if (res.destroyed) break;
    }
    assert.equal(res.destroyed, true);
    tickBlastFx(sim, 0.02);
    const batch = buildBlastRenderData(sim);
    assert.ok(batch.debris.length >= 24, `expected heavy flying rubble on Realistic Destruction, got ${batch.debris.length}`);
    assert.equal(batch.sprites.filter((s) => s.role === 2).length, 0, 'Realistic Destruction crumble must not spawn forced explosion flash');
    assert.equal(batch.lights.length, 0, 'Realistic Destruction crumble must not spawn forced mega-blast light');
  });

  it('emits pressurized sheet flame jets only in Stage 2 of SpawnFuelWarningFx', () => {
    const s1 = createBlastSim(5);
    spawnFuelWarningFx(s1, [0, 2, 0], [0, 0, 1], 1);
    assert.equal(s1.sprites.filter((s) => s.role === 0).length, 0);

    const s2 = createBlastSim(5);
    spawnFuelWarningFx(s2, [0, 2, 0], [0, 0, 1], 2);
    assert.ok(s2.sprites.filter((s) => s.role === 0).length >= 2);
  });

  it('keeps ALL overlapping explosions main fireballs (role === 0) alive under heavy multi-blast load', () => {
    const sim = createBlastSim(2028);
    spawnBlastFx(sim, [-8, 0.25, 0], 11.0, 3, 1.15, [0, 1, 0], 0);
    for (let i = 0; i < 8; i++) tickBlastFx(sim, 0.05);
    spawnBlastFx(sim, [0, 0.25, 0], 10.5, 4, 1.15, [0, 1, 0], 0);
    for (let i = 0; i < 8; i++) tickBlastFx(sim, 0.05);
    spawnBlastFx(sim, [8, 0.25, 0], 11.0, 3, 1.15, [0, 1, 0], 0);
    for (let i = 0; i < 16; i++) tickBlastFx(sim, 0.05);

    const batch = buildBlastRenderData(sim, [0, 4.5, 18], [0, -0.15, -1]);
    const hasMainNear = (cx: number) =>
      batch.sprites.some((s) => s.role === 0 && Math.abs(s.pos[0] - cx) < 3.0 && s.alpha > 0.2);

    assert.ok(hasMainNear(-8), 'blast 1 main fireball at x=-8 must stay alive after blasts 2 and 3');
    assert.ok(hasMainNear(0), 'blast 2 main fireball at x=0 must stay alive after blast 3');
    assert.ok(hasMainNear(8), 'blast 3 main fireball at x=8 must stay alive');

    // Even under strict software-GL budget (260), selectSpritesWithinBudget must preserve role=0 from BOTH earlier and later blasts
    const capped = selectSpritesWithinBudget(batch.sprites, 260);
    assert.ok(capped.length <= 260);
    assert.ok(capped.some((s) => s.role === 0 && Math.abs(s.pos[0] - -8) < 3.0), 'capped budget dropped blast 1 main fireball');
    assert.ok(capped.some((s) => s.role === 0 && Math.abs(s.pos[0] - 8) < 3.0), 'capped budget dropped blast 3 main fireball');
  });

  it('spawns lingering fire and rising smoke burn sites after an explosive structural breach', () => {
    const sim = createBlastSim(3030);
    const rpg = TEST_WEAPONS.find((w) => w.id === 'rpg')!;
    const hitPos: [number, number, number] = [0, 2.0, -5.65];
    const normal: [number, number, number] = [0, 0, 1];

    const r1 = applyWallWeaponHit(sim, hitPos, normal, rpg, 0, true);
    assert.equal(r1.destroyed, false);
    const r2 = applyWallWeaponHit(sim, hitPos, normal, rpg, 0, true);
    assert.equal(r2.destroyed, true);

    assert.ok(sim.burnSites.length >= 2, `expected lingering burn sites after explosive breach, got ${sim.burnSites.length}`);
    assert.ok(sim.debris.every((d) => (d.kind as number) !== 4), 'removed steel collapse must not emit kind=4 beams');

    // Clear initial blast burst particles, then advance time so burn sites emit fresh fire & smoke
    sim.sprites.length = 0;
    for (let i = 0; i < 40; i++) tickBlastFx(sim, 0.05);
    const fireCount = sim.sprites.filter((s) => s.role === 0).length;
    const smokeCount = sim.sprites.filter((s) => s.role === 1).length;
    assert.ok(fireCount >= 3, `expected lingering flame sprites after explosive breach, got ${fireCount}`);
    assert.ok(smokeCount >= 3, `expected rising smoke sprites after explosive breach, got ${smokeCount}`);
  });

  it('uses dark gunpowder soot and blast dust tints on debris trails and emits strong wide ground flash lights', () => {
    const sim = createBlastSim(4040);
    spawnBlastFx(sim, [0, 0.2, 0], 11.0, 3, 1.0, [0, 1, 0], 0);
    const earlyBatch = buildBlastRenderData(sim);
    assert.ok(earlyBatch.lights.length >= 1, 'expected flash light immediately at detonation frame 0');
    assert.ok(earlyBatch.lights[0].intensity >= 2.8, `expected instant frame-0 flash >= 2.8, got ${earlyBatch.lights[0].intensity}`);
    tickBlastFx(sim, 0.02);
    const peakBatch = buildBlastRenderData(sim);
    const mainLight = peakBatch.lights[0];
    assert.ok(mainLight.intensity >= 3.5, `expected strong peak ground flash light >= 3.5, got ${mainLight.intensity}`);
    assert.ok(mainLight.radius >= 18.0, `expected wide ground flash radius >= 18m, got ${mainLight.radius}`);

    for (let i = 0; i < 10; i++) tickBlastFx(sim, 0.035);
    const trailBatch = buildBlastRenderData(sim);
    const trails = trailBatch.sprites.filter((s) => s.role === 5);
    assert.ok(trails.length >= 15, `expected active role 5 debris trail puffs, got ${trails.length}`);
    let sumLum = 0;
    const distinctShades = new Set<string>();
    for (const t of trails) {
      const lum = (t.tint[0] + t.tint[1] + t.tint[2]) / 3;
      sumLum += lum;
      distinctShades.add(`${t.tint[0].toFixed(2)},${t.tint[1].toFixed(2)},${t.tint[2].toFixed(2)}`);
    }
    const avgLum = sumLum / trails.length;
    assert.ok(avgLum <= 0.42, `expected dark gunpowder dust/soot average tint <= 0.42, got ${avgLum.toFixed(3)}`);
    assert.ok(distinctShades.size >= 5, `expected varied soot/cordite/dust shades, got ${distinctShades.size}`);
  });

  it('matches bursting smoke tendrils (role === 1) to Black dark oily soot-charcoal tone', () => {
    const sim = createBlastSim(5050);
    spawnBlastFx(sim, [0, 0.2, 0], 11.0, 3, 1.0, [0, 1, 0], 0);
    // Advance past hot root phase so tendrils emit outer sweeping soot smoke puffs
    for (let i = 0; i < 32; i++) tickBlastFx(sim, 0.035);
    const batch = buildBlastRenderData(sim);
    const tendrilSmoke = batch.sprites.filter((s) => s.role === 1);
    assert.ok(tendrilSmoke.length >= 20, `expected sweeping role 1 smoke tendril puffs, got ${tendrilSmoke.length}`);
    let sumLum = 0;
    for (const s of tendrilSmoke) {
      sumLum += (s.tint[0] + s.tint[1] + s.tint[2]) / 3;
    }
    const avgLum = sumLum / tendrilSmoke.length;
    assert.ok(avgLum <= 0.34, `expected dark Black-style soot tendril avg tint <= 0.34, got ${avgLum.toFixed(3)}`);
  });
});


