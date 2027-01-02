#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 6.

Solves all three remaining mysteries in one pass:
  1. Explosion DAMAGE callback (0x001CDA10) + spatial query (0x000CC1F0)
     so SpawnExplosion deals real engine damage, ragdoll, and destruction.
  2. Explosion VFX dictionary lookup (0x00017FC0), FX spawner (0x0015F180),
     and every EX_*/EXP*/FX_* hash across ALL sections (not just .text pushes).
  3. Static prop array owner (the `ebp` struct holding [ebp+0x30] explosive
     props, count [ebp+0x6C]) + prop explosion handler (0x001E1790),
     prop hit handler (0x001E1520), dynamic creator (0x001DDEF0),
     and transform updater (0x00012450).
"""

from __future__ import annotations

import os
import struct
import sys

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

RANGES = [
    ("Blast damage handler sub_001CD7A0", 0x001CD7A0, 0x001CDA10, 180),
    ("Destructible trigger sub_0014A3B0", 0x0014A3B0, 0x0014A520, 110),
    ("Destructible caller 0x0014D067", 0x0014D020, 0x0014D0B0, 45),
    ("RPG projectile explode sub_001E34C0", 0x001E34C0, 0x001E3620, 100),
    ("GRL projectile explode sub_001E36A0", 0x001E36A0, 0x001E37B0, 90),
    ("Soldier bullet hit tail (0x001E7620)", 0x001E7620, 0x001E7730, 80),
    ("Prop/building explode handler (0x001E1790)", 0x001E1790, 0x001E1860, 70),
    ("Dynamic creator sub_001DDD90", 0x001DDD90, 0x001DDF00, 90),
]


def decode_b40(key: int) -> str | None:
    if key == 0 or key >= 40 ** 12:
        return None
    chars = []
    v = key
    for _ in range(12):
        chars.append(ALPHABET[v % 40])
        v //= 40
    return "".join(reversed(chars)).rstrip(" ")


def is_clean_b40(s: str | None) -> bool:
    if not s or len(s) < 3:
        return False
    return all(c in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_ -" for c in s) and s[0].isalpha()


class Xbe:
    def __init__(self, path: str) -> None:
        with open(path, "rb") as f:
            self.data = f.read()
        self.base_addr = struct.unpack_from("<I", self.data, 0x104)[0]
        num = struct.unpack_from("<I", self.data, 0x11C)[0]
        hdr_va = struct.unpack_from("<I", self.data, 0x120)[0]
        self.sections = []
        hdr_off = hdr_va - self.base_addr
        for i in range(num):
            flags, vaddr, vsize, raddr, rsize, name_va = struct.unpack_from(
                "<IIIIII", self.data, hdr_off + i * 56
            )
            no = name_va - self.base_addr
            end = self.data.find(b"\x00", no, no + 32)
            name = self.data[no:end].decode("ascii", errors="ignore")
            self.sections.append((name, flags, vaddr, vsize, raddr, rsize))

    def read_va(self, va: int, size: int) -> bytes:
        for _, _, vaddr, _, raddr, rsize in self.sections:
            if vaddr <= va < vaddr + rsize:
                off = raddr + (va - vaddr)
                return self.data[off : min(len(self.data), off + size)]
        return b""

    def section_bytes(self, name_match: str) -> tuple[int, bytes] | None:
        for name, _, vaddr, _, raddr, rsize in self.sections:
            if name.lower() == name_match.lower():
                return vaddr, self.data[raddr : raddr + rsize]
        return None

    def find_callers(self, target_va: int) -> list[int]:
        sec = self.section_bytes(".text")
        if not sec:
            return []
        vaddr, raw = sec
        callers = []
        idx = 0
        while True:
            idx = raw.find(b"\xe8", idx)
            if idx == -1 or idx + 5 > len(raw):
                break
            rel = struct.unpack_from("<i", raw, idx + 1)[0]
            if ((vaddr + idx + 5 + rel) & 0xFFFFFFFF) == target_va:
                callers.append(vaddr + idx)
            idx += 1
        return callers

    def find_imm32_refs(self, val: int, sec_name: str = ".text") -> list[int]:
        sec = self.section_bytes(sec_name)
        if not sec:
            return []
        vaddr, raw = sec
        needle = struct.pack("<I", val & 0xFFFFFFFF)
        hits = []
        idx = 0
        while True:
            idx = raw.find(needle, idx)
            if idx == -1:
                break
            hits.append(vaddr + idx)
            idx += 1
        return hits

    def find_real_func_start(self, va: int, max_back: int = 0x2500) -> int:
        sec = self.section_bytes(".text")
        if not sec:
            return va
        tv, raw = sec
        cur = va - tv
        lo = max(2, cur - max_back)
        for i in range(cur, lo, -1):
            # True MSVC function boundary: >= 4 bytes of CC/90 or ret + CC/90 followed by prologue
            if raw[i - 1] in (0xCC, 0x90) and raw[i] not in (0xCC, 0x90):
                pad = 0
                j = i - 1
                while j >= 0 and raw[j] in (0xCC, 0x90):
                    pad += 1
                    j -= 1
                if pad >= 4 and raw[i] in (0x55, 0x83, 0x81, 0x53, 0x56, 0x57, 0x8B):
                    return tv + i
        return va

    def scan_all_ex_b40(self) -> list[tuple[str, int, int, str]]:
        seen = set()
        hits = []
        for name, _, vaddr, _, raddr, rsize in self.sections:
            raw = self.data[raddr : raddr + rsize]
            # 1) 8-byte aligned qwords in ALL sections
            for off in range(0, len(raw) - 8, 4):
                val = struct.unpack_from("<Q", raw, off)[0]
                if 0x5E00000000000000 <= val <= 0xB800000000000000:
                    s = decode_b40(val)
                    if is_clean_b40(s) and s.startswith(("EX_", "EXP", "FX_", "CRAN", "TNK", "FUEL", "OIL", "BARR", "TRUK", "VEH")):
                        if (s, val) not in seen:
                            seen.add((s, val))
                            hits.append((name, vaddr + off, val, s))
            # 2) mov reg, lo; mov reg2, hi (or push hi; push lo) in .text
            if name.lower() == ".text":
                for i in range(len(raw) - 10):
                    if raw[i] == 0x68 and raw[i + 5] == 0x68:
                        hi = struct.unpack_from("<I", raw, i + 1)[0]
                        lo = struct.unpack_from("<I", raw, i + 6)[0]
                        val = lo | (hi << 32)
                        s = decode_b40(val)
                        if is_clean_b40(s) and s.startswith(("EX_", "EXP", "FX_")):
                            if (s, val) not in seen:
                                seen.add((s, val))
                                hits.append((name + ":push", vaddr + i, val, s))
        return hits


def disasm(md, xbe: Xbe, s_va: int, e_va: int, limit: int = 120) -> list[str]:
    code = xbe.read_va(s_va, e_va - s_va)
    if not code:
        return [f"  <unreadable 0x{s_va:08X}..0x{e_va:08X}>"]
    lines = []
    for ins in md.disasm(code, s_va):
        if ins.address >= e_va:
            break
        lines.append(f"  {ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}")
        if len(lines) >= limit:
            lines.append("  ... (truncated)")
            break
    return lines


def main() -> int:
    xbe = Xbe(sys.argv[1])
    out_path = sys.argv[2]
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    out: list[str] = []

    out.append("=== ROUND 7: NATIVE BLAST DAMAGE, DESTRUCTIBLE BUILDINGS, & SPAWNER VTABLES ===")

    # 1. Key SpawnExplosion float constants
    out.append("\n=== SPAWN EXPLOSION FLOAT CONSTANTS ===")
    for nm, va in [
        ("min_radius (0x28B524)", 0x0028B524),
        ("sphere_scale (0x295C70)", 0x00295C70),
        ("shake_scale (0x295CEC)", 0x00295CEC),
        ("one_or_const (0x295C74)", 0x00295C74),
        ("rpg_radius (0x295D40)", 0x00295D40),
        ("grl_radius (0x2888F4)", 0x002888F4),
        ("veh_radius (0x295D50)", 0x00295D50),
    ]:
        raw = xbe.read_va(va, 4)
        if len(raw) == 4:
            fv = struct.unpack("<f", raw)[0]
            out.append(f"  {nm}: {fv:.4f} (0x{struct.unpack('<I', raw)[0]:08X})")

    # 2. All vtable writes (mov dword ptr [eax], 0x0028xxxx) inside prop/world loader 0x001D7780..0x001D8900
    out.append("\n=== ALL LOADER VTABLES (0x001D7780..0x001D8900) ===")
    lcode = xbe.read_va(0x001D7780, 0x001D8900 - 0x001D7780)
    vts = []
    for ins in md.disasm(lcode, 0x001D7780):
        if ins.mnemonic == "mov" and "[eax], 0x28" in ins.op_str:
            parts = ins.op_str.split(",")
            if len(parts) == 2:
                vt = int(parts[1].strip(), 16)
                vts.append((ins.address, vt))
    for addr, vt in vts:
        slot_bytes = xbe.read_va(vt, 4 * 2)
        s112 = xbe.read_va(vt + 112 * 4, 4)
        s112_va = struct.unpack("<I", s112)[0] if len(s112) == 4 else 0
        s1 = struct.unpack("<I", slot_bytes[4:8])[0] if len(slot_bytes) == 8 else 0
        out.append(f"  @0x{addr:08X}: vt=0x{vt:08X} slot1=0x{s1:08X} slot112=0x{s112_va:08X}")

    # 3. Callers of 0x001CD7A0 (blast damage handler) & 0x0014A3B0 (TriggerDestruct)
    for lbl, fva in [
        ("0x001CD7A0 (blast dmg handler)", 0x001CD7A0),
        ("0x0014A3B0 (TriggerDestruct)", 0x0014A3B0),
        ("0x001E1790 (prop explode)", 0x001E1790),
        ("0x001CE1F0 (add to world list)", 0x001CE1F0),
    ]:
        cs = xbe.find_callers(fva)
        out.append(f"Callers of {lbl}: {len(cs)} -> " + ", ".join(f"0x{c:08X}" for c in cs[:24]))

    # 4. Targeted disassembly
    out.append("\n=== TARGETED DISASSEMBLY ===")
    for lbl, s_va, e_va, lim in RANGES:
        out.append(f"\n--- {lbl} (0x{s_va:08X}..0x{e_va:08X}) ---")
        out.extend(disasm(md, xbe, s_va, e_va, limit=lim))

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
