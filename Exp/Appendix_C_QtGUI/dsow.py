"""DSOW waveform stream client for Appendix C.

The DSO firmware (Appendix C support) serves a binary DSOW frame on TCP 5016:
38-byte header | uint16 y_coords[] | 6 x float32 measurements.

Frame layout (little-endian), matching dsosim/frame.py:
  magic 4s 'DSOW', version B, frame_type B, channel B, bit_width B,
  reserved H, sample_rate_hz I, tb_sec_div_ns I, time_per_pixel f,
  trigger_index i, point_count I, payload_size I, crc32 I
  payload: uint16[point_count]  (screen y coordinates)
  trailer: 6 x float32  (freq_hz, vpp_v, vrms_v, duty_pct, vmin_v, vmax_v)
"""

from __future__ import annotations

import socket
import struct
import threading
import zlib
from dataclasses import dataclass

from PySide6.QtCore import QThread, Signal

HDR_FMT = "<4sBBBBHIIfiiII"
HDR_SIZE = struct.calcsize(HDR_FMT)
TRL_FMT = "<6f"
TRL_SIZE = struct.calcsize(TRL_FMT)
MAGIC = b"DSOW"


@dataclass
class DsowFrame:
    channel: int
    bit_width: int
    sample_rate_hz: int
    tb_sec_div_ns: int
    time_per_pixel_ns: float
    trigger_index: int
    points: tuple[int, ...]
    freq_hz: float
    vpp_v: float
    vrms_v: float
    duty_pct: float
    vmin_v: float
    vmax_v: float


def parse_frame(header: bytes, payload: bytes, trailer: bytes) -> DsowFrame:
    (magic, version, ftype, channel, bit_width, _rsv, sample_rate,
     tb_ns, tpp, trigger, count, payload_size, crc) = struct.unpack(
        HDR_FMT, header)
    if magic != MAGIC:
        raise ValueError("not a DSOW frame")
    if payload_size != len(payload):
        raise ValueError("payload size mismatch")
    # CRC covers header[0:34] + payload + trailer (crc field excluded).
    want = zlib.crc32(header[:34] + payload + trailer) & 0xFFFFFFFF
    if crc != want:
        raise ValueError("DSOW crc mismatch")
    points = struct.unpack(f"<{count}H", payload) if count else ()
    meas = struct.unpack(TRL_FMT, trailer)
    return DsowFrame(channel=channel, bit_width=bit_width,
                     sample_rate_hz=sample_rate, tb_sec_div_ns=tb_ns,
                     time_per_pixel_ns=tpp, trigger_index=trigger,
                     points=points, freq_hz=meas[0], vpp_v=meas[1],
                     vrms_v=meas[2], duty_pct=meas[3], vmin_v=meas[4],
                     vmax_v=meas[5])


class WaveClient(QThread):
    """Background reader for the TCP 5016 DSOW stream."""

    frame_ready = Signal(object)
    status = Signal(str)

    def __init__(self, host: str, port: int = 5016,
                 parent=None) -> None:
        super().__init__(parent)
        self._host = host
        self._port = port
        self._stop = threading.Event()
        self._sock: socket.socket | None = None

    def stop(self) -> None:
        self._stop.set()
        if self._sock is not None:
            try:
                self._sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None

    def _recv_exact(self, n: int) -> bytes | None:
        buf = b""
        while len(buf) < n:
            if self._stop.is_set():
                return None
            try:
                chunk = self._sock.recv(n - len(buf))
            except OSError:
                return None
            if not chunk:
                return None
            buf += chunk
        return buf

    def run(self) -> None:  # noqa: D401 (QThread entry)
        try:
            self._sock = socket.create_connection((self._host, self._port),
                                                  timeout=3.0)
            self._sock.settimeout(2.0)
        except OSError as exc:
            self.status.emit(f"wave stream: {exc}")
            return
        self.status.emit(f"wave stream online {self._host}:{self._port}")
        frames = 0
        bad = 0
        while not self._stop.is_set():
            header = self._recv_exact(HDR_SIZE)
            if header is None:
                break
            try:
                (_m, _v, _t, _ch, _bw, _rsv, _sr, _tb, _tpp, _tr,
                 cnt, payload_size, _crc) = struct.unpack(HDR_FMT, header)
            except struct.error:
                break
            if frames == 0 and bad == 0:
                self.status.emit(
                    f"wave hdr magic={header[:4]!r} count={cnt} "
                    f"payload={payload_size}")
            payload = self._recv_exact(payload_size)
            trailer = self._recv_exact(TRL_SIZE)
            if payload is None or trailer is None:
                break
            try:
                frame = parse_frame(header, payload, trailer)
            except ValueError as exc:
                bad += 1
                if bad == 1 or bad % 50 == 0:
                    self.status.emit(f"wave frame error #{bad}: {exc}")
                continue
            frames += 1
            if frames == 1 or frames % 50 == 0:
                pts = frame.points
                lo = min(pts) if pts else 0
                hi = max(pts) if pts else 0
                head = pts[:8]
                self.status.emit(
                    f"wave frame #{frames} pts={len(pts)} "
                    f"min={lo} max={hi} head={head}")
            self.frame_ready.emit(frame)
        self.status.emit(f"wave stream disconnected (frames={frames} bad={bad})")
