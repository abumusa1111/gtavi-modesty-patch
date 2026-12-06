#!/usr/bin/env python3
"""Live telemetry and configuration CLI for ModestDresser over ps5debug-NG."""
from __future__ import annotations

import argparse
import pathlib
import re
import struct
import sys

from ps5dbg import PS5Dbg

GTAVI_HOOK_CALL_ADDR = 0x0707C56A
GTAVI_ORIG_CALL_TARGET = 0x00401050
MODEST_MAGIC = 0x4D4F4456
MODEST_CTRL_SIZE = 0x428

OFF_MAGIC = 0x000
OFF_MODE = 0x004
OFF_STRICT = 0x008
OFF_RADIUS_SQ = 0x00C
OFF_TICKS = 0x038
OFF_CLEAR_CACHE = 0x07C
OFF_LUCIA_MODE = 0x38C
OFF_LUCIA_PRESET = 0x3D0
OFF_TOGGLE_SEQ = 0x3D8
OFF_RESTORED_OK = 0x3E0
OFF_ABI_VERSION = 0x3E8
OFF_AUDIO_MUTE_MODE = 0x3EC
OFF_LAST_TOAST = 0x3F4
OFF_CONTENT_EN = 0x3F8
OFF_ROMANCE_MODE = 0x418

MODE_NAMES = {
    0: "OFF",
    1: "SCAN",
    2: "DRESS_ONE",
    3: "AUTO (Modest Mode ON)",
    5: "CUSTOM",
    6: "RESTORE",
}

ROMANCE_NAMES = {
    0: "OFF",
    1: "PROMPT (R3 + Left)",
    2: "AUTO-SKIP",
}

AUDIO_MUTE_NAMES = {
    0: "DIALOGUE_ONLY (keep dialogue)",
    1: "SCRIPTED_ONLY (story dialogue only)",
    2: "FULL_MUTE (silence all audio)",
}


def detect_ctrl_offset(header_path: pathlib.Path | None) -> int | None:
    if not header_path or not header_path.is_file():
        return None
    text = header_path.read_text(encoding="utf-8")
    m = re.search(r"#define\s+HOOK_CTRL_OFF\s+0x([0-9a-fA-F]+)u", text)
    return int(m.group(1), 16) if m else None


def find_live_ctrl(dbg: PS5Dbg, pid: int, ctrl_off: int) -> tuple[int, int]:
    call_bytes = dbg.read(pid, GTAVI_HOOK_CALL_ADDR, 5)
    if call_bytes[0] != 0xE8:
        raise RuntimeError(f"Unexpected opcode 0x{call_bytes[0]:02x} at hook site")
    (rel,) = struct.unpack_from("<i", call_bytes, 1)
    base = GTAVI_HOOK_CALL_ADDR + 5 + rel
    if base == GTAVI_ORIG_CALL_TARGET:
        raise RuntimeError("ModestDresser hook is not currently injected in GTA VI")
    ctrl_addr = base + ctrl_off
    magic = dbg.read_u32(pid, ctrl_addr)
    if magic != MODEST_MAGIC:
        raise RuntimeError(
            f"Unexpected magic 0x{magic:08x} at 0x{ctrl_addr:x} (pass --ctrl-off matching your build)"
        )
    return base, ctrl_addr


def parse_ctrl(raw: bytes) -> dict[str, int]:
    if len(raw) < MODEST_CTRL_SIZE:
        raise ValueError(f"Expected at least {MODEST_CTRL_SIZE} bytes, got {len(raw)}")
    magic, mode, strict, rad_sq = struct.unpack_from("<IIII", raw, 0x000)
    ticks, scanned, skimpy, ok, fail, active_req, last_err, last_flags = struct.unpack_from(
        "<IIIIIIII", raw, OFF_TICKS
    )
    lucia_mode = struct.unpack_from("<I", raw, OFF_LUCIA_MODE)[0]
    lucia_preset, lucia_dressed, toggle_seq, pad_en, restored_ok, snap_count, abi_ver, audio_mute = struct.unpack_from(
        "<IIIIIIII", raw, OFF_LUCIA_PRESET
    )
    last_toast, content_en, scene_hash, scene_hdl, scene_flags = struct.unpack_from(
        "<IIIII", raw, OFF_LAST_TOAST
    )
    scenes_al, scenes_sk, blackouts, anims_clr, rom_mode, rom_al, rom_sk = struct.unpack_from(
        "<IIIIIII", raw, 0x408
    )
    return {
        "magic": magic,
        "abi_version": abi_ver,
        "audio_mute_mode": audio_mute,
        "mode": mode,
        "strict": strict,
        "radius_sq": rad_sq,
        "ticks": ticks,
        "scanned": scanned,
        "skimpy_found": skimpy,
        "dressed_ok": ok,
        "dressed_fail": fail,
        "active_req": active_req,
        "last_err": last_err,
        "last_flags": last_flags,
        "lucia_mode": lucia_mode,
        "lucia_preset": lucia_preset,
        "lucia_dressed": lucia_dressed,
        "toggle_seq": toggle_seq,
        "pad_toggle_en": pad_en,
        "restored_ok": restored_ok,
        "snap_count": snap_count,
        "last_toast_id": last_toast,
        "content_filter_en": content_en,
        "active_scene_hash": scene_hash,
        "active_scene_handle": scene_hdl,
        "active_scene_flags": scene_flags,
        "scenes_alerted": scenes_al,
        "scenes_skipped": scenes_sk,
        "blackouts_used": blackouts,
        "anims_cleared": anims_clr,
        "romance_mode": rom_mode,
        "romance_alerted": rom_al,
        "romance_skipped": rom_sk,
    }


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Inspect and control live ModestDresser hook on PS5.")
    parser.add_argument("--host", help="PS5 IP address (or set PS5_HOST)")
    parser.add_argument("--port", type=int, default=744, help="ps5debug-NG port (default: 744)")
    parser.add_argument(
        "--ctrl-off",
        type=lambda s: int(s, 0),
        help="HOOK_CTRL_OFF offset (auto-detected from build/modest_hook_blob.h if present)",
    )

    sub = parser.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status", help="Print live ModestDresser telemetry")
    p_mode = sub.add_parser("mode", help="Set operating mode (0=OFF, 3=AUTO, 6=RESTORE)")
    p_mode.add_argument("value", type=int, choices=[0, 3, 6])
    p_strict = sub.add_parser("strict", help="Set strictness bitmask (0..3)")
    p_strict.add_argument("value", type=int, choices=[0, 1, 2, 3])
    p_lucia = sub.add_parser("lucia-mode", help="Set Lucia mode (0=OFF, 1=GUARD, 2=PRESET)")
    p_lucia.add_argument("value", type=int, choices=[0, 1, 2])
    p_rom = sub.add_parser("romance-mode", help="Set romance skip mode (0=OFF, 1=PROMPT, 2=AUTO)")
    p_rom.add_argument("value", type=int, choices=[0, 1, 2])
    p_aud = sub.add_parser("audio-mute-mode", help="Set blackout audio mute mode (0=DIALOGUE, 1=SCRIPTED, 2=FULL)")
    p_aud.add_argument("value", type=int, choices=[0, 1, 2])
    sub.add_parser("clear-cache", help="Clear the NPC inspection cache")

    args = parser.parse_args(argv)
    default_hdr = pathlib.Path(__file__).resolve().parent.parent / "build" / "modest_hook_blob.h"
    ctrl_off = args.ctrl_off if args.ctrl_off is not None else detect_ctrl_offset(default_hdr)
    if ctrl_off is None:
        parser.error("--ctrl-off is required when build/modest_hook_blob.h is not built locally")

    with PS5Dbg(host=args.host, port=args.port) as dbg:
        pid = dbg.find_pid("eboot.bin")
        base, ctrl_addr = find_live_ctrl(dbg, pid, ctrl_off)

        if args.cmd == "status":
            info = parse_ctrl(dbg.read(pid, ctrl_addr, MODEST_CTRL_SIZE))
            print(f"GTA VI pid={pid}  hook_base=0x{base:x}  ctrl=0x{ctrl_addr:x}  abi=v{info['abi_version']}")
            print(f"  mode          : {info['mode']} ({MODE_NAMES.get(info['mode'], 'UNKNOWN')})")
            print(f"  strict        : 0x{info['strict']:x}  radius_sq={info['radius_sq']}")
            print(f"  lucia_mode    : {info['lucia_mode']}  lucia_dressed={info['lucia_dressed']}")
            print(f"  romance_mode  : {info['romance_mode']} ({ROMANCE_NAMES.get(info['romance_mode'], 'UNKNOWN')})")
            print(f"  audio_mute    : {info['audio_mute_mode']} ({AUDIO_MUTE_NAMES.get(info['audio_mute_mode'], 'UNKNOWN')})")
            print(
                f"  npc_stats     : ticks={info['ticks']} scanned={info['scanned']} "
                f"flagged={info['skimpy_found']} dressed={info['dressed_ok']} fail={info['dressed_fail']} "
                f"restored={info['restored_ok']} snaps={info['snap_count']}"
            )
            print(
                f"  content_stats : alerted={info['scenes_alerted']} skipped={info['scenes_skipped']} "
                f"blackouts={info['blackouts_used']} anims_cleared={info['anims_cleared']} "
                f"rom_alerted={info['romance_alerted']} rom_skipped={info['romance_skipped']}"
            )
            print(f"  status        : active_req={info['active_req']} last_err=0x{info['last_err']:x}")
        elif args.cmd == "mode":
            dbg.write_u32(pid, ctrl_addr + OFF_MODE, args.value)
            print(f"Set mode = {args.value}")
        elif args.cmd == "strict":
            dbg.write_u32(pid, ctrl_addr + OFF_STRICT, args.value)
            print(f"Set strict = {args.value}")
        elif args.cmd == "lucia-mode":
            dbg.write_u32(pid, ctrl_addr + OFF_LUCIA_MODE, args.value)
            print(f"Set lucia_mode = {args.value}")
        elif args.cmd == "romance-mode":
            dbg.write_u32(pid, ctrl_addr + OFF_ROMANCE_MODE, args.value)
            print(f"Set romance_mode = {args.value}")
        elif args.cmd == "audio-mute-mode":
            dbg.write_u32(pid, ctrl_addr + OFF_AUDIO_MUTE_MODE, args.value)
            print(f"Set audio_mute_mode = {args.value}")
        elif args.cmd == "clear-cache":
            dbg.write_u32(pid, ctrl_addr + OFF_CLEAR_CACHE, 1)
            print("Requested NPC inspection cache clear")

    return 0


if __name__ == "__main__":
    sys.exit(main())
