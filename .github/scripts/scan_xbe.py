#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 3.

Dumps exact disassembly of SpawnExplosion (0x1E0970) and ALL its callers (with
decoded EX_*/EXP_* base-40 hashes), SpawnHandGrenade (0x1E32A0),
ExplodeProjectile (0x1E34C0), exact RPG/GRL/M203 firing code (0x1EFBB5..0x1F0150),
and the full explosion/destruction hash table around 0x28A700..0x28A900.
"""

from __future__ import annotations

import os
import struct
import sys

try:
    from capstone import CS_ARCH_X86, CS_MODE_32, Cs
except ImportError:
    Cs = None

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

RANGES = [
    ("SpawnExplosion (0x001E0970)", 0x001E0970, 0x001E0BA0),
    ("SpawnHandGrenade (0x001E32A0)", 0x001E32A0, 0x001E33E0),
    ("ExplodeProjectile (0x001E34C0)", 0x001E34C0, 0x001E3620),
    ("sub_001EEFD0 ammo/fire tail A (0x1EFBB5)", 0x001EFBB5, 0x001EFDF0),
    ("sub_001EEFD0 empty/end tail (0x1F00A0)", 0x001F00A0, 0x001F0150),
    ("sub_001EEF50 helper", 0x001EEF50, 0x001EEFD0),
    ("EX_G_GRD site 1 (0x1E15B0)", 0x001E15B0, 0x001E1630),
    ("EX_G_GRD site 2 (0x1E7B50)", 0x001E7B50, 0x001E7BD0),
    ("sub_001E0B00..0x1E0CF0 (near SpawnExplosion)", 0x001E0BA0, 0x001E0CF0),
    ("Bullet impact 1 IM_G_BUL_M90 (0x1DBC50)", 0x001DBC50, 0x001DBD30),
    ("Bullet impact 2 IM_G_BUL_M90 (0x1DC700)", 0x001DC700, 0x001DC800),
    ("Shot/raycast near EX_G_RPG (0x206750)", 0x00206750, 0x002068E0),
    ("STRMDSTRCT0/1 site (0x143480)", 0x00143480, 0x00143530),
    ("EXPLOSION/DESTSTREAM site (0x14A080)", 0x0014A080, 0x0014A150),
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

    def find_callers(self, target_va: int) -> list[int]:
        callers = []
        for name, _, vaddr, _, raddr, rsize in self.sections:
            if name.lower() != ".text":
                continue
            raw = self.data[raddr : raddr + rsize]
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

    def scan_ex_hashes(self) -> list[tuple[int, int, str]]:
        """Find every push hi; push lo decoding to EX_*, EXP_*, FX_*, or IM_* in .text."""
        hits = []
        for name, _, vaddr, _, raddr, rsize in self.sections:
            if name.lower() != ".text":
                continue
            raw = self.data[raddr : raddr + rsize]
            for i in range(len(raw) - 10):
                if raw[i] == 0x68 and raw[i + 5] == 0x68:
                    hi = struct.unpack_from("<I", raw, i + 1)[0]
                    lo = struct.unpack_from("<I", raw, i + 6)[0]
                    val = lo | (hi << 32)
                    s = decode_b40(val)
                    if is_clean_b40(s) and s.startswith(("EX_", "EXP", "FX_", "IM_")):
                        hits.append((vaddr + i, val, s))
        return hits

    def scan_ex_data(self) -> list[tuple[int, int, str]]:
        """Find all EX_*/EXP_*/PROP*/CAR*/TRUK*/BARR* 64-bit hashes in .rdata/.data."""
        hits = []
        for name, _, vaddr, _, raddr, rsize in self.sections:
            if name not in (".rdata", ".data"):
                continue
            raw = self.data[raddr : raddr + rsize]
            for off in range(0, len(raw) - 8, 4):
                val = struct.unpack_from("<Q", raw, off)[0]
                if 0x5E00000000000000 <= val <= 0xBA00000000000000:
                    s = decode_b40(val)
                    if is_clean_b40(s) and s.startswith(("EX_", "EXP", "FX_", "DEST", "STRMD")):
                        hits.append((vaddr + off, val, s))
        return hits


def disasm(md, xbe: Xbe, s_va: int, e_va: int) -> list[str]:
    code = xbe.read_va(s_va, e_va - s_va)
    if not code:
        return [f"  <unreadable 0x{s_va:08X}..0x{e_va:08X}>"]
    return [f"  {ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}" for ins in md.disasm(code, s_va) if ins.address < e_va]


def main() -> int:
    xbe = Xbe(sys.argv[1])
    out_path = sys.argv[2]
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    out = []

    # 1. ALL callers of SpawnExplosion (0x1E0970) + context before each call
    exp_callers = xbe.find_callers(0x001E0970)
    out.append(f"=== ALL CALLERS OF SpawnExplosion 0x001E0970 ({len(exp_callers)}) ===")
    for c in exp_callers:
        out.append(f"\n--- caller @ 0x{c:08X} ---")
        out.extend(disasm(md, xbe, c - 0x48, c + 0x10))

    # 2. ALL callers of SpawnHandGrenade (0x1E32A0), ExplodeProjectile (0x1E34C0), TriggerDestruct (0x14A3B0)
    for lbl, va in [
        ("SpawnHandGrenade 0x001E32A0", 0x001E32A0),
        ("ExplodeProjectile 0x001E34C0", 0x001E34C0),
        ("TriggerDestruct 0x0014A3B0", 0x0014A3B0),
    ]:
        cs = xbe.find_callers(va)
        out.append(f"\n=== CALLERS OF {lbl} ({len(cs)}): " + ", ".join(f"0x{x:08X}" for x in cs))

    # 3. ALL EX_*/EXP_*/FX_*/IM_* base-40 pushes in .text
    out.append("\n=== ALL EX_/EXP/FX_/IM_ BASE-40 PUSHES IN .text ===")
    for va, val, s in xbe.scan_ex_hashes():
        out.append(f"  0x{va:08X}: {s!r:16s} (hi=0x{val>>32:08X} lo=0x{val&0xFFFFFFFF:08X})")

    # 4. ALL EX_*/EXP*/FX_/DEST*/STRMD* in .rdata / .data
    out.append("\n=== ALL EX_/EXP/FX_/DEST/STRMD IN .rdata / .data ===")
    for va, val, s in xbe.scan_ex_data():
        out.append(f"  0x{va:08X}: {s!r:16s} (hi=0x{val>>32:08X} lo=0x{val&0xFFFFFFFF:08X})")

    # 5. Raw base-40 dump of .rdata 0x28A700..0x28A920
    out.append("\n=== .rdata 0x28A700..0x28A920 (qwords decoded) ===")
    raw = xbe.read_va(0x0028A700, 0x220)
    for off in range(0, len(raw) - 7, 8):
        val = struct.unpack_from("<Q", raw, off)[0]
        s = decode_b40(val)
        tag = repr(s) if is_clean_b40(s) else ""
        out.append(f"  0x{0x28A700+off:08X}: 0x{val:016X}  {tag}")

    # 6. Full targeted disassembly ranges
    out.append("\n=== TARGETED DISASSEMBLY ===")
    for lbl, s_va, e_va in RANGES:
        out.append(f"\n--- {lbl} (0x{s_va:08X}..0x{e_va:08X}) ---")
        out.extend(disasm(md, xbe, s_va, e_va))

    # 7. Dump sub_001EEFD0 second jump table at 0x1F01A8 (states 0..0x1B)
    out.append("\n=== sub_001EEFD0 SECOND SWITCH TABLE (0x1F01A8 / 0x1F01C4) ===")
    bmap = xbe.read_va(0x001F01C4, 0x1C)
    if bmap:
        jraw = xbe.read_va(0x001F01A8, (max(bmap) + 1) * 4)
        jtab = [struct.unpack_from("<I", jraw, i * 4)[0] for i in range(len(jraw) // 4)]
        for st, cid in enumerate(bmap):
            dest = jtab[cid] if cid < len(jtab) else 0
            out.append(f"  state=0x{st:02X} ({st:2d}) -> case {cid:2d} -> 0x{dest:08X}")

    # 8. Dump projectile/firemode table at 0x1F01E0 (7 entries)
    out.append("\n=== sub_001EEFD0 FIRE MODE TABLE (0x1F01E0, 0..6) ===")
    fraw = xbe.read_va(0x001F01E0, 7 * 4)
    for i in range(len(fraw) // 4):
        dest = struct.unpack_from("<I", fraw, i * 4)[0]
        out.append(f"  mode={i} -> 0x{dest:08X}")

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines, {len(exp_callers)} SpawnExplosion callers)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
