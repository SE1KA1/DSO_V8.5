"""Appendix G PC tool: SD card / FAT32 over serial (PySide6).

Firmware commands (one line each):
    S
    L
    C <name> [max]
    R <lba_hex>
    W <lba_hex> <off_dec> <hexbytes>
    V <lba_hex> <off_dec> <hexbytes>
    T [blocks]

Responses: "SD ok/err ..." status lines, "SD dir ..." directory entries and
"SD data ..." hex dumps.
"""

from __future__ import annotations

import re
import sys
import threading

from PySide6.QtCore import QThread, Signal
from PySide6.QtWidgets import (QApplication, QComboBox, QGridLayout, QGroupBox,
                               QHBoxLayout, QLabel, QLineEdit, QMainWindow,
                               QPushButton, QStatusBar, QTextEdit,
                               QVBoxLayout, QWidget)

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover
    serial = None
    list_ports = None

DATA_FILE_RE = re.compile(
    r"SD\s+data\s+name=(\S+)\s+len=(\d+)(?:\s+trunc=1)?\s+hex=([0-9A-Fa-f]*)")
DATA_SEC_RE = re.compile(
    r"SD\s+data\s+lba=(\d+)\s+len=(\d+)\s+hex=([0-9A-Fa-f]*)")
DIR_RE = re.compile(
    r"SD\s+dir\s+name=(.*?)\s+size=(\d+)\s+cluster=(\d+)\s+attr=(\w+)")
STATUS_RE = re.compile(r"SD\s+(ok|err)\s+(.*)")


def _dump(log: QTextEdit, addr: int, data: bytes, width: int = 16) -> None:
    for off in range(0, len(data), width):
        chunk = data[off:off + width]
        hexs = " ".join(f"{b:02X}" for b in chunk)
        text = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        log.append(f"  {addr + off:04X}  {hexs:<{width * 3}}  {text}")


class SerialLink(QThread):
    line = Signal(str)
    status = Signal(str)

    def __init__(self, port: str, baud: int = 115200, parent=None) -> None:
        super().__init__(parent)
        self._port = port
        self._baud = baud
        self._stop = threading.Event()
        self._ser = None
        self._lock = threading.Lock()

    def stop(self) -> None:
        self._stop.set()
        with self._lock:
            if self._ser is not None:
                try:
                    self._ser.close()
                except Exception:
                    pass

    def send(self, text: str) -> None:
        with self._lock:
            if self._ser is None:
                return
            try:
                self._ser.write(text.encode("ascii") + b"\r\n")
            except Exception as exc:  # noqa: BLE001
                self.status.emit(f"write: {exc}")

    def run(self) -> None:
        if serial is None:
            self.status.emit("pyserial not installed")
            return
        try:
            self._ser = serial.Serial(self._port, self._baud, timeout=0.3)
        except Exception as exc:  # noqa: BLE001
            self.status.emit(f"open {self._port}: {exc}")
            return
        self.status.emit(f"connected {self._port}@{self._baud}")
        buf = b""
        while not self._stop.is_set():
            try:
                data = self._ser.read(256)
            except Exception as exc:  # noqa: BLE001
                self.status.emit(f"read: {exc}")
                break
            if not data:
                continue
            buf += data
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                text = raw.decode("ascii", errors="ignore").strip()
                if text:
                    self.line.emit(text)
        self.status.emit("disconnected")


class MainWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("SD / FAT32 Tool — Appendix G")
        self._link: SerialLink | None = None
        self._build()

    def _build(self) -> None:
        central = QWidget()
        root = QVBoxLayout(central)

        bar = QHBoxLayout()
        bar.addWidget(QLabel("COM:"))
        self._combo = QComboBox()
        self._combo.setEditable(True)
        if list_ports is not None:
            for p in list_ports.comports():
                self._combo.addItem(f"{p.device}  ({p.description})", p.device)
        if self._combo.count() == 0:
            self._combo.addItem("COM3", "COM3")
        self._combo.setMinimumWidth(240)
        bar.addWidget(self._combo)
        bar.addWidget(QLabel("Baud:"))
        self._baud = QComboBox()
        self._baud.addItems(["115200", "921600", "1152000"])
        bar.addWidget(self._baud)
        self._btn = QPushButton("Connect")
        self._btn.clicked.connect(self._toggle)
        bar.addWidget(self._btn)
        bar.addStretch(1)
        root.addLayout(bar)

        box = QGroupBox("Operation")
        grid = QGridLayout(box)
        grid.addWidget(QLabel("LBA (dec / 0xhex):"), 0, 0)
        self._lba = QLineEdit("8192")
        grid.addWidget(self._lba, 0, 1)
        grid.addWidget(QLabel("Offset (dec):"), 0, 2)
        self._off = QLineEdit("0")
        grid.addWidget(self._off, 0, 3)
        grid.addWidget(QLabel("Max bytes / blocks:"), 0, 4)
        self._len = QLineEdit("256")
        grid.addWidget(self._len, 0, 5)

        grid.addWidget(QLabel("File (8.3):"), 1, 0)
        self._file = QLineEdit("TEST.TXT")
        grid.addWidget(self._file, 1, 1)
        grid.addWidget(QLabel("Data (hex):"), 2, 0)
        self._data = QLineEdit("00 01 02 03 04 05 06 07")
        grid.addWidget(self._data, 2, 1, 1, 5)

        hint = QLabel("W patches one 512 B sector - it can corrupt the "
                      "filesystem. Only 8.3 (short) names are listed/read.")
        hint.setStyleSheet("color: #888;")
        grid.addWidget(hint, 3, 0, 1, 6)

        row = QHBoxLayout()
        for text, handler in (
            ("Status", self._status),
            ("List", self._list),
            ("Read File", self._read_file),
            ("Read Sector", self._read_sector),
            ("Write", self._write),
            ("Verify", self._verify),
            ("Speed", self._speed),
        ):
            b = QPushButton(text)
            b.clicked.connect(handler)
            row.addWidget(b)
        grid.addLayout(row, 4, 0, 1, 6)
        root.addWidget(box)

        root.addWidget(QLabel("Log / hex dump"))
        self._log = QTextEdit()
        self._log.setReadOnly(True)
        self._log.setMinimumHeight(340)
        root.addWidget(self._log)

        self.setCentralWidget(central)
        self.setStatusBar(QStatusBar())
        self.statusBar().showMessage("disconnected")

    # ---- connection -------------------------------------------------------
    def _toggle(self) -> None:
        if self._link is not None:
            self._link.stop()
            self._link.wait(2000)
            self._link = None
            self._btn.setText("Connect")
            return
        port = self._combo.currentData() or self._combo.currentText().strip()
        self._link = SerialLink(port, int(self._baud.currentText()))
        self._link.line.connect(self._on_line)
        self._link.status.connect(self.statusBar().showMessage)
        self._link.start()
        self._btn.setText("Disconnect")

    def _send(self, text: str) -> None:
        if self._link is None:
            self.statusBar().showMessage("not connected")
            return
        self._log.append(f"> {text}")
        self._link.send(text)

    # ---- commands ---------------------------------------------------------
    def _status(self) -> None:
        self._send("S")

    def _list(self) -> None:
        self._send("L")

    def _read_file(self) -> None:
        self._send(f"C {self._file.text().strip()} {self._len.text().strip()}")

    def _read_sector(self) -> None:
        self._send(f"R {self._lba.text().strip()}")

    def _write(self) -> None:
        data = self._data.text().replace(" ", "").replace(",", "")
        self._send(f"W {self._lba.text().strip()} "
                   f"{self._off.text().strip()} {data}")

    def _verify(self) -> None:
        data = self._data.text().replace(" ", "").replace(",", "")
        self._send(f"V {self._lba.text().strip()} "
                   f"{self._off.text().strip()} {data}")

    def _speed(self) -> None:
        self._send(f"T {self._len.text().strip()}")

    # ---- responses --------------------------------------------------------
    def _on_line(self, text: str) -> None:
        m = DATA_FILE_RE.search(text)
        if m:
            data = bytes.fromhex(m.group(3))
            trunc = " (truncated)" if "trunc=1" in text else ""
            self._log.append(f"< file {m.group(1)} len={m.group(2)}{trunc}")
            _dump(self._log, 0, data)
            return
        m = DATA_SEC_RE.search(text)
        if m:
            data = bytes.fromhex(m.group(3))
            self._log.append(f"< sector LBA {m.group(1)}")
            _dump(self._log, 0, data)
            return
        m = DIR_RE.search(text)
        if m:
            self._log.append(f"< {m.group(4):4s} {m.group(1):<12s} "
                             f"size={m.group(2):>8s} cluster={m.group(3)}")
            return
        if STATUS_RE.search(text):
            self._log.append(f"< {text}")
            return
        self._log.append(text)

    def closeEvent(self, event) -> None:  # noqa: N802
        if self._link is not None:
            self._link.stop()
            self._link.wait(2000)
        super().closeEvent(event)


def main(argv: list[str] | None = None) -> int:
    argv = list(sys.argv if argv is None else argv)
    app = QApplication(argv)
    win = MainWindow()
    if len(argv) > 1:
        idx = win._combo.findData(argv[1])
        if idx >= 0:
            win._combo.setCurrentIndex(idx)
        else:
            win._combo.setCurrentText(argv[1])
    win.resize(920, 700)
    win.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
