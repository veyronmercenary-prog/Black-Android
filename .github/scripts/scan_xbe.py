#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 10.

Finishes mapping Black's REAL built-in explosion audio engine:
  1. Full .rdata scan for real base-40 explosion sound IDs (EXP*, GREN*, FUEL*, TANK*,
     DRUM*, BARR*, TRUCK*, BUILD*, CAR*, RPG*, BLAST*, BOMB*, etc.) + variation counts + xrefs.
  2. Exact disassembly starting cleanly at 0x0013C690 (EXP_CAR / EXP_TRUCK / EXP_BUILD player).
  3. Caller of 0x0013C690 (0x0014A022).
  4. End of SpawnExplosion cue call (0x001E0B50..0x001E0BF0).
  5. FindSoundEvent (0x000BC260) and PlaySound3D (0x000BD490) calling conventions.
  6. Callers of EXPBASS (0x00150C44, 0x00150CC3, 0x00169566) and "Explosion" xref (0x0014314B).
"""

from __future__ import annotations

import os
import re
import struct
import sys

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

RANGES = [
    ("EXP_CAR/TRUCK/BUILD func (0x0013C690..0x0013C820)", 0x0013C690, 0x0013C820, 160),
    ("Caller of 0x0013C690 (0x00149FC0..0x0014A090)", 0x00149FC0, 0x0014A090, 80),
    ("SpawnExplosion cue end (0x001E0B50..0x001E0BF0)", 0x001E0B50, 0x001E0BF0, 70),
    ("FindSoundEvent (0x000BC260..0x000BC330)", 0x000BC260, 0x000BC330, 90),
    ("PlaySound3D (0x000BD490..0x000BD540)", 0x000BD490, 0x000BD540, 80),
    ("EXPBASS callers A (0x00150C10..0x00150CE0)", 0x00150C10, 0x00150CE0, 80),
    ("EXPBASS caller B (0x00169530..0x00169590)", 0x00169530, 0x00169590, 45),
    ("Explosion ValueDB xref (0x00143110..0x00143190)", 0x00143110, 0x00143190, 55),
]

SOUND_ID_RE = re.compile(
    r"(^EXP|^EX_|BLAST|BLST|BOOM|BOMB|GREN|FUEL|TANK|DRUM|BARR|TRUCK|BUILD|RPG|DETO|EXPL)"
)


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
    if not s or len(s) < 4:
        return False
    if " " in s or "-" in s or "/" in s:
        return False
    return all(c.isupper() or c.isdigit() or c == "_" for c in s)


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

    out.append("=== ROUND 10: COMPLETE EXPLOSION SOUND IDS + REAL PLAYERS ===")

    # 1. Raw bytes immediately before 0x0013C690 to confirm exact prologue
    pre = xbe.read_va(0x0013C680, 16)
    if pre:
        out.append("  bytes 0x0013C680..0x0013C68F: " + " ".join(f"{b:02X}" for b in pre))

    # 2. Scan ALL of .rdata (8-byte aligned and +4 aligned) for explosion-related base-40 IDs
    out.append("\n=== .RDATA BASE-40 EXPLOSION SOUND IDS ===")
    rdata = xbe.section_bytes(".rdata")
    found_ids: list[str] = []
    seen_va: set[int] = set()
    if rdata:
        rv, rbytes = rdata
        for off in range(0, len(rbytes) - 8, 4):
            lo, hi = struct.unpack_from("<II", rbytes, off)
            # Filter out obvious float pairs (high byte 0x3F..0x44) and zero
            if hi == 0 or lo == 0:
                continue
            s = decode_b40(lo | (hi << 32))
            if not is_clean_b40(s):
                continue
            if not SOUND_ID_RE.search(s):
                continue
            va = rv + off
            if va in seen_va:
                continue
            seen_va.add(va)
            refs = xbe.find_imm32_refs(va)
            extra = ""
            if off + 12 <= len(rbytes):
                nxt = struct.unpack_from("<I", rbytes, off + 8)[0]
                if 1 <= nxt <= 32:
                    extra = f" next_u32={nxt}"
            rstr = ", ".join(f"0x{r:08X}" for r in refs[:6]) if refs else "-"
            # Skip unreferenced random false positives unless near known sound tables or contains '_'
            if not refs and "_" not in s and not s.startswith(("EXP", "GREN", "FUEL", "TANK", "TRUCK", "BUILD")):
                continue
            found_ids.append(f"  0x{va:08X}: '{s}' lo=0x{lo:08X} hi=0x{hi:08X}{extra} xrefs=[{rstr}]")
    out.extend(found_ids[:140])
    if len(found_ids) > 140:
        out.append(f"  ... ({len(found_ids) - 140} more)")

    # 3. Also print raw table at 0x0028A788..0x0028A820 (around EXP_CAR / EXP_TRUCK / EXP_BUILD)
    out.append("\n=== .RDATA AROUND EXP_CAR/TRUCK/BUILD TABLE (0x0028A788..0x0028A820) ===")
    for va in range(0x0028A788, 0x0028A820, 4):
        b = xbe.read_va(va, 4)
        if len(b) == 4:
            u = struct.unpack("<I", b)[0]
            s = ""
            if va % 8 == 0:
                b8 = xbe.read_va(va, 8)
                if len(b8) == 8:
                    lo, hi = struct.unpack("<II", b8)
                    cand = decode_b40(lo | (hi << 32))
                    if cand and is_clean_b40(cand):
                        s = f" b40='{cand}'"
            refs = xbe.find_imm32_refs(va)
            rstr = f" xrefs=[{', '.join(f'0x{r:08X}' for r in refs[:4])}]" if refs else ""
            out.append(f"  0x{va:08X}: 0x{u:08X} ({u}){s}{rstr}")

    # 4. Also check callers of FindSoundEvent / PlaySound3D counts
    out.append("\n=== SOUND ENGINE CALLER COUNTS ===")
    for nm, va in [
        ("sub_000BC260 (FindSoundEvent)", 0x000BC260),
        ("sub_000BD490 (PlaySound3D)", 0x000BD490),
        ("sub_0013C690 (EXP_CAR/TRUCK/BUILD)", 0x0013C690),
        ("sub_0014DF10 (EXPBASS)", 0x0014DF10),
    ]:
        cs = xbe.find_callers(va)
        out.append(f"  {nm}: callers={len(cs)} sample=" + ", ".join(f"0x{c:08X}" for c in cs[:8]))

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
