#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 8.

Maps Black's REAL built-in explosion sound system so cheats trigger the game's
own authentic explosion audio (Fuel, Tank, Truck, Car, Barrel, Building, RPG)
instead of synthesized audio, and fixes repetitive rapid explosion sounds:
  1. sub_0013C920 (sound bank hash lookup/player used for 'EXPLOSION' at 0x0014A493)
  2. All callers of sub_0013C920 and neighboring .rdata sound hashes around 0x0028A480..0x0028A840
  3. All .text references to EXPBASS / EXPLOWQ0 / EXP_CAR / EXP_TRUCK / EXP_BUILD
  4. All ASCII & base-40 explosion/fuel/tank/truck/car/barrel sound names across all sections
  5. Sound-slot code inside sub_001E0970 (SpawnExplosion) and sub_0014A080..0x0014A2B0
"""

from __future__ import annotations

import os
import re
import struct
import sys

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

RANGES = [
    ("Sound bank lookup sub_0013C920", 0x0013C920, 0x0013CA60, 110),
    ("SpawnExplosion sound section (0x001E0B60..0x001E0D40)", 0x001E0B60, 0x001E0D40, 140),
    ("Destructible sound caller 0x0014A080..0x0014A180", 0x0014A080, 0x0014A180, 90),
    ("Destructible sound caller 0x0014A210..0x0014A310", 0x0014A210, 0x0014A310, 90),
]

SOUND_KEYWORDS = (
    "EXP", "EX_", "BLAST", "BOOM", "FUEL", "TANK", "TNK",
    "TRUCK", "TRK", "CAR", "BARR", "BRL", "DRUM", "OIL",
    "GAS", "RPG", "GRN", "GRD", "BLD", "BUILD", "BOMB",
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

    def scan_ascii_sounds(self) -> list[tuple[str, int, str]]:
        pat = re.compile(rb"[A-Za-z0-9_/\-]{4,48}")
        seen = set()
        hits = []
        for name, _, vaddr, _, raddr, rsize in self.sections:
            if name.lower() in (".text", "dsound", "wmadec", "xpp"):
                continue
            raw = self.data[raddr : raddr + rsize]
            for m in pat.finditer(raw):
                s = m.group(0).decode("ascii", errors="ignore")
                u = s.upper()
                if any(k in u for k in ("EXP", "FUEL", "TANK", "TRUCK", "CAR_", "_CAR", "BARR", "DRUM", "BLAST", "BOOM")):
                    if u not in seen:
                        seen.add(u)
                        hits.append((name, vaddr + m.start(), s))
        return hits

    def scan_b40_sounds(self) -> list[tuple[str, int, int, str]]:
        seen = set()
        hits = []
        for name, _, vaddr, _, raddr, rsize in self.sections:
            raw = self.data[raddr : raddr + rsize]
            if name.lower() == ".text":
                # push hi; push lo pairs passed to sub_0013C920 / FX helpers
                for i in range(len(raw) - 10):
                    if raw[i] == 0x68 and raw[i + 5] == 0x68:
                        hi = struct.unpack_from("<I", raw, i + 1)[0]
                        lo = struct.unpack_from("<I", raw, i + 6)[0]
                        val = lo | (hi << 32)
                        s = decode_b40(val)
                        if is_clean_b40(s) and any(s.startswith(k) or k in s for k in SOUND_KEYWORDS):
                            if (s, val) not in seen:
                                seen.add((s, val))
                                hits.append((name + ":push", vaddr + i, val, s))
            else:
                for off in range(0, len(raw) - 8, 4):
                    val = struct.unpack_from("<Q", raw, off)[0]
                    if 0x5E00000000000000 <= val <= 0xB800000000000000:
                        s = decode_b40(val)
                        if is_clean_b40(s) and any(s.startswith(k) or ("_" in s and k in s) for k in ("EXP", "EX_", "FUEL", "TANK", "TRUCK", "BARR")):
                            if (s, val) not in seen:
                                seen.add((s, val))
                                hits.append((name, vaddr + off, val, s))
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

    out.append("=== ROUND 8: NATIVE EXPLOSION SOUND SYSTEM & HASHES ===")

    # 1. Dump callers of sub_0013C920 (sound hash player)
    cs = xbe.find_callers(0x0013C920)
    out.append(f"\nCallers of 0x0013C920 (PlaySoundByHash): {len(cs)} -> " + ", ".join(f"0x{c:08X}" for c in cs[:40]))

    # 2. Show immediate push hi/lo right before each caller of 0x0013C920
    out.append("\n=== SOUND HASHES PASSED TO 0x0013C920 ===")
    for c in cs[:40]:
        ctx_code = xbe.read_va(c - 0x20, 0x20)
        found = []
        for i in range(len(ctx_code) - 9):
            if ctx_code[i] == 0x68 and ctx_code[i + 5] == 0x68:
                hi = struct.unpack_from("<I", ctx_code, i + 1)[0]
                lo = struct.unpack_from("<I", ctx_code, i + 6)[0]
                s = decode_b40(lo | (hi << 32))
                if is_clean_b40(s):
                    found.append(f"'{s}' (hi=0x{hi:08X} lo=0x{lo:08X})")
        if found:
            out.append(f"  @0x{c:08X}: " + ", ".join(found))
        else:
            out.append(f"  @0x{c:08X}: <dynamic/indirect hash>")

    # 3. Dump .rdata region around EXPBASS / EXPLOWQ0 / EXP_CAR / EXP_TRUCK / EXP_BUILD
    out.append("\n=== .RDATA SOUND HASH TABLE (0x0028A740..0x0028A840) ===")
    for va in range(0x0028A740, 0x0028A840, 8):
        b = xbe.read_va(va, 8)
        if len(b) == 8:
            lo, hi = struct.unpack("<II", b)
            s = decode_b40(lo | (hi << 32)) or ""
            refs = xbe.find_imm32_refs(va)
            rstr = ", ".join(f"0x{r:08X}" for r in refs[:6]) if refs else "-"
            out.append(f"  0x{va:08X}: lo=0x{lo:08X} hi=0x{hi:08X} b40='{s}' xrefs=[{rstr}]")

    # 4. Direct xrefs to known .rdata sound hashes
    out.append("\n=== XREFS TO KNOWN EXPLOSION SOUND HASHES ===")
    for nm, va in [
        ("EXPBASS", 0x0028A4B8),
        ("EXPLOWQ0", 0x0028A790),
        ("EXP_CARZZZZZ", 0x0028A7A0),
        ("EXP_TRUCKZZZ", 0x0028A7B0),
        ("EXP_BUILDZZZ", 0x0028A7C0),
    ]:
        refs = xbe.find_imm32_refs(va)
        out.append(f"  {nm} (0x{va:08X}): xrefs=" + (", ".join(f"0x{r:08X}" for r in refs[:12]) or "none"))

    # 5. Scan ASCII & base-40 explosion sound names
    out.append("\n=== BASE-40 SOUND/FX NAMES ===")
    for sec, va, val, s in xbe.scan_b40_sounds()[:120]:
        out.append(f"  [{sec:10s}] 0x{va:08X}: '{s}' (hi=0x{val >> 32:08X} lo=0x{val & 0xFFFFFFFF:08X})")

    out.append("\n=== ASCII EXPLOSION/PROP NAMES (.rdata/.data) ===")
    for sec, va, s in xbe.scan_ascii_sounds()[:120]:
        out.append(f"  [{sec:10s}] 0x{va:08X}: {s}")

    # 6. Targeted disassembly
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
