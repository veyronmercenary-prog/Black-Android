#!/usr/bin/env python3
"""Read-only Xbox XBE analyzer for Black (USA).

Decodes Criterion base-40 64-bit hashes embedded in code and data, dumps full
bodies of key weapon/grenade/effect functions (including past early returns),
dumps the weapon state jump table, and disassembles functions referencing
explosion/projectile/prop/destruction base-40 hashes.
"""

from __future__ import annotations

import os
import re
import struct
import sys
from collections import defaultdict

try:
    from capstone import CS_ARCH_X86, CS_MODE_32, Cs
except ImportError:
    Cs = None

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

# Valid base-40 uint64 values decoded from code/data
VALID_NAME = re.compile(r"^[A-Z][A-Z0-9_ /]{2,11}$")
# Keywords for base-40 hashes (Criterion often uses short uppercase tokens)
HASH_KEYWORDS = re.compile(
    r"(EXPL|EXP_|EXP\b|EX_|BLAST|BLST|DETON|BOMB|RPG|GRL|BNS|M203|GREN|GRN|"
    r"ROCKET|RCKT|MISL|FIRE|FLAM|FLARE|SMOK|SPARK|BURN|IGNIT|SHRAP|"
    r"FUEL|OIL|GAS|PETR|DIES|TANK|TNK|BARR|DRUM|TRUK|TRUC|TRK|CAR\b|CAR_|"
    r"VEH|PROP|SPWN|SPAWN|DEST|DSTR|BREA|BRK|COLL|BLDG|WALL|DOOR|SHAT|"
    r"DEBR|FRAG|GLAS|IM_|FX_|PRJ|PROJ|BULL|AMMO|RELD|RELOAD|MUZZ|SCOP|"
    r"RAGD|PHYS|TIVL|ASYL|DROP|WAVE|STRK|NUKE|MINE|C4)",
    re.IGNORECASE,
)

# Full continuous ranges to disassemble WITHOUT stopping at the first ret
FULL_RANGES = [
    ("sub_001E8830 GRENADE & RELOAD handlers", 0x001E8920, 0x001E8B40),
    ("sub_001EEFD0 state switch body", 0x001EF140, 0x001EF580),
    ("sub_001EF580..0x1EFD80 (weapon fire/ammo/proj)", 0x001EF580, 0x001EF980),
    ("sub_001EF980..0x1EFD80 (weapon ammo/reload/alt)", 0x001EF980, 0x001EFD80),
    ("sub_001F0200..0x1F0340 (caller of 0x1EEFD0)", 0x001F0200, 0x001F0340),
    ("sub_001F0650 (player weapon button handler)", 0x001F0650, 0x001F0860),
    ("sub_0015F180 (particle/effect spawner?)", 0x0015F180, 0x0015F2E0),
    ("sub_00017FC0 (effect lookup by hash?)", 0x00017FC0, 0x000180A0),
]

MAX_HASH_HITS = 300
MAX_EXTRA_FUNCS = 35
MAX_EXTRA_BYTES = 0x1C0


def decode_b40(key: int) -> str | None:
    if key == 0 or key >= 40 ** 12:
        return None
    chars = []
    v = key
    for _ in range(12):
        chars.append(ALPHABET[v % 40])
        v //= 40
    s = "".join(reversed(chars)).rstrip(" ")
    if not s or not VALID_NAME.match(s):
        return None
    # Skip trivial padding/repeated chars or all-space-like garbage
    if len(set(s.replace(" ", ""))) < 2:
        return None
    # Must contain at least 2 letters
    if sum(1 for c in s if "A" <= c <= "Z") < 2:
        return None
    return s


def encode_b40(name: str) -> int:
    key = 0
    for i in range(12):
        ch = name[i].upper() if i < len(name) else " "
        c = ALPHABET.find(ch)
        if c < 0:
            c = 0
        key = key * 40 + c
    return key


class Xbe:
    def __init__(self, path: str) -> None:
        with open(path, "rb") as f:
            self.data = f.read()
        if len(self.data) < 0x180 or self.data[:4] != b"XBEH":
            raise ValueError("not a valid XBEH image")
        self.base_addr = struct.unpack_from("<I", self.data, 0x104)[0]
        self.num_sections = struct.unpack_from("<I", self.data, 0x11C)[0]
        self.sec_hdrs_va = struct.unpack_from("<I", self.data, 0x120)[0]
        self.sections = []
        hdr_off = self.sec_hdrs_va - self.base_addr
        for i in range(self.num_sections):
            off = hdr_off + i * 56
            if off + 56 > len(self.data):
                break
            flags, vaddr, vsize, raddr, rsize, name_va = struct.unpack_from(
                "<IIIIII", self.data, off
            )
            no = name_va - self.base_addr
            end = self.data.find(b"\x00", no, no + 32)
            name = self.data[no:end].decode("ascii", errors="ignore")
            self.sections.append(
                {
                    "name": name,
                    "flags": flags,
                    "vaddr": vaddr,
                    "vsize": vsize,
                    "raddr": raddr,
                    "rsize": rsize,
                }
            )

    def va_to_off(self, va: int) -> int | None:
        for s in self.sections:
            if s["vaddr"] <= va < s["vaddr"] + s["rsize"]:
                return s["raddr"] + (va - s["vaddr"])
        return None

    def section_of_va(self, va: int) -> dict | None:
        for s in self.sections:
            if s["vaddr"] <= va < s["vaddr"] + s["vsize"]:
                return s
        return None

    def read_va(self, va: int, size: int) -> bytes:
        off = self.va_to_off(va)
        if off is None:
            return b""
        return self.data[off : min(len(self.data), off + size)]

    def is_exec_section(self, s: dict) -> bool:
        return bool(s["flags"] & 0x4) or s["name"].lower() in (
            ".text", "text", "dsound", "wmadec", "xmv", "xgrph", "d3d", "xpp",
        )


def disasm_range(md: Cs, xbe: Xbe, start_va: int, end_va: int) -> list[str]:
    code = xbe.read_va(start_va, end_va - start_va)
    if not code:
        return [f"  <unreadable 0x{start_va:08X}..0x{end_va:08X}>"]
    lines = []
    for ins in md.disasm(code, start_va):
        if ins.address >= end_va:
            break
        line = f"  {ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}"
        # Annotate immediate push/cmp/mov pairs inline if they are 32-bit
        lines.append(line)
    return lines


def find_func_start(xbe: Xbe, va: int) -> int:
    s = xbe.section_of_va(va)
    if not s:
        return va
    start_lim = max(s["vaddr"], va - 0x500)
    raw = xbe.read_va(start_lim, va - start_lim + 1)
    for i in range(len(raw) - 3, 0, -1):
        if raw[i : i + 3] == b"\x55\x8b\xec":
            return start_lim + i
        if i >= 2 and raw[i - 2 : i] in (b"\xcc\xcc", b"\x90\x90") and raw[i] not in (0xCC, 0x90):
            return start_lim + i
    return max(s["vaddr"], va - 0x30)


def scan_push_b40_pairs(xbe: Xbe) -> list[tuple[int, int, str]]:
    """Find push hi; push lo (68 imm32; 68 imm32) base-40 64-bit hash pushes in .text."""
    hits = []
    text = next((s for s in xbe.sections if s["name"].lower() == ".text"), None)
    if not text:
        return hits
    raw = xbe.data[text["raddr"] : text["raddr"] + text["rsize"]]
    base = text["vaddr"]
    i = 0
    end = len(raw) - 10
    while i < end:
        if raw[i] == 0x68 and raw[i + 5] == 0x68:
            hi = struct.unpack_from("<I", raw, i + 1)[0]
            lo = struct.unpack_from("<I", raw, i + 6)[0]
            # Try both push orders (stdcall pushes hi then lo)
            s = decode_b40(lo | (hi << 32))
            if s and HASH_KEYWORDS.search(s):
                hits.append((base + i, lo | (hi << 32), s))
            else:
                # Sometimes there's a reg mov between hi and lo; skip
                pass
            i += 10
            continue
        # Also check push hi; <1..6 bytes>; push lo
        if raw[i] == 0x68:
            hi = struct.unpack_from("<I", raw, i + 1)[0]
            if 0x10000000 <= hi <= 0xEFFFFFFF:
                for gap in range(1, 9):
                    j = i + 5 + gap
                    if j + 5 <= len(raw) and raw[j] == 0x68:
                        lo = struct.unpack_from("<I", raw, j + 1)[0]
                        s = decode_b40(lo | (hi << 32))
                        if s and HASH_KEYWORDS.search(s):
                            hits.append((base + i, lo | (hi << 32), s))
                            break
        i += 1
    return hits


def scan_data_b40(xbe: Xbe) -> list[tuple[int, int, str]]:
    """Find aligned 64-bit base-40 names in .rdata and .data matching keywords."""
    hits = []
    seen_names = set()
    for s in xbe.sections:
        if s["name"] not in (".rdata", ".data"):
            continue
        raw = xbe.data[s["raddr"] : s["raddr"] + s["rsize"]]
        base = s["vaddr"]
        for off in range(0, len(raw) - 8, 4):
            val = struct.unpack_from("<Q", raw, off)[0]
            # Quick range filter: valid 3..12 char base-40 values starting with A-Z
            # A = 13 * 40^11 = 0x4E8E... > 0x4000000000000000
            if val < 0x4000000000000000 or val >= 0xE8D4A51000000000:
                continue
            name = decode_b40(val)
            if name and HASH_KEYWORDS.search(name):
                # Extra cleanliness check: exclude weird spaces inside except known prefixes
                if "  " in name:
                    continue
                va = base + off
                if (name, va) not in seen_names:
                    seen_names.add((name, va))
                    hits.append((va, val, name))
                    if len(hits) >= MAX_HASH_HITS:
                        return hits
    return hits


def find_direct_callers(xbe: Xbe, target_va: int, limit: int = 20) -> list[int]:
    callers = []
    text = next((s for s in xbe.sections if s["name"].lower() == ".text"), None)
    if not text:
        return callers
    raw = xbe.data[text["raddr"] : text["raddr"] + text["rsize"]]
    base = text["vaddr"]
    idx = 0
    while True:
        idx = raw.find(b"\xe8", idx)
        if idx == -1 or idx + 5 > len(raw):
            break
        rel = struct.unpack_from("<i", raw, idx + 1)[0]
        if ((base + idx + 5 + rel) & 0xFFFFFFFF) == target_va:
            callers.append(base + idx)
            if len(callers) >= limit:
                return callers
        idx += 1
    return callers


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: scan_xbe.py <default.xbe> <out.txt>", file=sys.stderr)
        return 2
    xbe = Xbe(sys.argv[1])
    out_path = sys.argv[2]
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    out = []

    out.append(f"XBE size: {len(xbe.data)} bytes, Base VA: 0x{xbe.base_addr:08X}")

    # 1. Dump weapon state switch jump table at 0x1F0150 & byte index map at 0x1F0188
    out.append("\n=== sub_001EEFD0 WEAPON STATE SWITCH TABLE (kWeaponState = 1..0x1E) ===")
    bmap = xbe.read_va(0x001F0188, 0x1E)
    if bmap:
        max_case = max(bmap) + 1
        jtab_raw = xbe.read_va(0x001F0150, max_case * 4)
        jtab = [struct.unpack_from("<I", jtab_raw, i * 4)[0] for i in range(len(jtab_raw) // 4)]
        for idx, case_id in enumerate(bmap):
            state = idx + 1
            dest = jtab[case_id] if case_id < len(jtab) else 0
            out.append(f"  state=0x{state:02X} ({state:2d}) -> case {case_id:2d} -> 0x{dest:08X}")

    # 2. Key known callers
    out.append("\n=== KEY CALLERS ===")
    for lbl, va in [
        ("0x0015F180 (particle/effect spawner)", 0x0015F180),
        ("0x00017FC0 (effect lookup by b40 hash)", 0x00017FC0),
        ("0x001EEFD0 (weapon update)", 0x001EEFD0),
        ("0x001EEF50 (helper called by 1EEFD0)", 0x001EEF50),
        ("0x001F0650 (player weapon controls)", 0x001F0650),
        ("0x001CEE10 (create weapon)", 0x001CEE10),
        ("0x001E74B0 (soldier bullet hit)", 0x001E74B0),
        ("0x001DAFF0 (level ray test)", 0x001DAFF0),
    ]:
        cs = find_direct_callers(xbe, va, 24)
        out.append(f"  {lbl}: " + (", ".join(f"0x{c:08X}" for c in cs) if cs else "none"))

    # 3. Full continuous disassembly ranges (not truncated at early ret)
    out.append("\n=== FULL KEY FUNCTION RANGES ===")
    for label, s_va, e_va in FULL_RANGES:
        out.append(f"\n--- {label} (0x{s_va:08X}..0x{e_va:08X}) ---")
        out.extend(disasm_range(md, xbe, s_va, e_va))

    # 4. Scan push base-40 64-bit hash pairs in .text
    out.append("\n=== BASE-40 HASH PUSHES IN .text ===")
    code_hits = scan_push_b40_pairs(xbe)
    out.append(f"(found {len(code_hits)} keyword-matched base-40 pushes)")
    for va, val, name in code_hits[:MAX_HASH_HITS]:
        out.append(f"  code 0x{va:08X}: {name!r:15s} (0x{val:016X})")

    # 5. Scan .rdata / .data base-40 64-bit tables
    out.append("\n=== BASE-40 HASHES IN .rdata / .data ===")
    data_hits = scan_data_b40(xbe)
    out.append(f"(found {len(data_hits)} keyword-matched base-40 data entries)")
    for va, val, name in data_hits[:MAX_HASH_HITS]:
        out.append(f"  data 0x{va:08X}: {name!r:15s} (0x{val:016X})")

    # 6. Disassemble top unique functions pushing EXPL/BOMB/GREN/RPG/BARR/FUEL/TRUK/SPWN/DEST
    prio = re.compile(r"(EXPL|BLAST|BLST|BOMB|DETON|RPG|GRL|M203|GREN|FUEL|BARR|TRUK|SPWN|SPAWN|DEST|DSTR)", re.I)
    out.append("\n=== PRIORITY BASE-40 CODE FUNCTIONS ===")
    seen_funcs = set()
    for va, val, name in code_hits:
        if not prio.search(name):
            continue
        fstart = find_func_start(xbe, va)
        if fstart in seen_funcs:
            continue
        seen_funcs.add(fstart)
        out.append(f"\n--- fn ~0x{fstart:08X} (push 0x{va:08X} {name!r} 0x{val:016X}) ---")
        out.extend(disasm_range(md, xbe, fstart, fstart + MAX_EXTRA_BYTES))
        if len(seen_funcs) >= MAX_EXTRA_FUNCS:
            break

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines, {len(code_hits)} code b40, {len(data_hits)} data b40)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
