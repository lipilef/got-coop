#!/usr/bin/env python3
"""
Static PE64 & RIP-relative xref analyzer for GhostOfTsushima.exe (read-only).
Generates docs/offsets_1053.9.1110.1020.json and docs/RE_BINARY_MAP.md.
"""

from __future__ import annotations

import json
import os
import re
import struct
import sys
from pathlib import Path

DEFAULT_GAME_EXE = Path(
    r"C:\Program Files (x86)\Steam\steamapps\common\Ghost of Tsushima DIRECTOR'S CUT\GhostOfTsushima.exe"
)

ANCHORS: list[tuple[str, str]] = [
    ("pspc_sdk_dll", "PsPcSdk.dll"),
    ("sce_pspc_init", "scePsPcInitialize"),
    ("sce_pspc_init_internal", "scePsPcInitializeInternal"),
    ("sce_pspc_supported", "scePsPcIsSupportedPlatform"),
    ("sce_pspc_terminate", "scePsPcTerminate"),
    ("sce_pspc_collection", "scePsPcSetDeviceDataCollectionSetting"),
    ("sce_pspc_hook", "scePsPcHookApiCall"),
    ("psn_session_created", "psn:sessionManager:playerSession:created"),
    ("psn_leader_updated", "psn:sessionManager:ps:leader:updated"),
    ("psn_non_psn_leader", "psn:sessionManager:ps:nonPsnLeader:updated"),
    ("psn_players_created", "psn:sessionManager:ps:m:players:created"),
    ("psn_players_deleted", "psn:sessionManager:ps:m:players:deleted"),
    ("psn_session_message", "psn:sessionManager:ps:sessionMessage:created"),
    ("psn_invitations", "psn:sessionManager:ps:invitations:created"),
    ("npweb_spage", "CNpwebRequest::SPage"),
    ("usermgr_cpp", r"d:\g1\code\ne\usermgr.cpp"),
    ("network_manager", "NetworkManager"),
    ("network_snapshots", "NetworkSnapshots"),
    ("network_dyn_dirty", "NetworkDynDirty"),
    ("prediction_manager", "PredictionManager"),
    ("np_signaling", "NpSignaling"),
    ("ps_net", "PSNet"),
    ("legends_manager", "LEGENDS_MANAGER"),
    ("legends_arena", "LEGENDS_ARENA"),
    ("legends_wormhole", "LEGENDS_WORMHOLE"),
    ("coop_boundary_volume", "COOP_BOUNDARY_VOLUME"),
    ("island_izuhara", "IzuharaIsland"),
    ("island_toyotama", "ToyotamaIsland"),
    ("island_kamiagata", "KamiagataIsland"),
    ("island_iki", "IkiIsland"),
    ("steam_net_sockets_012", "SteamNetworkingSockets012"),
    ("steam_net_utils_004", "SteamNetworkingUtils004"),
    ("steam_user_023", "SteamUser023"),
    ("steam_friends_017", "SteamFriends017"),
]


class PEImage:
    def __init__(self, path: Path) -> None:
        self.path = path
        self.data = path.read_bytes()
        if self.data[:2] != b"MZ":
            raise ValueError("Not a valid MZ/PE file")
        self.pe_off = struct.unpack_from("<I", self.data, 0x3C)[0]
        if self.data[self.pe_off : self.pe_off + 4] != b"PE\x00\x00":
            raise ValueError("Invalid PE signature")
        self.machine, self.num_sections = struct.unpack_from("<HH", self.data, self.pe_off + 4)
        self.timestamp = struct.unpack_from("<I", self.data, self.pe_off + 8)[0]
        self.opt_hdr_size = struct.unpack_from("<H", self.data, self.pe_off + 20)[0]
        opt = self.pe_off + 24
        self.magic = struct.unpack_from("<H", self.data, opt)[0]
        if self.magic != 0x20B:
            raise ValueError(f"Expected PE32+ (0x20B), got 0x{self.magic:X}")
        self.entry_rva = struct.unpack_from("<I", self.data, opt + 16)[0]
        self.image_base = struct.unpack_from("<Q", self.data, opt + 24)[0]
        self.size_of_image = struct.unpack_from("<I", self.data, opt + 56)[0]

        sec_off = opt + self.opt_hdr_size
        self.sections: list[dict] = []
        for i in range(self.num_sections):
            o = sec_off + i * 40
            name = self.data[o : o + 8].rstrip(b"\x00").decode("ascii", "ignore")
            vsize, vaddr, rsize, rptr = struct.unpack_from("<IIII", self.data, o + 8)
            chars = struct.unpack_from("<I", self.data, o + 36)[0]
            self.sections.append(
                {
                    "name": name,
                    "va": vaddr,
                    "vsize": vsize,
                    "raw_ptr": rptr,
                    "raw_size": rsize,
                    "characteristics": chars,
                }
            )

        self.imports = self._parse_imports(opt)

    def rva_to_off(self, rva: int) -> int | None:
        for s in self.sections:
            span = max(s["vsize"], s["raw_size"])
            if s["va"] <= rva < s["va"] + span:
                off = s["raw_ptr"] + (rva - s["va"])
                if 0 <= off < len(self.data):
                    return off
        return None

    def off_to_rva(self, off: int) -> int | None:
        for s in self.sections:
            if s["raw_ptr"] <= off < s["raw_ptr"] + s["raw_size"]:
                return s["va"] + (off - s["raw_ptr"])
        return None

    def get_section(self, name: str) -> dict | None:
        for s in self.sections:
            if s["name"] == name:
                return s
        return None

    def _parse_imports(self, opt: int) -> dict[str, list[str]]:
        imp_rva, _imp_sz = struct.unpack_from("<II", self.data, opt + 112 + 8)
        if not imp_rva:
            return {}
        imp_off = self.rva_to_off(imp_rva)
        if imp_off is None:
            return {}
        imports: dict[str, list[str]] = {}
        idx = 0
        while True:
            orig_thunk, _ts, _fwd, name_rva, first_thunk = struct.unpack_from(
                "<IIIII", self.data, imp_off + idx * 20
            )
            if name_rva == 0:
                break
            noff = self.rva_to_off(name_rva)
            if noff is None:
                break
            dll_end = self.data.index(b"\x00", noff)
            dll_name = self.data[noff:dll_end].decode("ascii", "ignore")
            thunk_rva = orig_thunk if orig_thunk else first_thunk
            toff = self.rva_to_off(thunk_rva)
            funcs: list[str] = []
            if toff is not None:
                k = 0
                while True:
                    val = struct.unpack_from("<Q", self.data, toff + k * 8)[0]
                    if val == 0:
                        break
                    if val & (1 << 63):
                        funcs.append(f"ORD#{val & 0xFFFF}")
                    else:
                        ioff = self.rva_to_off(val & 0x7FFFFFFF)
                        if ioff is not None:
                            end = self.data.index(b"\x00", ioff + 2)
                            funcs.append(self.data[ioff + 2 : end].decode("ascii", "ignore"))
                    k += 1
            imports[dll_name] = funcs
            idx += 1
        return imports


def find_exact_cstr_rvas(pe: PEImage, text: str) -> list[int]:
    """Find null-terminated ASCII string RVAs inside .rdata (falling back to substring if needed)."""
    needle = text.encode("ascii")
    rdata = pe.get_section(".rdata")
    if not rdata:
        return []
    start = rdata["raw_ptr"]
    end = start + rdata["raw_size"]
    blob = pe.data[start:end]

    exact: list[int] = []
    pos = 0
    while True:
        i = blob.find(needle, pos)
        if i == -1:
            break
        prev_ok = i == 0 or blob[i - 1] == 0
        next_ok = i + len(needle) >= len(blob) or blob[i + len(needle)] == 0
        rva = rdata["va"] + i
        if prev_ok and next_ok:
            exact.append(rva)
        pos = i + 1

    if exact:
        return exact

    # Fallback: substring matches (e.g. "d:\g1\code\ne\usermgr.cpp:8808")
    sub: list[int] = []
    pos = 0
    while len(sub) < 4:
        i = blob.find(needle, pos)
        if i == -1:
            break
        # Walk back to start of C string
        s = i
        while s > 0 and blob[s - 1] != 0 and i - s < 64:
            s -= 1
        rva = rdata["va"] + s
        if rva not in sub:
            sub.append(rva)
        pos = i + len(needle)
    return sub


def scan_rip_relative_lea_xrefs(pe: PEImage, target_rvas: set[int]) -> dict[int, list[dict]]:
    """
    Scan .text for RIP-relative x64 LEA (48/4C 8D <mod=00,rm=101> disp32)
    targeting any RVA in target_rvas.
    """
    text_sec = pe.get_section(".text")
    if not text_sec or not target_rvas:
        return {}

    raw_start = text_sec["raw_ptr"]
    raw_size = text_sec["raw_size"]
    text_va = text_sec["va"]
    buf = memoryview(pe.data)[raw_start : raw_start + raw_size]

    # Pre-build regex matching LEA r64, [rip + disp32]
    # REX.W (0x48) or REX.WR (0x4C), opcode 0x8D, ModRM with mod=00 and rm=101 (0x05,0x0D,...,0x3D)
    pat = re.compile(rb"[\x48\x4C]\x8D[\x05\x0D\x15\x1D\x25\x2D\x35\x3D].{4}", re.DOTALL)
    results: dict[int, list[dict]] = {r: [] for r in target_rvas}
    t_min = min(target_rvas)
    t_max = max(target_rvas)

    # Also build fast .pdata lookup for enclosing function start
    pdata_funcs: list[tuple[int, int]] = []
    pdata = pe.get_section(".pdata")
    if pdata:
        po = pdata["raw_ptr"]
        count = pdata["raw_size"] // 12
        for i in range(count):
            b, e, _u = struct.unpack_from("<III", pe.data, po + i * 12)
            pdata_funcs.append((b, e))

    import bisect

    func_starts = [b for b, _e in pdata_funcs]

    def find_func_start(rva: int) -> int | None:
        idx = bisect.bisect_right(func_starts, rva) - 1
        if 0 <= idx < len(pdata_funcs):
            b, e = pdata_funcs[idx]
            if b <= rva < e:
                return b
        return None

    for m in pat.finditer(buf):
        off = m.start()
        disp = struct.unpack_from("<i", buf, off + 3)[0]
        next_rva = text_va + off + 7
        target = next_rva + disp
        if target < t_min or target > t_max:
            continue
        if target not in target_rvas:
            continue
        if len(results[target]) >= 8:
            continue
        ins_rva = text_va + off
        func_rva = find_func_start(ins_rva)
        sig_bytes = bytes(buf[off : min(off + 16, raw_size)]).hex(" ").upper()
        entry: dict = {
            "xref_rva": f"0x{ins_rva:08X}",
            "xref_va": f"0x{pe.image_base + ins_rva:016X}",
            "ins_bytes": sig_bytes,
        }
        if func_rva is not None:
            f_off = pe.rva_to_off(func_rva)
            prologue = pe.data[f_off : f_off + 20].hex(" ").upper() if f_off is not None else ""
            entry["func_rva"] = f"0x{func_rva:08X}"
            entry["func_prologue"] = prologue
        results[target].append(entry)

    return results


def build_report(exe_path: Path, out_dir: Path) -> dict:
    pe = PEImage(exe_path)
    out_dir.mkdir(parents=True, exist_ok=True)

    anchor_rvas: dict[str, list[int]] = {}
    all_target_rvas: set[int] = set()
    for key, text in ANCHORS:
        rvas = find_exact_cstr_rvas(pe, text)
        anchor_rvas[key] = rvas
        all_target_rvas.update(rvas)

    print(f"[RE] Scanning .text ({pe.get_section('.text')['raw_size']:,} bytes) for {len(all_target_rvas)} anchor RVAs...")
    xrefs_map = scan_rip_relative_lea_xrefs(pe, all_target_rvas)

    anchors_out: dict[str, dict] = {}
    for key, text in ANCHORS:
        rvas = anchor_rvas[key]
        found_xrefs: list[dict] = []
        for r in rvas:
            for x in xrefs_map.get(r, []):
                xcopy = dict(x)
                xcopy["string_rva"] = f"0x{r:08X}"
                found_xrefs.append(xcopy)
        anchors_out[key] = {
            "text": text,
            "string_rvas": [f"0x{r:08X}" for r in rvas],
            "xrefs": found_xrefs[:8],
        }

    key_import_dlls = ["steam_api64.dll", "WINHTTP.dll", "WS2_32.dll", "KERNEL32.dll", "VERSION.dll", "SHELL32.dll"]
    filtered_imports = {d: pe.imports.get(d, []) for d in key_import_dlls if d in pe.imports}

    report = {
        "binary": str(exe_path),
        "version": "1053.9.1110.1020",
        "size_bytes": len(pe.data),
        "image_base": f"0x{pe.image_base:016X}",
        "entry_rva": f"0x{pe.entry_rva:08X}",
        "size_of_image": f"0x{pe.size_of_image:08X}",
        "sections": [
            {
                "name": s["name"],
                "va": f"0x{s['va']:08X}",
                "vsize": f"0x{s['vsize']:08X}",
                "raw_ptr": f"0x{s['raw_ptr']:08X}",
                "raw_size": f"0x{s['raw_size']:08X}",
            }
            for s in pe.sections
        ],
        "key_imports_summary": {k: len(v) for k, v in filtered_imports.items()},
        "winhttp_imports": filtered_imports.get("WINHTTP.dll", []),
        "ws2_32_imports": filtered_imports.get("WS2_32.dll", []),
        "steam_imports": filtered_imports.get("steam_api64.dll", []),
        "anchors": anchors_out,
    }

    json_path = out_dir / "offsets_1053.9.1110.1020.json"
    json_path.write_text(json.dumps(report, indent=2), encoding="utf-8")

    # Generate human-readable Markdown map
    lines = [
        "# Ghost of Tsushima DIRECTOR'S CUT — Binary RE Map (`v1053.9.1110.1020`)",
        "",
        f"- **Arquivo analisado:** `{exe_path}` ({len(pe.data):,} bytes)",
        f"- **ImageBase (PE):** `{report['image_base']}`",
        f"- **EntryPoint RVA:** `{report['entry_rva']}`",
        f"- **SizeOfImage:** `{report['size_of_image']}`",
        "",
        "## Seções PE",
        "",
        "| Seção | VA | VirtualSize | RawPtr | RawSize |",
        "| :--- | :--- | :--- | :--- | :--- |",
    ]
    for s in report["sections"]:
        lines.append(f"| `{s['name']}` | `{s['va']}` | `{s['vsize']}` | `{s['raw_ptr']}` | `{s['raw_size']}` |")

    lines.extend(
        [
            "",
            "## Imports Críticos (Hook Surface)",
            "",
            f"- **WINHTTP.dll** ({len(report['winhttp_imports'])} funções): "
            + ", ".join(f"`{f}`" for f in report["winhttp_imports"]),
            f"- **steam_api64.dll** ({len(report['steam_imports'])} funções): "
            + ", ".join(f"`{f}`" for f in report["steam_imports"][:25])
            + (" ..." if len(report["steam_imports"]) > 25 else ""),
            f"- **WS2_32.dll** ({len(report['ws2_32_imports'])} funções): "
            + ", ".join(f"`{f}`" for f in report["ws2_32_imports"][:20])
            + (" ..." if len(report["ws2_32_imports"]) > 20 else ""),
            "",
            "## Âncoras de Rede, PSN e Legends (Strings + Xrefs RIP-relativos)",
            "",
            "| Chave | String | String RVA(s) | Xrefs `.text` | Primeiro Função (RVA) |",
            "| :--- | :--- | :--- | ---: | :--- |",
        ]
    )

    for key, info in anchors_out.items():
        rvas_s = ", ".join(f"`{r}`" for r in info["string_rvas"][:2]) or "—"
        first_func = f"`{info['xrefs'][0]['func_rva']}`" if info["xrefs"] and "func_rva" in info["xrefs"][0] else "—"
        lines.append(f"| `{key}` | `{info['text']}` | {rvas_s} | {len(info['xrefs'])} | {first_func} |")

    lines.extend(["", "## Detalhes de Prólogos para Assinaturas (AOB)", ""])
    for key, info in anchors_out.items():
        if not info["xrefs"]:
            continue
        x = info["xrefs"][0]
        lines.append(f"### `{key}` (`{info['text']}`)")
        lines.append(f"- String RVA: `{x['string_rva']}`")
        lines.append(f"- Xref RVA: `{x['xref_rva']}` (`{x['ins_bytes']}`)")
        if "func_rva" in x:
            lines.append(f"- Function RVA: `{x['func_rva']}`")
            lines.append(f"- Prologue: `{x['func_prologue']}`")
        lines.append("")

    md_path = out_dir / "RE_BINARY_MAP.md"
    md_path.write_text("\n".join(lines), encoding="utf-8")
    print(f"[RE] Wrote {json_path}")
    print(f"[RE] Wrote {md_path}")
    return report


def main() -> int:
    exe = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_GAME_EXE
    out_dir = Path(sys.argv[2]) if len(sys.argv) > 2 else Path(__file__).resolve().parents[2] / "docs"
    if not exe.exists():
        print(f"ERROR: EXE not found: {exe}", file=sys.stderr)
        return 1
    report = build_report(exe, out_dir)
    total_xrefs = sum(len(a["xrefs"]) for a in report["anchors"].values())
    found_anchors = sum(1 for a in report["anchors"].values() if a["string_rvas"])
    print(f"[RE] Summary: {found_anchors}/{len(ANCHORS)} anchors located, {total_xrefs} .text LEA xrefs resolved.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
