#!/usr/bin/env python3
"""Run the recomp's `prepare` step on an IPS-patched copy of the ROM, in memory.

The clean ROM is validated first with the recomp's own retail check (size,
SHA-1, SHA-256, header). The IPS patches are then applied to an in-memory copy
and the unchanged upstream `prepare_rom()` extracts ARM9/ARM7/overlays from it,
so the recompiler generates banks from the patched code.

The ROM file on disk is never modified.

Usage (inside WSL):
  python3 tools/prepare_patched.py --recomp ~/dos-mister/src/cdos-nintendods-recomp \
      --ips patches/dos_no_required_touch_screen_v1.1.ips [--ips more.ips ...]
"""

from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path


def parse_ips(data: bytes) -> list[tuple[int, bytes]]:
    """Return the IPS records as (offset, bytes) in file order."""
    if data[:5] != b"PATCH":
        raise ValueError("not an IPS file (missing PATCH header)")
    records: list[tuple[int, bytes]] = []
    p = 5
    while True:
        if p + 3 > len(data):
            raise ValueError("IPS truncated before EOF marker")
        if data[p:p + 3] == b"EOF":
            break
        off = int.from_bytes(data[p:p + 3], "big")
        size = int.from_bytes(data[p + 3:p + 5], "big")
        p += 5
        if size == 0:  # RLE record
            run = int.from_bytes(data[p:p + 2], "big")
            records.append((off, bytes([data[p + 2]]) * run))
            p += 3
        else:
            records.append((off, data[p:p + size]))
            p += size
    return records


def apply_ips(rom: bytearray, records: list[tuple[int, bytes]]) -> None:
    for off, payload in records:
        if off + len(payload) > len(rom):
            raise ValueError(f"IPS record at 0x{off:X} would grow the ROM; not supported")
        rom[off:off + len(payload)] = payload


class _InMemoryRom:
    """Stands in for the Path that prepare_rom() reads (it uses .read_bytes() and .name)."""

    def __init__(self, name: str, data: bytes) -> None:
        self.name = name
        self._data = data

    def read_bytes(self) -> bytes:
        return self._data


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--recomp", required=True, type=Path, help="cdos-nintendods-recomp checkout")
    ap.add_argument("--rom", type=Path, help="clean USA ROM (default: the recomp's ../Roms path)")
    ap.add_argument("--ips", action="append", default=[], type=Path, help="IPS patch, applied in order")
    ap.add_argument("--out", type=Path, help="output dir (default: <recomp>/generated/inputs)")
    args = ap.parse_args()

    recomp = args.recomp.expanduser().resolve()
    sys.path.insert(0, str(recomp / "tools"))
    import prepare_rom  # the recomp's own module

    rom_path = (args.rom or prepare_rom.DEFAULT_ROM).expanduser()
    out_dir = (args.out or recomp / "generated" / "inputs").expanduser()

    clean = rom_path.read_bytes()
    prepare_rom.validate_retail_rom(clean)  # raises unless it is the exact retail dump

    patched = bytearray(clean)
    applied = []
    for ips_path in args.ips:
        data = ips_path.read_bytes()
        records = parse_ips(data)
        apply_ips(patched, records)
        applied.append({"file": ips_path.name, "sha1": hashlib.sha1(data).hexdigest(), "records": len(records)})
        print(f"[ips] {ips_path.name}: {len(records)} records")

    # Header and file tables must be untouched: prepare_rom re-parses them from the patched copy.
    if bytes(patched[:0x200]) != clean[:0x200]:
        raise ValueError("an IPS patch changes the ROM header; not supported by this step")

    # prepare_rom() re-validates the hashes, which a patched ROM can't pass. The clean
    # dump was validated above, so for the patched copy only re-parse the header.
    prepare_rom.validate_retail_rom = prepare_rom.parse_nds_header
    manifest = prepare_rom.prepare_rom(_InMemoryRom(rom_path.name, bytes(patched)), out_dir)

    manifest["ips_patches"] = applied
    manifest["patched_rom_sha1"] = hashlib.sha1(patched).hexdigest()
    (out_dir / "overlays_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8", newline="\n")

    print(f"[prepare-patched] OK: ARM9 sha1={manifest['arm9']['sha1']}, patched ROM sha1={manifest['patched_rom_sha1']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
