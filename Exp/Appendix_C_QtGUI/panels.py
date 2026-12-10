"""Appendix C extra panels: temperature trend and License state.

The main DSO firmware's control channel (TCP 5005) does not stream waveforms;
it exposes the switch panel, SHT40 temperature and the ATECC License state.
The trend widget therefore plots the temperature samples returned by the
existing get_switch poll, and the License panel queries atecc.get_license.
"""

from __future__ import annotations

from PySide6.QtCore import Qt
from PySide6.QtGui import QColor, QFont, QPainter, QPen
from PySide6.QtWidgets import (QGridLayout, QGroupBox, QHBoxLayout, QLabel,
                               QPushButton, QVBoxLayout, QWidget)

class WaveformWidget(QWidget):
    """DSOW waveform view (y_coords from the DSO LCD display frame)."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._frame = None
        self.setMinimumHeight(220)
        self.setMaximumHeight(320)

    def set_frame(self, frame) -> None:
        self._frame = frame
        self.update()

    def clear(self) -> None:
        self._frame = None
        self.update()

    def paintEvent(self, event) -> None:  # noqa: N802 (Qt name)
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing)
        w, h = self.width(), self.height()
        painter.fillRect(0, 0, w, h, QColor("#101418"))

        # grid
        painter.setPen(QPen(QColor("#26303a"), 1))
        for i in range(1, 8):
            painter.drawLine(int(w * i / 8), 0, int(w * i / 8), h)
        for i in range(1, 5):
            painter.drawLine(0, int(h * i / 5), w, int(h * i / 5))

        frame = self._frame
        if frame is None or not frame.points:
            painter.setPen(QColor("#888"))
            painter.drawText(self.rect(), Qt.AlignmentFlag.AlignCenter,
                             "waiting for DSOW stream (TCP 5016)…")
            return

        pts = frame.points
        lo = min(pts)
        hi = max(pts)
        if hi - lo < 2:
            hi = lo + 2
        margin_top = 20
        margin_bot = 34
        plot_h = max(10, h - margin_top - margin_bot)
        n = len(pts)
        painter.setPen(QPen(QColor("#34c759"), 2))
        prev = None
        for i, v in enumerate(pts):
            x = int(w * i / max(1, n - 1))
            y = margin_top + int((v - lo) / (hi - lo) * plot_h)
            if prev is not None:
                painter.drawLine(prev[0], prev[1], x, y)
            prev = (x, y)

        painter.setPen(QColor("#8fa3b3"))
        painter.setFont(QFont("Consolas", 9))
        painter.drawText(6, 14,
                         f"CH{frame.channel + 1}  fs={frame.sample_rate_hz} Hz  "
                         f"tb={frame.tb_sec_div_ns} ns/div")
        painter.drawText(
            6, h - 6,
            f"f={frame.freq_hz:.2f} Hz  Vpp={frame.vpp_v:.3f} V  "
            f"Vrms={frame.vrms_v:.3f} V  duty={frame.duty_pct:.1f}%  "
            f"Vmin={frame.vmin_v:.3f}  Vmax={frame.vmax_v:.3f}")
        painter.drawText(
            6, h - 20,
            f"y min={lo} max={hi} first={pts[0]} mid={pts[n // 2]} "
            f"last={pts[-1]}")


class LicensePanel(QGroupBox):
    """ATECC License state (atecc.get_license)."""

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__("LICENSE (ATECC)", parent)
        self._device = QLabel("--")
        self._state = QLabel("--")
        self._lic = QLabel("--")
        self._user = QLabel("--")
        self._dev = QLabel("--")
        self._perm = QLabel("--")

        grid = QGridLayout()
        rows = [("device_id", self._device), ("login_state", self._state),
                ("lic", self._lic), ("user", self._user),
                ("dev", self._dev), ("perm", self._perm)]
        for r, (name, widget) in enumerate(rows):
            key = QLabel(name)
            key.setStyleSheet("color: #888;")
            grid.addWidget(key, r, 0)
            grid.addWidget(widget, r, 1)
        grid.setColumnStretch(1, 1)

        self.btn_query = QPushButton("Query License")
        self.btn_query.setEnabled(False)
        self._hint = QLabel("connect to the DSO, then query")
        self._hint.setStyleSheet("color: #888;")

        outer = QVBoxLayout(self)
        outer.addLayout(grid)
        row = QHBoxLayout()
        row.addWidget(self.btn_query)
        row.addWidget(self._hint)
        row.addStretch(1)
        outer.addLayout(row)

    def set_connected(self, connected: bool) -> None:
        self.btn_query.setEnabled(connected)
        if not connected:
            self._hint.setText("offline")
        else:
            self._hint.setText("atecc.get_license")

    def show_license(self, data: dict) -> None:
        self._device.setText(str(data.get("device_id", "--")))
        state = str(data.get("login_state", "--"))
        self._state.setText(state)
        self._state.setStyleSheet(
            "color: #34c759;" if state in ("AUTHORIZED", "LOGGED_IN")
            else "color: #ffb340;")
        lic = data.get("license") or {}
        if isinstance(lic, dict) and lic:
            self._lic.setText(str(lic.get("lic", "--")))
            self._user.setText(str(lic.get("user", "--")))
            self._dev.setText(str(lic.get("dev", "--")))
            self._perm.setText(str(lic.get("perm", "--")))
            self._hint.setText("license present")
        else:
            for w in (self._lic, self._user, self._dev, self._perm):
                w.setText("--")
            self._hint.setText("no license bound")

    def show_error(self, text: str) -> None:
        self._hint.setText(text)
