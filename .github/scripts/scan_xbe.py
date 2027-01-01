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
    ("Explosion damage callback (0x001CDA10)", 0x001CDA10, 0x001CDC40, 140),
    ("Spatial query (0x000CC1F0)", 0x000CC1F0, 0x000CC340, 90),
    ("FX hash lookup (0x00017FC0)", 0x00017FC0, 0x00018090, 65),
    ("FX spawner (0x0015F180)", 0x0015F180, 0x0015F2D0, 90),
    ("Prop explode slot 112 (0x001E1790)", 0x001E1790, 0x001E1880, 70),
    ("Prop hit/explode (0x001E1520)", 0x001E1520, 0x001E1670, 90),
    ("Prop creator neighbor (0x001E1440)", 0x001E1440, 0x001E1520, 70),
    ("Dynamic creator sub_001DDEF0", 0x001DDEF0, 0x001DE040, 95),
    ("Transform/bounds updater sub_00012450", 0x00012450, 0x000124F0, 50),
    ("sub_001D84C0 loader head scan (0x001D7E00)", 0x001D7E00, 0x001D7F20, 80),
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

    out.append("=== ROUND 6: EXPLOSION DAMAGE, ALL EX_* FX HASHES, & PROP ARRAY OWNER ===")

    # 1. True start of the level prop loader containing 0x001D84C0
    loader_start = xbe.find_real_func_start(0x001D84C0, 0x2500)
    loader_callers = xbe.find_callers(loader_start)
    out.append(f"True loader start for 0x001D84C0: 0x{loader_start:08X}, callers({len(loader_callers)}): "
               + ", ".join(f"0x{c:08X}" for c in loader_callers))
    out.extend(disasm(md, xbe, loader_start, loader_start + 0x100, limit=70))
    for cc in loader_callers[:4]:
        out.append(f"\n--- loader caller @ 0x{cc:08X} ---")
        out.extend(disasm(md, xbe, cc - 0x48, cc + 0x30, limit=40))

    # 2. References to global 0x002D1990 (FX manager) & 0x002D164C (allocator) & 0x002D12E8
    for lbl, gva in [
        ("0x002D1990 (FX mgr)", 0x002D1990),
        ("0x002D45D4 (kWorld)", 0x002D45D4),
        ("0x001CDA10 (blast dmg cb)", 0x001CDA10),
    ]:
        refs = xbe.find_imm32_refs(gva, ".text")
        out.append(f"\nRefs to {lbl}: {len(refs)} -> " + ", ".join(f"0x{r:08X}" for r in refs[:20]))

    # 3. Callers of 0x00017FC0 (FX lookup) & 0x001E1790 (prop explode) & 0x000CC1F0
    for lbl, fva in [
        ("0x00017FC0 (FX lookup)", 0x00017FC0),
        ("0x0015F180 (FX spawner)", 0x0015F180),
        ("0x000CC1F0 (spatial query)", 0x000CC1F0),
        ("0x001E0970 (SpawnExplosion)", 0x001E0970),
        ("0x00012450 (bounds update)", 0x00012450),
    ]:
        cs = xbe.find_callers(fva)
        out.append(f"Callers of {lbl}: {len(cs)} -> " + ", ".join(f"0x{c:08X}" for c in cs[:20]))

    # 4. ALL EX_*/EXP*/FX_* base-40 hashes across ALL sections
    out.append("\n=== ALL EX_/EXP/FX_ BASE-40 HASHES ACROSS ALL SECTIONS ===")
    for sec, va, val, s in xbe.scan_all_ex_b40():
        out.append(f"  [{sec:10s}] 0x{va:08X}: {s!r:16s} (hi=0x{val>>32:08X} lo=0x{val&0xFFFFFFFF:08X})")

    # 5. Also search for EX_WAT_GRD (0x6856391B, 0x39AD6000) & EX_G_RPG & EX_G_GRD refs
    out.append("\n=== SPECIFIC FX HASH XREFS IN .text ===")
    for nm, hi, lo in [
        ("EX_G_GRD", 0x6855DD90, 0x5E980000),
        ("EX_G_RPG", 0x6855DD9A, 0xD0643000),
        ("EX_WAT_GRD", 0x6856391B, 0x39AD6000),
        ("EX_G_WIN", 0x6855DD9F, 0x6B702000),
    ]:
        out.append(f"  {nm}: hi_refs={[hex(x) for x in xbe.find_imm32_refs(hi)]} lo_refs={[hex(x) for x in xbe.find_imm32_refs(lo)]}")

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
