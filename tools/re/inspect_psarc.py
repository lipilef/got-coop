#!/usr/bin/env python3
"""
Read-only PlayStation Archive (.psarc) header & manifest inspector for Ghost of Tsushima PC.
Supports zlib-compressed manifests; safely reports lzma/oodle/other archives without modifying files.
"""

from __future__ import annotations

import json
import struct
import sys
import zlib
from pathlib import Path

DEFAULT_PSARC_DIR = Path(
    r"C:\Program Files (x86)\Steam\steamapps\common\Ghost of Tsushima DIRECTOR'S CUT\cache_pc\psarc"
)

KEYWORDS = ("legend", "coop", "story", "mission", "izuhara", "toyotama", "kamiagata", "iki", "world", "net", "lobby")


def parse_dsar_header(path: Path, hdr: bytes) -> dict:
    # Nixxes DirectStorage Archive wrapper (DSAR)
    # 0x00: magic "DSAR", 0x04: ver_major(u16) ver_minor(u16)
    # 0x08: block_count(u32), 0x0C: data_offset(u32), 0x10: uncompressed_size(u64)
    ver_major, ver_minor, block_count, data_off, uncomp_sz = struct.unpack_from("<HHIIQ", hdr, 4)
    comp_map = {0: "raw", 1: "raw?", 2: "zlib", 3: "lz4/directstorage"}
    comp_hint = "unknown"
    with path.open("rb") as f:
        if block_count > 0:
            f.seek(32)
            first_blk = f.read(32)
            if len(first_blk) >= 25:
                comp_byte = first_blk[24]
                comp_hint = comp_map.get(comp_byte, f"type_{comp_byte}")
    return {
        "file": path.name,
        "format": "DSAR (Nixxes DirectStorage)",
        "size_bytes": path.stat().st_size,
        "uncompressed_size": uncomp_sz,
        "version": f"{ver_major}.{ver_minor}",
        "compression": comp_hint,
        "data_offset": data_off,
        "block_count": block_count,
        "keyword_hits": [],
    }


def parse_psarc_header(path: Path) -> dict:
    with path.open("rb") as f:
        hdr = f.read(32)
        if len(hdr) < 32:
            raise ValueError("File too small for PSARC header")
        if hdr[:4] == b"DSAR":
            return parse_dsar_header(path, hdr)
        magic, ver_major, ver_minor, comp, toc_len, toc_entry_sz, toc_entries, block_sz, flags = struct.unpack(
            ">4sHH4sIIIII", hdr
        )
        if magic != b"PSAR":
            raise ValueError(f"Invalid magic: {magic!r}")
        comp_str = comp.decode("ascii", "ignore")

        info: dict = {
            "file": path.name,
            "size_bytes": path.stat().st_size,
            "version": f"{ver_major}.{ver_minor}",
            "compression": comp_str,
            "toc_length": toc_len,
            "toc_entry_size": toc_entry_sz,
            "toc_entries": toc_entries,
            "block_size": block_sz,
            "archive_flags": flags,
            "manifest_samples": [],
            "keyword_hits": [],
        }

        if toc_entries == 0 or toc_entry_sz < 30:
            return info

        toc_raw = f.read(toc_len - 32)
        # First entry is always the manifest list of filenames
        first_entry = toc_raw[:toc_entry_sz]
        _md5 = first_entry[:16]
        zblock_idx = struct.unpack(">I", first_entry[16:20])[0]
        uncomp_sz = int.from_bytes(first_entry[20:25], "big")
        offset = int.from_bytes(first_entry[25:30], "big")

        if comp_str == "zlib" and uncomp_sz > 0 and uncomp_sz < 16 * 1024 * 1024:
            blocks_off = toc_entries * toc_entry_sz
            if block_sz <= 0x10000:
                b_entry_sz = 2
            elif block_sz <= 0x1000000:
                b_entry_sz = 3
            else:
                b_entry_sz = 4

            num_blocks = (uncomp_sz + block_sz - 1) // block_sz
            data_parts: list[bytes] = []
            cur_off = offset
            for b in range(num_blocks):
                pos = blocks_off + (zblock_idx + b) * b_entry_sz
                if pos + b_entry_sz > len(toc_raw):
                    break
                c_sz = int.from_bytes(toc_raw[pos : pos + b_entry_sz], "big")
                f.seek(cur_off)
                if c_sz == 0:
                    raw = f.read(block_sz)
                    data_parts.append(raw)
                else:
                    raw = f.read(c_sz)
                    try:
                        data_parts.append(zlib.decompress(raw))
                    except zlib.error:
                        data_parts.append(raw)
                cur_off += block_sz if c_sz == 0 else c_sz

            manifest_bytes = b"".join(data_parts)[:uncomp_sz]
            lines = [ln.strip() for ln in manifest_bytes.decode("utf-8", "ignore").splitlines() if ln.strip()]
            info["manifest_count"] = len(lines)
            info["manifest_samples"] = lines[:10]
            info["keyword_hits"] = [ln for ln in lines if any(k in ln.lower() for k in KEYWORDS)][:25]

    return info


def main() -> int:
    psarc_dir = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_PSARC_DIR
    out_path = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parents[2] / "docs" / "psarc_summary.json"
    if not psarc_dir.exists():
        print(f"ERROR: psarc dir not found: {psarc_dir}", file=sys.stderr)
        return 1

    targets = sorted(psarc_dir.glob("gapack_misc_*.psarc"))
    results = []
    for p in targets:
        try:
            info = parse_psarc_header(p)
            results.append(info)
            hits = len(info.get("keyword_hits", []))
            entries = info.get("toc_entries", info.get("block_count", 0))
            blk = info.get("block_size", info.get("data_offset", 0))
            fmt = info.get("format", "PSARC")
            print(
                f"  {info['file']:24s} [{fmt:27s}] v{info['version']} comp={info['compression']:17s} "
                f"cnt={entries:6d} off/blk={blk:8d}"
            )
        except Exception as exc:
            print(f"  {p.name:24s} ERROR: {exc}")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text(json.dumps({"directory": str(psarc_dir), "archives": results}, indent=2), encoding="utf-8")
    print(f"[PSARC] Wrote {out_path} ({len(results)} archives inspected)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
