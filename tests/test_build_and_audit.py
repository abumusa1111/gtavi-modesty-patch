#!/usr/bin/env python3
"""Build artifact, CLI parser, ELF header, and repository sanitization tests."""
from __future__ import annotations

import pathlib
import re
import struct
import subprocess
import sys
import unittest

REPO_ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(REPO_ROOT / "tools"))

import gen_hook_blob  # noqa: E402
import modest_ctl  # noqa: E402


class TestHookBlobGenerator(unittest.TestCase):
    def test_rejects_invalid_magic(self) -> None:
        with self.assertRaises(ValueError):
            gen_hook_blob.build_hook_blob(b"NOT_AN_ELF" * 10)

    def test_rejects_non_x86_64(self) -> None:
        hdr = bytearray(64)
        hdr[0:4] = b"\x7fELF"
        hdr[4] = 2  # ELFCLASS64
        hdr[5] = 1  # ELFDATA2LSB
        struct.pack_into("<H", hdr, 18, 183)  # EM_AARCH64
        with self.assertRaises(ValueError):
            gen_hook_blob.build_hook_blob(bytes(hdr))

    def test_built_hook_object_and_header(self) -> None:
        obj_path = REPO_ROOT / "build" / "modest_hook_combined.o"
        hdr_path = REPO_ROOT / "build" / "modest_hook_blob.h"
        if not obj_path.is_file():
            self.skipTest("build/modest_hook_combined.o not built yet")

        res = gen_hook_blob.build_hook_blob(obj_path.read_bytes())
        self.assertGreater(res.reloc_count, 10)
        self.assertEqual(res.image_size % 0x4000, 0)
        self.assertGreaterEqual(res.tick_off, 0x20)
        self.assertGreaterEqual(res.ctrl_off, 0x20)

        # Verify MODEST_MAGIC ("MODV") is pinned right at ctrl_off inside the generated blob
        (magic,) = struct.unpack_from("<I", res.blob, res.ctrl_off)
        self.assertEqual(magic, modest_ctl.MODEST_MAGIC)
        (abi_ver,) = struct.unpack_from("<I", res.blob, res.ctrl_off + modest_ctl.OFF_ABI_VERSION)
        self.assertEqual(abi_ver, 1)

        if hdr_path.is_file():
            parsed_off = modest_ctl.detect_ctrl_offset(hdr_path)
            self.assertEqual(parsed_off, res.ctrl_off)


class TestModestCtlParser(unittest.TestCase):
    def test_parse_ctrl_offsets(self) -> None:
        buf = bytearray(modest_ctl.MODEST_CTRL_SIZE)
        struct.pack_into("<IIII", buf, 0x000, modest_ctl.MODEST_MAGIC, 3, 1, 8100)
        struct.pack_into("<IIIIIIII", buf, modest_ctl.OFF_TICKS, 123, 45, 12, 10, 1, 0, 0, 0x2A6)
        struct.pack_into("<I", buf, modest_ctl.OFF_LUCIA_MODE, 2)
        struct.pack_into("<IIIIIIII", buf, modest_ctl.OFF_LUCIA_PRESET, 1, 3, 7, 1, 4, 16, 1, 2)
        struct.pack_into("<IIIII", buf, modest_ctl.OFF_LAST_TOAST, 20, 1, 0x11223344, 9, 3)
        struct.pack_into("<IIIIIII", buf, 0x408, 2, 1, 1, 5, 2, 3, 2)

        info = modest_ctl.parse_ctrl(bytes(buf))
        self.assertEqual(info["magic"], modest_ctl.MODEST_MAGIC)
        self.assertEqual(info["abi_version"], 1)
        self.assertEqual(info["audio_mute_mode"], 2)
        self.assertEqual(info["mode"], 3)
        self.assertEqual(info["ticks"], 123)
        self.assertEqual(info["dressed_ok"], 10)
        self.assertEqual(info["lucia_mode"], 2)
        self.assertEqual(info["toggle_seq"], 7)
        self.assertEqual(info["snap_count"], 16)
        self.assertEqual(info["last_toast_id"], 20)
        self.assertEqual(info["romance_mode"], 2)
        self.assertEqual(info["romance_skipped"], 2)

    def test_parse_ctrl_rejects_short_buffer(self) -> None:
        with self.assertRaises(ValueError):
            modest_ctl.parse_ctrl(b"\x00" * 16)


class TestCompiledElfBinary(unittest.TestCase):
    def test_elf_header_and_sanitization(self) -> None:
        elf_path = REPO_ROOT / "build" / "ModestDresser.elf"
        if not elf_path.is_file():
            self.skipTest("build/ModestDresser.elf not built (PS5_PAYLOAD_SDK optional on host)")

        raw = elf_path.read_bytes()
        self.assertEqual(raw[:4], b"\x7fELF")
        self.assertEqual(raw[4], 2)  # 64-bit
        self.assertEqual(raw[5], 1)  # little-endian
        e_type, e_machine = struct.unpack_from("<HH", raw, 16)
        self.assertEqual(e_type, 3)     # ET_DYN (PIE)
        self.assertEqual(e_machine, 62) # EM_X86_64
        self.assertIn(b"ModestDresser.elf", raw)
        self.assertIn(b"libkernel_web.sprx", raw)
        self.assertNotIn(b"192.168.", raw)
        self.assertNotIn(b"/Users/", raw)


class TestRepositoryAudit(unittest.TestCase):
    """Fail-closed release hygiene check: no personal paths, private LAN IPs, or unused modes."""

    FORBIDDEN_PATTERNS = [
        re.compile(r"/Users/[A-Za-z0-9._-]+/"),
        re.compile(r"\b192\.168\.\d+\.\d+\b"),
        re.compile(r"\bmode\s*==\s*7\b"),
        re.compile(r"L3\s*\+\s*D-?pad\s*(Left|Right)", re.I),
    ]

    def test_no_forbidden_content_in_repo(self) -> None:
        text_exts = {".c", ".h", ".py", ".md", ".yml", ".yaml", ".json", ".txt", ".sh", ""}
        self_path = pathlib.Path(__file__).resolve()
        for path in REPO_ROOT.rglob("*"):
            if not path.is_file():
                continue
            rel = path.relative_to(REPO_ROOT)
            if rel.parts[0] in (".git", "build", "__pycache__"):
                continue
            if path.resolve() == self_path:
                continue
            if path.suffix not in text_exts:
                continue
            content = path.read_text(encoding="utf-8", errors="ignore")
            for pat in self.FORBIDDEN_PATTERNS:
                m = pat.search(content)
                self.assertIsNone(
                    m,
                    f"Sanitization audit failed in {rel}: matched forbidden pattern {pat.pattern!r} -> {m.group(0) if m else ''!r}",
                )


if __name__ == "__main__":
    unittest.main(verbosity=2)
