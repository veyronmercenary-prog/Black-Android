#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 11.

Maps the last missing piece of Black's REAL multi-variation explosion sound player:
  1. sub_00142780 (called right after sub_0013C690 for EXP_CAR x4, EXP_TRUCK x4, EXP_BUILD x8) + callers.
  2. Callers of sub_00149FE0 (passes EXP_CAR/TRUCK/BUILD & ValueDB explosion sound IDs).
  3. sub_000BC4F0 (PlaySound3D inner voice starter).
  4. sub_000BB1A0 (FindSoundEvent bank lookup).
  5. Rest of SpawnExplosion (0x001E0BC1..0x001E0CE0) to check for any other sound call.
  6. Exact float constants for EXPBASS cooldown (0x002AB4E4, 0x002AB4E8, 0x002AB4DC, 0x002AB4E0).
"""

from __future__ import annotations

import os
import struct
import sys

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

RANGES = [
    ("sub_00142780 multi-var sound player", 0x00142780, 0x00142960, 170),
    ("sub_000BC4F0 (PlaySound3D inner)", 0x000BC4F0, 0x000BC620, 110),
    ("sub_000BB1A0 (FindSoundEvent lookup)", 0x000BB1A0, 0x000BB280, 80),
    ("SpawnExplosion rest (0x001E0BC1..0x001E0CE0)", 0x001E0BC1, 0x001E0CE0, 90),
    ("sub_00143480..0x00143510 (EXPLOWQ0 context)", 0x00143480, 0x00143510, 50),
]

FLOATS = [
    ("EXPBASS cd_min (0x002AB4E4)", 0x002AB4E4),
    ("EXPBASS cd_max (0x002AB4E8)", 0x002AB4E8),
    ("EXPBASS add (0x002AB4DC)", 0x002AB4DC),
    ("EXPBASS cap (0x002AB4E0)", 0x002AB4E0),
    ("EXPLOWQ0 f1 (0x0028A798)", 0x0028A798),
    ("EXPLOWQ0 f2 (0x0028A79C)", 0x0028A79C),
]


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


def disasm(md: Cs, xbe: Xbe, s_va: int, e_va: int, limit: int = 120) -> list[str]:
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

    out.append("=== ROUND 11: MULTI-VARIATION EXPLOSION SOUND PLAYER ===")

    out.append("\n=== CALLERS ===")
    for nm, va in [
        ("sub_00142780 (multi-var sound player)", 0x00142780),
        ("sub_00149FE0 (EXP_CAR/TRUCK/BUILD wrapper)", 0x00149FE0),
        ("sub_000BC4F0 (PlaySound3D inner)", 0x000BC4F0),
        ("sub_000BB1A0 (FindSoundEvent lookup)", 0x000BB1A0),
    ]:
        cs = xbe.find_callers(va)
        out.append(f"  {nm}: callers={len(cs)} sample=" + ", ".join(f"0x{c:08X}" for c in cs[:12]))
        if not cs:
            refs = xbe.find_imm32_refs(va, ".rdata")
            if refs:
                out.append(f"    rdata ptr refs: " + ", ".join(f"0x{r:08X}" for r in refs[:8]))

    out.append("\n=== FLOAT CONSTANTS ===")
    for lbl, va in FLOATS:
        b = xbe.read_va(va, 4)
        if len(b) == 4:
            out.append(f"  {lbl} = {struct.unpack('<f', b)[0]:.4f}")

    # Quick check of sub_00149FE0 caller context if direct caller exists
    c9fe0 = xbe.find_callers(0x00149FE0)
    out.append("\n=== TARGETED DISASSEMBLY ===")
    for lbl, s_va, e_va, lim in RANGES:
        out.append(f"\n--- {lbl} (0x{s_va:08X}..0x{e_va:08X}) ---")
        out.extend(disasm(md, xbe, s_va, e_va, limit=lim))

    if c9fe0:
        c = c9fe0[0]
        s_va = max(0x00100000, c - 0x20)
        e_va = c + 0x20
        out.append(f"\n--- sub_00149FE0 caller (0x{s_va:08X}..0x{e_va:08X}) ---")
        out.extend(disasm(md, xbe, s_va, e_va, limit=30))

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
