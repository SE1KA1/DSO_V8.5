"""Appendix D PC side: serial frequency meter UI (PySide6).

Firmware prints one line per gate:
    FREQ hz=50000000 gate_ms=1000 min=49999980 max=50000020 samples=12

Run:
    python freq_meter.py [COMx]
"""

from __future__ import annotations

import re
import sys
import threading
from collections import deque

from PySide6.QtCore import QThread, Qt, Signal
from PySide6.QtGui import QColor, QFont, QPainter, QPen
from PySide6.QtWidgets import (QApplication, QComboBox, QHBoxLayout, QLabel,
                               QMainWindow, QPushButton, QStatusBar,
                               QVBoxLayout, QWidget)

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover
    serial = None
    list_ports = None

LINE_RE = re.compile(
    r"FREQ\s+hz=(\d+)\s+gate_ms=(\d+)\s+min=(\d+)\s+max=(\d+)"
    r"\s+samples=(\d+)")
HISTORY = 120


class SerialReader(QThread):
    sample = Signal(int, int, int, int, int)   # hz, gate, min, max, samples
    status = Signal(str)

    def __init__(self, port: str, baud: int = 115200, parent=None) -> None:
        super().__init__(parent)
        self._port = port
        self._baud = baud
        self._stop = threading.Event()
        self._ser = None

    def stop(self) -> None:
        self._stop.set()
        if self._ser is not None:
            try:
                self._ser.close()
            except Exception:
                pass

    def run(self) -> None:
        if serial is None:
            self.status.emit("pyserial not installed")
            return
        try:
            self._ser = serial.Serial(self._port, self._baud, timeout=0.5)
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
                line, buf = buf.split(b"\n", 1)
                text = line.decode("ascii", errors="ignore").strip()
                m = LINE_RE.search(text)
                if m:
                    hz, gate, mn, mx, n = (int(x) for x in m.groups())
                    self.sample.emit(hz, gate, mn, mx, n)
        self.status.emit("disconnected")


class Trend(QWidget):
    def __init__(self, parent=None) -> None:
        super().__init__(parent)
        self._data: deque[float] = deque(maxlen=HISTORY)
        self.setMinimumHeight(180)

    def add(self, hz: int) -> None:
        self._data.append(float(hz))
        self.update()

    def clear(self) -> None:
        self._data.clear()
        self.update()

    def paintEvent(self, event) -> None:  # noqa: N802
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing)
        w, h = self.width(), self.height()
        p.fillRect(0, 0, w, h, QColor("#101418"))
        p.setPen(QPen(QColor("#26303a"), 1))
        for i in range(1, 5):
            p.drawLine(0, h * i // 5, w, h * i // 5)
        if len(self._data) < 2:
            p.setPen(QColor("#888"))
            p.drawText(self.rect(), Qt.AlignmentFlag.AlignCenter,
                       "waiting for FREQ samples…")
            return
        lo = min(self._data)
        hi = max(self._data)
        if hi - lo < 1.0:
            hi = lo + 1.0
        n = len(self._data)
        p.setPen(QPen(QColor("#34c759"), 2))
        prev = None
        for i, v in enumerate(self._data):
            x = int(w * i / max(1, n - 1))
            y = int(h - 12 - (v - lo) / (hi - lo) * (h - 24))
            if prev:
                p.drawLine(prev[0], prev[1], x, y)
            prev = (x, y)
        p.setPen(QColor("#8fa3b3"))
        p.setFont(QFont("Consolas", 9))
        p.drawText(6, 14, f"{hi:,.0f} Hz")
        p.drawText(6, h - 4, f"{lo:,.0f} Hz")


class MainWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("Frequency Meter — Appendix D")
        self._reader: SerialReader | None = None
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
        self._combo.setMinimumWidth(260)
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

        self._freq = QLabel("--")
        f = self._freq.font()
        f.setPointSize(42)
        f.setBold(True)
        self._freq.setFont(f)
        self._freq.setAlignment(Qt.AlignmentFlag.AlignCenter)
        root.addWidget(self._freq)

        self._gate = QLabel("gate -- ms")
        self._gate.setAlignment(Qt.AlignmentFlag.AlignCenter)
        root.addWidget(self._gate)

        self._stats = QLabel("min --   max --   samples --")
        self._stats.setAlignment(Qt.AlignmentFlag.AlignCenter)
        root.addWidget(self._stats)

        root.addWidget(QLabel("FREQUENCY TREND (last 120 gates)"))
        self._trend = Trend()
        root.addWidget(self._trend)

        self.setCentralWidget(central)
        self.setStatusBar(QStatusBar())
        self.statusBar().showMessage("disconnected")

    @staticmethod
    def _fmt(hz: int) -> str:
        if hz >= 1000000:
            return f"{hz / 1e6:.6f} MHz"
        if hz >= 1000:
            return f"{hz / 1e3:.3f} kHz"
        return f"{hz} Hz"

    def _toggle(self) -> None:
        if self._reader is not None:
            self._reader.stop()
            self._reader.wait(2000)
            self._reader = None
            self._btn.setText("Connect")
            self.statusBar().showMessage("disconnected")
            return
        port = self._combo.currentData() or self._combo.currentText().strip()
        baud = int(self._baud.currentText())
        self._reader = SerialReader(port, baud)
        self._reader.sample.connect(self._on_sample)
        self._reader.status.connect(self.statusBar().showMessage)
        self._reader.start()
        self._btn.setText("Disconnect")

    def _on_sample(self, hz: int, gate: int, mn: int, mx: int, n: int) -> None:
        self._freq.setText("NO SIGNAL" if hz == 0 else self._fmt(hz))
        self._gate.setText(f"gate {gate} ms")
        self._stats.setText(
            f"min {self._fmt(mn)}   max {self._fmt(mx)}   samples {n}")
        self._trend.add(hz)

    def closeEvent(self, event) -> None:  # noqa: N802
        if self._reader is not None:
            self._reader.stop()
            self._reader.wait(2000)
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
    win.resize(720, 620)
    win.show()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
