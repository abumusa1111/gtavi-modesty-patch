#!/usr/bin/env python3
"""Minimal ps5debug-NG v1.3.x client for live telemetry and inspection."""
from __future__ import annotations

import os
import socket
import struct

PACKET_MAGIC = 0xFFAABBCC
CMD_PROC_LIST = 0xBDAA0001
CMD_PROC_READ = 0xBDAA0002
CMD_PROC_WRITE = 0xBDAA0003
CMD_PROC_MAPS = 0xBDAA0004
CMD_PROC_PROTECT = 0xBDAA0008
CMD_PROC_ALLOC = 0xBDAA000B
WIRE_SUCCESS = 0x80000000


def recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise EOFError(f"Unexpected EOF after {len(buf)}/{n} bytes")
        buf.extend(chunk)
    return bytes(buf)


class PS5Dbg:
    """Thin client for the ps5debug-NG TCP wire protocol (default port 744)."""

    def __init__(self, host: str | None = None, port: int = 744, timeout: float = 10.0) -> None:
        resolved_host = host or os.environ.get("PS5_HOST")
        if not resolved_host:
            raise ValueError("PS5 host is required (pass --host or set PS5_HOST)")
        self.s = socket.create_connection((resolved_host, port), timeout=timeout)
        self.s.settimeout(timeout)

    def close(self) -> None:
        self.s.close()

    def __enter__(self) -> PS5Dbg:
        return self

    def __exit__(self, *args: object) -> None:
        self.close()

    def _send(self, cmd: int, body: bytes = b"") -> None:
        self.s.sendall(struct.pack("<III", PACKET_MAGIC, cmd, len(body)) + body)

    def _status(self) -> int:
        (st,) = struct.unpack("<I", recv_exact(self.s, 4))
        return st

    def proc_list(self) -> list[tuple[int, str]]:
        self._send(CMD_PROC_LIST)
        st = self._status()
        if st != WIRE_SUCCESS:
            raise RuntimeError(f"CMD_PROC_LIST failed with status=0x{st:08x}")
        (num,) = struct.unpack("<I", recv_exact(self.s, 4))
        raw = recv_exact(self.s, num * 36)
        out: list[tuple[int, str]] = []
        for i in range(num):
            name, pid = struct.unpack_from("<32si", raw, i * 36)
            out.append((pid, name.split(b"\x00", 1)[0].decode("utf-8", "replace")))
        return out

    def find_pid(self, name: str = "eboot.bin") -> int:
        for pid, proc_name in self.proc_list():
            if proc_name == name:
                return pid
        raise RuntimeError(f"Process {name!r} not found")

    def read(self, pid: int, addr: int, length: int) -> bytes:
        self._send(CMD_PROC_READ, struct.pack("<IQI", pid, addr, length))
        st = self._status()
        if st != WIRE_SUCCESS:
            raise RuntimeError(f"CMD_PROC_READ(0x{addr:x}, {length}) failed with status=0x{st:08x}")
        return recv_exact(self.s, length)

    def write(self, pid: int, addr: int, data: bytes) -> None:
        self._send(CMD_PROC_WRITE, struct.pack("<IQI", pid, addr, len(data)))
        st1 = self._status()
        if st1 != WIRE_SUCCESS:
            raise RuntimeError(f"CMD_PROC_WRITE ack(0x{addr:x}) failed with status=0x{st1:08x}")
        self.s.sendall(data)
        st2 = self._status()
        if st2 != WIRE_SUCCESS:
            raise RuntimeError(f"CMD_PROC_WRITE commit(0x{addr:x}) failed with status=0x{st2:08x}")

    def read_u32(self, pid: int, addr: int) -> int:
        return struct.unpack("<I", self.read(pid, addr, 4))[0]

    def write_u32(self, pid: int, addr: int, value: int) -> None:
        self.write(pid, addr, struct.pack("<I", value))
