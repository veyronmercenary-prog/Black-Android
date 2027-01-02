#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 9.

Disassembles the 4 exact functions that play Black's REAL explosion sounds:
  1. 0x0013C600..0x0013C7A0  (EXP_CAR / EXP_TRUCK / EXP_BUILD player, xref 0x0013C69D)
  2. 0x00143520..0x001436A0  (EXPLOWQ0 player, xref 0x0014359D)
  3. 0x0014DE80..0x0014DFF0  (EXPBASS player, xref 0x0014DF2A)
  4. 0x001E0970..0x001E0B70  (SpawnExplosion sound type/slot selection before 0x001E0B62)
  5. xrefs to VGExplosions (0x0029062C) and "Explosion" (0x00290398)
  6. .rdata around EXPBASS (0x0028A480..0x0028A520)
"""

from __future__ import annotations

import os
import struct
import sys

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

RANGES = [
    ("EXP_CAR/TRUCK/BUILD func (around 0x0013C69D)", 0x0013C5E0, 0x0013C7C0, 150),
    ("EXPLOWQ0 func (around 0x0014359D)", 0x00143500, 0x001436C0, 140),
    ("EXPBASS func (around 0x0014DF2A)", 0x0014DE70, 0x0014E000, 120),
    ("SpawnExplosion sound select (0x001E0A80..0x001E0B70)", 0x001E0A80, 0x001E0B70, 90),
    ("SpawnExplosion start (0x001E0970..0x001E0A80)", 0x001E0970, 0x001E0A80, 90),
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

    def find_func_start(self, va: int, max_back: int = 0x400) -> int:
        sec = self.section_bytes(".text")
        if not sec:
            return va
        tv, raw = sec
        cur = va - tv
        for i in range(cur, max(4, cur - max_back), -1):
            if raw[i - 1] in (0xCC, 0x90) and raw[i] not in (0xCC, 0x90):
                pad = 0
                j = i - 1
                while j >= 0 and raw[j] in (0xCC, 0x90):
                    pad += 1
                    j -= 1
                if pad >= 2:
                    return tv + i
        return va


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

    out.append("=== ROUND 9: REAL EXPLOSION SOUND PLAYERS (CAR / TRUCK / BUILD / BASS / LOWQ) ===")

    # 1. Function starts + callers for the 3 sound xrefs
    for lbl, xva in [
        ("EXP_CAR/TRUCK/BUILD (0x0013C69D)", 0x0013C69D),
        ("EXPLOWQ0 (0x0014359D)", 0x0014359D),
        ("EXPBASS (0x0014DF2A)", 0x0014DF2A),
    ]:
        fs = xbe.find_func_start(xva)
        cs = xbe.find_callers(fs)
        out.append(f"  {lbl}: func_start=0x{fs:08X}, callers={len(cs)} -> " + ", ".join(f"0x{c:08X}" for c in cs[:16]))

    # 2. Check xrefs to VGExplosions / Explosion / Tank / Drum / truck strings
    out.append("\n=== XREFS TO SOUND VALUE-DB STRINGS ===")
    for nm, va in [
        ("VGExplosions", 0x0029062C),
        ("Explosion", 0x00290398),
        ("Tank", 0x00290406),
        ("Drum", 0x00290488),
        ("truck", 0x0028F160),
    ]:
        refs = xbe.find_imm32_refs(va)
        out.append(f"  {nm} (0x{va:08X}): xrefs=" + (", ".join(f"0x{r:08X}" for r in refs[:12]) or "none"))

    # 3. Dump .rdata around EXPBASS
    out.append("\n=== .RDATA AROUND EXPBASS (0x0028A480..0x0028A520) ===")
    for va in range(0x0028A480, 0x0028A520, 8):
        b = xbe.read_va(va, 8)
        if len(b) == 8:
            lo, hi = struct.unpack("<II", b)
            s = decode_b40(lo | (hi << 32)) or ""
            refs = xbe.find_imm32_refs(va)
            rstr = ", ".join(f"0x{r:08X}" for r in refs[:6]) if refs else "-"
            out.append(f"  0x{va:08X}: lo=0x{lo:08X} hi=0x{hi:08X} b40='{s}' xrefs=[{rstr}]")

    # 4. Also find function-table xrefs to 0x0028A7A0/B0/C0 in ALL sections
    out.append("\n=== FLOAT CONSTANTS IN SPAWNEXPLOSION SOUND (0x00289F0C) ===")
    f = xbe.read_va(0x00289F0C, 4)
    if len(f) == 4:
        out.append(f"  0x00289F0C = {struct.unpack('<f', f)[0]:.4f}")

    # 5. Dump targeted disassembly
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
