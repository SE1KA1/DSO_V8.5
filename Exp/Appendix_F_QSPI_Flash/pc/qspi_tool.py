"""Appendix F PC tool: W25Q256 QSPI NOR flash over serial (PySide6).

Firmware commands (one line each):
    S
    R <addr_hex> <len_dec>
    W <addr_hex> <hexbytes>
    E <addr_hex> <len_dec>
    V <addr_hex> <len_dec> <hexbytes>
    Q <addr_hex> <len_dec>

Responses start with "FLASH ".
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

DATA_RE = re.compile(
    r"FLASH\s+data\s+(?:cmd=quad\s+)?addr=0x([0-9A-Fa-f]+)\s+"
    r"len=(\d+)\s+hex=([0-9A-Fa-f]*)")
STATUS_RE = re.compile(r"FLASH\s+(ok|err)\s+(.*)")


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
        self.setWindowTitle("QSPI Flash Tool — Appendix F")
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
        grid.addWidget(QLabel("Address (hex):"), 0, 0)
        self._addr = QLineEdit("0x00000000")
        grid.addWidget(self._addr, 0, 1)
        grid.addWidget(QLabel("Length (bytes):"), 0, 2)
        self._len = QLineEdit("64")
        grid.addWidget(self._len, 0, 3)
        grid.addWidget(QLabel("Data (hex):"), 1, 0)
        self._data = QLineEdit("00 01 02 03 04 05 06 07")
        grid.addWidget(self._data, 1, 1, 1, 3)

        hint = QLabel("W erases the whole 4 KB sector(s) it touches. "
                      "E is limited to 1 MB per command.")
        hint.setStyleSheet("color: #888;")
        grid.addWidget(hint, 2, 0, 1, 4)

        row = QHBoxLayout()
        for text, handler in (
            ("Status", self._status),
            ("Read", self._read),
            ("Write", self._write),
            ("Erase", self._erase),
            ("Verify", self._verify),
            ("Quad Read", self._quad),
        ):
            b = QPushButton(text)
            b.clicked.connect(handler)
            row.addWidget(b)
        grid.addLayout(row, 3, 0, 1, 4)
        root.addWidget(box)

        root.addWidget(QLabel("Log / hex dump"))
        self._log = QTextEdit()
        self._log.setReadOnly(True)
        self._log.setMinimumHeight(320)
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

    def _read(self) -> None:
        self._send(f"R {self._addr.text().strip()} {self._len.text().strip()}")

    def _write(self) -> None:
        data = self._data.text().replace(" ", "").replace(",", "")
        self._send(f"W {self._addr.text().strip()} {data}")

    def _erase(self) -> None:
        self._send(f"E {self._addr.text().strip()} {self._len.text().strip()}")

    def _verify(self) -> None:
        data = self._data.text().replace(" ", "").replace(",", "")
        self._send(f"V {self._addr.text().strip()} "
                   f"{self._len.text().strip()} {data}")

    def _quad(self) -> None:
        self._send(f"Q {self._addr.text().strip()} {self._len.text().strip()}")

    # ---- responses --------------------------------------------------------
    def _on_line(self, text: str) -> None:
        m = DATA_RE.search(text)
        if m:
            addr = int(m.group(1), 16)
            data = bytes.fromhex(m.group(3))
            self._log.append(f"< data @0x{addr:08X} ({len(data)} bytes)")
            for off in range(0, len(data), 16):
                chunk = data[off:off + 16]
                hexs = " ".join(f"{b:02X}" for b in chunk)
                self._log.append(f"  {addr + off:08X}  {hexs}")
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
    win.resize(860, 660)
    win.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
