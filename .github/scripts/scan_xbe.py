#!/usr/bin/env python3
"""Targeted Xbox XBE analyzer for Black (USA) round 5: EXACT Prop/Vehicle Spawner ABI.

Dumps exact disassembly of:
  1. World object/prop spawner loop around 0x001D84C0 (0x001D8300..0x001D88E0) + its
     function start & callers.
  2. Prop init functions 0x001C9790 (explosive prop) and 0x001C8450 (sibling prop).
  3. Allocator 0x001F3FC0 (exact ABI) & prop explosion helper 0x001B7720 / 0x001BF670.
  4. Vehicle / Building / Tank / Drum string block (0x00290360..0x00290500) and
     handler at 0x00143050..0x001431B0.
  5. Every .text reference to slot 112 (0x1C0) & prop array struct offsets.
"""

from __future__ import annotations

import os
import re
import struct
import sys

from capstone import CS_ARCH_X86, CS_MODE_32, Cs

RANGES = [
    ("Prop/obj loader 0x001D8400..0x001D88E0", 0x001D8400, 0x001D88E0, 320),
    ("Prop init 0x001C9790 (vtable 0x28EE28)", 0x001C9790, 0x001C9980, 140),
    ("Prop init 0x001C8450 (vtable 0x28ED40)", 0x001C8450, 0x001C8620, 120),
    ("Allocator 0x001F3FC0", 0x001F3FC0, 0x001F4080, 60),
    ("Vehicle/Building/Destruction 0x00143040", 0x00143040, 0x001431C0, 100),
    ("Prop vtable slot 1 (0x001BF670)", 0x001BF670, 0x001BF760, 70),
    ("Prop copy/reset near 0x001C9500..0x001C9790", 0x001C9550, 0x001C9790, 130),
    ("Prop clone/reset near 0x001C9980..0x001C9B20", 0x001C9980, 0x001C9B20, 90),
    ("World prop init caller check 0x001D8200..0x001D8400", 0x001D8200, 0x001D8400, 140),
    ("Vehicle/heavy spawn neighbor 0x001CE1F0", 0x001CE1F0, 0x001CE2E0, 65),
    ("World object creator 0x001DDEF0 (used at 0x1E14B2)", 0x001DDEF0, 0x001DDFF0, 65),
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

    def find_func_start(self, va: int, max_back: int = 0x1000) -> int:
        sec = self.section_bytes(".text")
        if not sec:
            return va
        tv, raw = sec
        cur = va - tv
        lo = max(1, cur - max_back)
        for i in range(cur, lo - 1, -1):
            if raw[i - 1] in (0xCC, 0x90) and raw[i] not in (0xCC, 0x90):
                # ensure at least 2 pad bytes or valid prologue
                if (i >= 2 and raw[i - 2] in (0xCC, 0x90)) or raw[i] in (0x55, 0x53, 0x56, 0x57, 0x81, 0x83, 0x8B):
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

    out.append("=== ROUND 5: EXACT PROP / VEHICLE SPAWNER ABI ===")

    # 1. Exact start & callers of the loader containing 0x001D84C0
    loader_start = xbe.find_func_start(0x001D84C0, 0x1500)
    loader_callers = xbe.find_callers(loader_start)
    out.append(f"Loader fn containing 0x001D84C0: start=0x{loader_start:08X}, callers({len(loader_callers)}): "
               + ", ".join(f"0x{c:08X}" for c in loader_callers))
    out.append(f"\n--- Loader prologue (0x{loader_start:08X}..0x{loader_start+0x120:08X}) ---")
    out.extend(disasm(md, xbe, loader_start, loader_start + 0x120, limit=80))
    for cc in loader_callers[:4]:
        out.append(f"\n--- Loader caller @ 0x{cc:08X} ---")
        out.extend(disasm(md, xbe, cc - 0x40, cc + 0x30, limit=40))

    # 2. Exact callers of 0x001C9790 and 0x001C8450 and 0x001CE1F0 and 0x001DDEF0
    out.append("\n=== CALLERS OF KEY PROP FUNCTIONS ===")
    for lbl, va in [
        ("0x001C9790 (explosive prop init)", 0x001C9790),
        ("0x001C8450 (sibling prop init)", 0x001C8450),
        ("0x001CE1F0 (register/add prop?)", 0x001CE1F0),
        ("0x001DDEF0 (create/spawn?)", 0x001DDEF0),
        ("0x001E1790 (prop explode)", 0x001E1790),
        ("0x001E1520 (prop hit/explode)", 0x001E1520),
    ]:
        cs = xbe.find_callers(va)
        out.append(f"  {lbl}: {len(cs)} callers -> " + ", ".join(f"0x{c:08X}" for c in cs[:16]))

    # 3. Extract ALL vtables assigned inside 0x001D8400..0x001D8900 and dump their first 8 slots
    out.append("\n=== VTABLES ASSIGNED IN 0x001D8400..0x001D8900 ===")
    code = xbe.read_va(0x001D8400, 0x500)
    seen_vt = set()
    for ins in md.disasm(code, 0x001D8400):
        m = re.search(r"dword ptr \[[^\]]+\], (0x28[0-9a-f]{4})", ins.op_str)
        if m:
            vt = int(m.group(1), 16)
            if vt not in seen_vt:
                seen_vt.add(vt)
                raw = xbe.read_va(vt, 8 * 4)
                ptrs = [struct.unpack_from("<I", raw, i * 4)[0] for i in range(len(raw) // 4)]
                out.append(f"  @0x{ins.address:08X} -> vtable 0x{vt:08X}: " + " ".join(f"{p:08X}" for p in ptrs))

    # 4. Also check 0x001D84C0..0x001D88E0 jump table / case dispatch!
    out.append("\n=== TARGETED DISASSEMBLY ===")
    for lbl, s_va, e_va, lim in RANGES:
        out.append(f"\n--- {lbl} (0x{s_va:08X}..0x{e_va:08X}) ---")
        out.extend(disasm(md, xbe, s_va, e_va, limit=lim))

    # 5. Dump ALL ASCII strings in 0x00290360..0x00290500 (prop/vehicle/drum/tank categories!)
    out.append("\n=== ASCII STRINGS 0x00290360..0x00290500 ===")
    sraw = xbe.read_va(0x00290360, 0x1A0)
    for m in re.finditer(rb"[\x20-\x7e]{2,48}", sraw):
        va = 0x00290360 + m.start()
        s = m.group(0).decode("ascii", errors="ignore")
        xrefs = xbe.find_imm32_refs(va, ".text")
        xr = (" xrefs=" + ",".join(f"0x{x:08X}" for x in xrefs[:6])) if xrefs else ""
        out.append(f"  0x{va:08X}: {s!r}{xr}")

    # 6. Find EVERY .text reference to 0x001C0 (slot 112: prop explode!)
    sec = xbe.section_bytes(".text")
    if sec:
        vaddr, raw = sec
        hits = []
        # call dword ptr [reg + 0x1c0] -> FF 90/91/92/93/96/97 C0 01 00 00
        for op2 in (0x90, 0x91, 0x92, 0x93, 0x96, 0x97):
            needle = bytes([0xFF, op2, 0xC0, 0x01, 0x00, 0x00])
            idx = 0
            while True:
                idx = raw.find(needle, idx)
                if idx == -1:
                    break
                hits.append(vaddr + idx)
                idx += 1
        out.append(f"\n=== VIRTUAL CALLS TO slot 112 (+0x1C0) ({len(hits)}): "
                   + ", ".join(f"0x{h:08X}" for h in sorted(hits)[:20]))

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
