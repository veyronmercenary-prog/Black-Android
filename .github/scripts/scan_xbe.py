#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 4: Prop / Vehicle Spawner.

Finds:
  1. Function starts & vtables for the prop/barrel/vehicle explosion classes
     found in round 3 (0x1805A6, 0x1E15FF, 0x1E17E1, 0x1E2F2D, 0x208FCB).
  2. Every constructor writing those vtables + ALL callers of those constructors
     (i.e. the prop/vehicle/object factory & spawn functions).
  3. Nearby manager functions around 0x1E1400..0x1E1880 and 0x14A3B0..0x14A520.
  4. Verified base-40 hashes & ASCII strings for props/vehicles/barrels/tanks/cars/trucks
     and their .text xrefs.
  5. Calls/xrefs to global prop/world managers (0x2D0D60, 0x2D45D4) inside 0x1E1000..0x1E3200.
"""

from __future__ import annotations

import os
import re
import struct
import sys

try:
    from capstone import CS_ARCH_X86, CS_MODE_32, Cs
except ImportError:
    Cs = None

ALPHABET = " -/0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_"

KNOWN_SITES = [
    ("Vehicle/heavy exp A (0x001805A6)", 0x001805A6),
    ("Prop/grenade exp B (0x001E15FF)", 0x001E15FF),
    ("Prop/barrel/tank exp C (0x001E17E1)", 0x001E17E1),
    ("Vehicle/heavy exp D (0x001E2F2D)", 0x001E2F2D),
    ("Heavy exp E (0x00208FCB)", 0x00208FCB),
    ("TriggerDestruct (0x0014A3B0)", 0x0014A3B0),
]

B40_KEYWORDS = (
    "CAR", "TRUK", "TRUCK", "VAN", "JEEP", "BUS", "HUM", "HELI", "BOAT", "TANK",
    "BARR", "DRUM", "OIL", "FUEL", "GAS", "PETR", "PROP", "CRAT", "BOX", "EXPL",
    "BOMB", "MINE", "CYL", "CAN", "JERR", "TYRE", "TIRE", "SIGN", "LAMP", "POST",
    "DOOR", "GATE", "WALL", "GLAS", "WIND", "BUIL", "HOUS", "TIV", "ASYL", "SILO",
    "PIPE", "FIRE", "SMOK", "DEST", "DEBR", "SHAR", "SPAW", "OBJ_", "VEH", "PICK",
    "MED", "AMMO", "GREN", "EXP_", "EX_G", "EX_P", "EX_V", "EX_B", "EX_C", "EX_T",
)

ASCII_RE = re.compile(
    rb"[A-Za-z0-9_./:-]{4,64}"
)
ASCII_KW = (
    "prop", "spawn", "car", "truck", "barrel", "drum", "oil", "fuel", "tank",
    "vehic", "destruct", "explode", "explos", "crate", "tivliz", "asylum",
    "gas", "petrol", "entity", "object", "factory", "instance", "pickup",
    "dynam", "rigid", "phys", "debris", "glass", "window", "door", "building",
    "create", "clone",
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

    def find_func_start(self, va: int, max_back: int = 0x400) -> int:
        """Walk back to a common MSVC x86 function start after ret/int3/jmp padding."""
        sec = self.section_bytes(".text")
        if not sec:
            return va
        tv, raw = sec
        cur = va - tv
        lo = max(1, cur - max_back)
        candidates = []
        for i in range(cur, lo - 1, -1):
            prev = raw[i - 1]
            if prev in (0xCC, 0x90):
                if raw[i] not in (0xCC, 0x90):
                    candidates.append(tv + i)
                    break
        if candidates:
            return candidates[0]
        # Fallback: standard prologue after ret (0xC3 or 0xC2 xx xx)
        for i in range(cur, lo - 1, -1):
            if raw[i : i + 3] in (b"\x55\x8b\xec", b"\x83\xec"):
                prev = raw[i - 1]
                if prev == 0xC3 or (i >= 3 and raw[i - 3] == 0xC2):
                    return tv + i
        return va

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

    def find_vtable_for_func(self, func_va: int) -> list[tuple[int, int]]:
        """Return (vtable_entry_va, approx_vtable_start_va) in .rdata/.data containing func_va."""
        found = []
        needle = struct.pack("<I", func_va)
        for sec_name in (".rdata", ".data"):
            sec = self.section_bytes(sec_name)
            if not sec:
                continue
            vaddr, raw = sec
            idx = 0
            while True:
                idx = raw.find(needle, idx)
                if idx == -1:
                    break
                if idx % 4 == 0:
                    entry_va = vaddr + idx
                    # Walk backwards while pointers look like .text addresses
                    start_off = idx
                    text_sec = self.section_bytes(".text")
                    t_lo = text_sec[0] if text_sec else 0x00010000
                    t_hi = (t_lo + len(text_sec[1])) if text_sec else 0x00280000
                    while start_off >= 4:
                        p = struct.unpack_from("<I", raw, start_off - 4)[0]
                        if t_lo <= p < t_hi:
                            start_off -= 4
                        else:
                            break
                    found.append((entry_va, vaddr + start_off))
                idx += 4
        return found

    def scan_b40_data(self) -> list[tuple[int, int, str]]:
        seen = set()
        hits = []
        for sec_name in (".rdata", ".data"):
            sec = self.section_bytes(sec_name)
            if not sec:
                continue
            vaddr, raw = sec
            for off in range(0, len(raw) - 8, 4):
                val = struct.unpack_from("<Q", raw, off)[0]
                if 0x0001000000000000 <= val <= 0xC000000000000000:
                    s = decode_b40(val)
                    if is_clean_b40(s) and any(k in s for k in B40_KEYWORDS):
                        if s not in seen and len(hits) < 350:
                            seen.add(s)
                            hits.append((vaddr + off, val, s))
        return hits

    def scan_ascii_data(self) -> list[tuple[int, str]]:
        seen = set()
        hits = []
        for sec_name in (".rdata", ".data"):
            sec = self.section_bytes(sec_name)
            if not sec:
                continue
            vaddr, raw = sec
            for m in ASCII_RE.finditer(raw):
                s = m.group(0).decode("ascii", errors="ignore")
                low = s.lower()
                if any(k in low for k in ASCII_KW):
                    if s not in seen:
                        seen.add(s)
                        hits.append((vaddr + m.start(), s))
        return hits[:220]


def disasm(md, xbe: Xbe, s_va: int, e_va: int, limit: int = 120) -> list[str]:
    if e_va <= s_va:
        return []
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

    out.append("=== ROUND 4: PROP / VEHICLE / DESTRUCTIBLE SPAWNER SCAN ===")
    out.append("Sections:")
    for name, flags, vaddr, vsize, raddr, rsize in xbe.sections:
        out.append(f"  {name:10s} va=0x{vaddr:08X} vsize=0x{vsize:X} rsize=0x{rsize:X}")

    # 1. Resolve function starts, callers, vtables, and constructors for known explosion sites
    discovered_vtables: set[int] = set()
    discovered_ctors: list[tuple[int, int]] = []  # (vtable, ref_va)

    out.append("\n=== 1. KNOWN EXPLOSION/DESTRUCT CLASS FUNCTIONS, VTABLES & CONSTRUCTORS ===")
    for lbl, site in KNOWN_SITES:
        fn_start = xbe.find_func_start(site, 0x500)
        callers = xbe.find_callers(fn_start)
        vts = xbe.find_vtable_for_func(fn_start)
        out.append(f"\n--- {lbl} -> fn_start=0x{fn_start:08X} (callers={len(callers)}: "
                   + ", ".join(f"0x{c:08X}" for c in callers[:10]) + ") ---")
        for entry_va, vt_start in vts:
            discovered_vtables.add(vt_start)
            slot = (entry_va - vt_start) // 4
            out.append(f"  vtable=0x{vt_start:08X} slot={slot} (entry=0x{entry_va:08X})")
            vt_refs = xbe.find_imm32_refs(vt_start, ".text")
            out.append(f"    .text refs to vtable ({len(vt_refs)}): "
                       + ", ".join(f"0x{r:08X}" for r in vt_refs[:16]))
            for r in vt_refs[:6]:
                c_fn = xbe.find_func_start(r, 0x200)
                c_callers = xbe.find_callers(c_fn)
                discovered_ctors.append((vt_start, c_fn))
                out.append(f"      ctor/ref fn=0x{c_fn:08X} callers({len(c_callers)}): "
                           + ", ".join(f"0x{cc:08X}" for cc in c_callers[:12]))
        # Dump short disassembly of the function start (or around site if huge)
        dis_end = min(fn_start + 0x160, max(site + 0x30, fn_start + 0x100))
        out.extend(disasm(md, xbe, fn_start, dis_end, limit=80))

    # 2. Disassemble unique constructors & their top callers (actual factories / spawners!)
    seen_ctors: set[int] = set()
    out.append("\n=== 2. CONSTRUCTORS & THEIR CALLERS (SPAWN CANDIDATES) ===")
    for vt_start, c_fn in discovered_ctors:
        if c_fn in seen_ctors:
            continue
        seen_ctors.add(c_fn)
        out.append(f"\n--- ctor fn=0x{c_fn:08X} (vtable=0x{vt_start:08X}) ---")
        out.extend(disasm(md, xbe, c_fn, c_fn + 0x180, limit=70))
        c_callers = xbe.find_callers(c_fn)
        for cc in c_callers[:4]:
            cf = xbe.find_func_start(cc, 0x300)
            out.append(f"  -- caller fn=0x{cf:08X} (call @ 0x{cc:08X}) --")
            out.extend(disasm(md, xbe, max(cf, cc - 0x60), cc + 0x30, limit=40))

    # 3. Also check vtable contents around each discovered vtable (first 16 slots)
    out.append("\n=== 3. DISCOVERED VTABLE SLOTS ===")
    for vt in sorted(discovered_vtables):
        raw = xbe.read_va(vt, 16 * 4)
        ptrs = [struct.unpack_from("<I", raw, i * 4)[0] for i in range(len(raw) // 4)]
        out.append(f"  vtable 0x{vt:08X}: " + " ".join(f"{p:08X}" for p in ptrs))

    # 4. Scan callers of TriggerDestruct (0x14A3B0) & its own caller 0x14D067
    out.append("\n=== 4. TriggerDestruct (0x0014A3B0) & caller (0x0014D067) ===")
    out.extend(disasm(md, xbe, 0x0014A3B0, 0x0014A500, limit=80))
    td_call_fn = xbe.find_func_start(0x0014D067, 0x300)
    out.append(f"\n--- caller of TriggerDestruct @ 0x0014D067 (fn=0x{td_call_fn:08X}) ---")
    out.extend(disasm(md, xbe, max(td_call_fn, 0x0014D000), 0x0014D0C0, limit=60))

    # 5. Scan 0x001E1300..0x001E15C0 & 0x001E1800..0x001E1A00 (prop pool/factory neighbors!)
    out.append("\n=== 5. PROP NEIGHBORS (0x001E1480..0x001E15C0 & 0x001E1800..0x001E1960) ===")
    out.append("--- 0x001E1480..0x001E15C0 ---")
    out.extend(disasm(md, xbe, 0x001E1480, 0x001E15C0, limit=90))
    out.append("--- 0x001E1800..0x001E1960 ---")
    out.extend(disasm(md, xbe, 0x001E1800, 0x001E1960, limit=90))

    # 6. Check global manager 0x002D0D60 references near 0x00208F00 and across .text
    grefs = xbe.find_imm32_refs(0x002D0D60, ".text")
    out.append(f"\n=== 6. GLOBAL 0x002D0D60 REFS ({len(grefs)}): "
               + ", ".join(f"0x{r:08X}" for r in grefs[:25]))

    # 7. Check who calls functions near 0x001E0D00..0x001E3200 that take prop_def or world
    out.append("\n=== 7. HIGH-FAN-IN FUNCTIONS IN 0x001E0D00..0x001E3200 ===")
    sec = xbe.section_bytes(".text")
    if sec:
        vaddr, raw = sec
        counts: dict[int, int] = {}
        idx = 0
        while True:
            idx = raw.find(b"\xe8", idx)
            if idx == -1 or idx + 5 > len(raw):
                break
            rel = struct.unpack_from("<i", raw, idx + 1)[0]
            tgt = (vaddr + idx + 5 + rel) & 0xFFFFFFFF
            if 0x001E0D00 <= tgt < 0x001E3200:
                counts[tgt] = counts.get(tgt, 0) + 1
            idx += 1
        for tgt, cnt in sorted(counts.items(), key=lambda kv: -kv[1])[:40]:
            out.append(f"  0x{tgt:08X}: {cnt:3d} callers")

    # 8. Scan base-40 prop/vehicle/barrel/tank/car/truck hashes in .rdata/.data
    out.append("\n=== 8. BASE-40 PROP/VEHICLE/DESTRUCT HASHES IN .rdata/.data ===")
    for va, val, s in xbe.scan_b40_data():
        out.append(f"  0x{va:08X}: {s!r:16s} (hi=0x{val>>32:08X} lo=0x{val&0xFFFFFFFF:08X})")

    # 9. Scan ASCII strings for prop/vehicle/spawn/car/truck/barrel/tank/fuel/oil + xrefs
    out.append("\n=== 9. ASCII PROP/VEHICLE/SPAWN STRINGS & .text XREFS ===")
    for va, s in xbe.scan_ascii_data():
        xrefs = xbe.find_imm32_refs(va, ".text")
        if xrefs:
            xr_str = ", ".join(f"0x{x:08X}" for x in xrefs[:8])
            out.append(f"  0x{va:08X}: {s!r}  xrefs=[{xr_str}]")
        else:
            out.append(f"  0x{va:08X}: {s!r}")

    # 10. Check .text pushes/xrefs to EXP_CARZZZZZ/EXP_TRUCKZZZ/EXP_BUILDZZZ/DESTRUCT
    out.append("\n=== 10. REFS TO ROUND-3 KEY HASHES ===")
    key_hashes = [
        ("EXP_CARZZZZZ", 0x684C1291, 0xFE416F96),
        ("EXP_TRUCKZZZ", 0x684C152A, 0xC303D996),
        ("EXP_BUILDZZZ", 0x684C127E, 0xB24A9396),
        ("DESTRUCT", 0x5FB8CA90, 0x79D38000),
    ]
    for name, hi, lo in key_hashes:
        h_refs = xbe.find_imm32_refs(hi, ".text")
        l_refs = xbe.find_imm32_refs(lo, ".text")
        d_refs = xbe.find_imm32_refs(hi, ".rdata") + xbe.find_imm32_refs(hi, ".data")
        out.append(f"  {name}: text_hi={[hex(x) for x in h_refs[:10]]} text_lo={[hex(x) for x in l_refs[:10]]} data_hi={[hex(x) for x in d_refs[:10]]}")

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines, {len(discovered_vtables)} vtables, {len(seen_ctors)} ctors)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
