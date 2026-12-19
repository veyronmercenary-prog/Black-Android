#!/usr/bin/env python3
"""Read-only Xbox XBE analyzer for Black (USA).

Parses XBE sections, extracts keyword-matched strings and immediate 32-bit xrefs,
and disassembles key already-known hook targets plus high-signal xref functions.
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

KEYWORDS = re.compile(
    r"(explos|blast|detonat|grenade|m203|grl|rpg|rocket|missile|"
    r"fuel|petrol|gas|diesel|tank|barrel|drum|oil|truck|car|vehic|"
    r"tivliz|asylum|spawn|createprop|prop|destruct|destroy|break|"
    r"collapse|building|shatter|debris|fire|flame|smoke|flare|"
    r"ammo|reload|weapon|muzzle|proj|impact|ragdoll|airstrike)",
    re.IGNORECASE,
)

# High-value known guest addresses from config/game.toml and src/game/*.cpp
KNOWN_TARGETS = [
    ("sub_001EEFD0 (weapon update / wait / reload)", 0x001EEFD0, 0x360),
    ("0x001EFBBB (ammo decrement snippet)", 0x001EFB60, 0x160),
    ("sub_001E8830 (char anim event / grenade throw)", 0x001E8830, 0x1C0),
    ("sub_001E74B0 (soldier bullet hit)", 0x001E74B0, 0x180),
    ("sub_001F0860 (player weapon update)", 0x001F0860, 0x1E0),
    ("sub_00165300 (explosion flares draw)", 0x00165300, 0x100),
    ("sub_0015F2E0 (wall impact dust)", 0x0015F2E0, 0x100),
]

# Strings that deserve automatic disassembly of referencing functions
PRIORITY_STR = re.compile(
    r"(explos|detonat|spawn|barrel|fuel|tank|truck|car\b|destruct|destroy|rpg|m203|grl|grenade)",
    re.IGNORECASE,
)

MAX_STRINGS = 450
MAX_XREF_FUNCS = 40
MAX_FUNC_BYTES = 0x180


def read_cstr(buf: bytes, off: int, max_len: int = 128) -> str:
    end = buf.find(b"\x00", off, min(len(buf), off + max_len))
    if end == -1:
        end = min(len(buf), off + max_len)
    raw = buf[off:end]
    return raw.decode("ascii", errors="ignore")


class Xbe:
    def __init__(self, path: str) -> None:
        with open(path, "rb") as f:
            self.data = f.read()
        if len(self.data) < 0x180 or self.data[:4] != b"XBEH":
            raise ValueError("not a valid XBEH image")
        self.base_addr = struct.unpack_from("<I", self.data, 0x104)[0]
        self.num_sections = struct.unpack_from("<I", self.data, 0x11C)[0]
        self.sec_hdrs_va = struct.unpack_from("<I", self.data, 0x120)[0]
        self.entry_raw = struct.unpack_from("<I", self.data, 0x128)[0]
        self.entry_va = self.entry_raw ^ 0xA8FC57AB  # retail XOR key
        self.sections = []
        hdr_off = self.sec_hdrs_va - self.base_addr
        for i in range(self.num_sections):
            off = hdr_off + i * 56
            if off + 56 > len(self.data):
                break
            flags, vaddr, vsize, raddr, rsize, name_va = struct.unpack_from(
                "<IIIIII", self.data, off
            )
            name = read_cstr(self.data, name_va - self.base_addr, 32)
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


def find_strings(xbe: Xbe) -> list[tuple[int, str, str]]:
    found = []
    seen = set()
    str_re = re.compile(rb"[\x20-\x7e]{3,96}\x00")
    for s in xbe.sections:
        if xbe.is_exec_section(s):
            continue
        raw = xbe.data[s["raddr"] : s["raddr"] + s["rsize"]]
        for m in str_re.finditer(raw):
            text = m.group(0)[:-1].decode("ascii", errors="ignore").strip()
            if not KEYWORDS.search(text):
                continue
            va = s["vaddr"] + m.start()
            if va in seen:
                continue
            seen.add(va)
            found.append((va, s["name"], text))
            if len(found) >= MAX_STRINGS:
                return found
    return found


def build_imm_xrefs(xbe: Xbe, targets: set[int]) -> dict[int, list[int]]:
    """Fast scan of executable sections for 32-bit immediate pointers to target VAs."""
    xrefs: dict[int, list[int]] = defaultdict(list)
    if not targets:
        return xrefs
    min_va = min(targets)
    max_va = max(targets)
    for s in xbe.sections:
        if not xbe.is_exec_section(s):
            continue
        raw = xbe.data[s["raddr"] : s["raddr"] + s["rsize"]]
        base = s["vaddr"]
        end = len(raw) - 4
        # Check every byte offset (x86 immediates are unaligned)
        mv = memoryview(raw)
        for off in range(0, end):
            val = struct.unpack_from("<I", mv, off)[0]
            if min_va <= val <= max_va and val in targets:
                op = raw[off - 1] if off >= 1 else 0
                # Filter common x86 instructions carrying a 32-bit immediate/addr
                if op in (0x68, 0xB8, 0xB9, 0xBA, 0xBB, 0xBC, 0xBD, 0xBE, 0xBF, 0xC7, 0x05, 0x15, 0x25, 0x35, 0x3D):
                    xrefs[val].append(base + off - 1)
                elif off >= 2 and raw[off - 2] in (0x8B, 0x89, 0x8D, 0xC7, 0xFF, 0x81, 0x83, 0x0F):
                    xrefs[val].append(base + off - 2)
    return xrefs


def find_func_start(xbe: Xbe, va: int) -> int:
    """Best-effort function start search backwards to padding or common prologue."""
    s = xbe.section_of_va(va)
    if not s:
        return va
    start_lim = max(s["vaddr"], va - 0x600)
    raw = xbe.read_va(start_lim, va - start_lim + 1)
    if not raw:
        return va
    for i in range(len(raw) - 3, 0, -1):
        # Classic push ebp; mov ebp, esp
        if raw[i : i + 3] == b"\x55\x8b\xec":
            return start_lim + i
        # Preceded by at least two int3 / nop padding bytes
        if i >= 2 and raw[i - 2 : i] in (b"\xcc\xcc", b"\x90\x90") and raw[i] not in (0xCC, 0x90):
            return start_lim + i
    return max(s["vaddr"], va - 0x40)


def disasm_range(md, xbe: Xbe, va: int, max_bytes: int, stop_at_ret: bool = True) -> list[str]:
    code = xbe.read_va(va, max_bytes)
    if not code:
        return [f"  <unreadable VA 0x{va:08X}>"]
    lines = []
    seen_ret = False
    for ins in md.disasm(code, va):
        lines.append(f"  {ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}")
        if stop_at_ret and ins.mnemonic in ("ret", "retn"):
            seen_ret = True
            # allow trailing alignment only if next is not padding
            if len(lines) >= 6:
                break
        if ins.mnemonic == "int3" and len(lines) >= 2:
            break
    if not lines:
        lines.append(f"  <disasm empty at 0x{va:08X}>")
    elif stop_at_ret and not seen_ret:
        lines.append("  ... (truncated)")
    return lines


def find_direct_callers(xbe: Xbe, target_va: int, limit: int = 12) -> list[int]:
    """Find E8 rel32 direct calls to target_va."""
    callers = []
    for s in xbe.sections:
        if not xbe.is_exec_section(s):
            continue
        raw = xbe.data[s["raddr"] : s["raddr"] + s["rsize"]]
        base = s["vaddr"]
        idx = 0
        while True:
            idx = raw.find(b"\xe8", idx)
            if idx == -1 or idx + 5 > len(raw):
                break
            rel = struct.unpack_from("<i", raw, idx + 1)[0]
            dest = (base + idx + 5 + rel) & 0xFFFFFFFF
            if dest == target_va:
                callers.append(base + idx)
                if len(callers) >= limit:
                    return callers
            idx += 1
    return callers


def main() -> int:
    if len(sys.argv) < 3:
        print("usage: scan_xbe.py <default.xbe> <out.txt>", file=sys.stderr)
        return 2
    xbe_path, out_path = sys.argv[1], sys.argv[2]
    xbe = Xbe(xbe_path)
    out = []
    out.append(f"XBE size: {len(xbe.data)} bytes")
    out.append(f"Base VA:  0x{xbe.base_addr:08X}")
    out.append(f"Entry VA: 0x{xbe.entry_va:08X} (retail key)")
    out.append(f"Sections ({len(xbe.sections)}):")
    for s in xbe.sections:
        out.append(
            f"  {s['name']:10s} VA=0x{s['vaddr']:08X} VSize=0x{s['vsize']:06X} "
            f"Raw=0x{s['raddr']:06X} RSize=0x{s['rsize']:06X} Flags=0x{s['flags']:08X}"
        )

    out.append("\n=== MATCHED STRINGS ===")
    strings = find_strings(xbe)
    str_map = {va: (sec, txt) for va, sec, txt in strings}
    xrefs = build_imm_xrefs(xbe, set(str_map.keys()))

    for va, sec, txt in strings:
        refs = xrefs.get(va, [])
        ref_str = ", ".join(f"0x{r:08X}" for r in refs[:6])
        if len(refs) > 6:
            ref_str += f" (+{len(refs) - 6})"
        out.append(f"  0x{va:08X} [{sec}] {txt!r}" + (f"  <- {ref_str}" if ref_str else ""))

    if Cs is None:
        out.append("\n(capstone not installed; skipping disassembly)")
    else:
        md = Cs(CS_ARCH_X86, CS_MODE_32)
        out.append("\n=== KNOWN HOOK TARGETS (CALLERS + DISASM) ===")
        for label, va, size in KNOWN_TARGETS:
            callers = find_direct_callers(xbe, va)
            cstr = ", ".join(f"0x{c:08X}" for c in callers) if callers else "none"
            out.append(f"\n--- {label} @ 0x{va:08X} (callers: {cstr}) ---")
            out.extend(disasm_range(md, xbe, va, size, stop_at_ret=True))

        out.append("\n=== PRIORITY XREF FUNCTIONS ===")
        seen_funcs = set()
        for va, sec, txt in strings:
            if not PRIORITY_STR.search(txt):
                continue
            for ref in xrefs.get(va, [])[:2]:
                fstart = find_func_start(xbe, ref)
                if fstart in seen_funcs:
                    continue
                seen_funcs.add(fstart)
                out.append(f"\n--- fn ~0x{fstart:08X} (ref 0x{ref:08X} -> 0x{va:08X} {txt!r}) ---")
                out.extend(disasm_range(md, xbe, fstart, MAX_FUNC_BYTES, stop_at_ret=True))
                if len(seen_funcs) >= MAX_XREF_FUNCS:
                    break
            if len(seen_funcs) >= MAX_XREF_FUNCS:
                break

    os.makedirs(os.path.dirname(out_path) or ".", exist_ok=True)
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out) + "\n")
    print(f"Wrote {out_path} ({len(out)} lines, {len(strings)} strings matched)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
