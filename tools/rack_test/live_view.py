#!/usr/bin/env python3
"""Live view of the DSO rack telemetry.

Reads the newest run's ``status.json`` (written every second by
``tools.rack_test serve`` / ``run``) and prints:

  * SHT40 temperature / humidity
  * INA226 U10 (bridge board) current and power
  * INA226 U44 (core board) current and power

Power uses the INA226 ``bus_mv`` field when the firmware provides it;
otherwise the ``--u10-v`` / ``--u44-v`` value (default 5.0 V) is used.

Usage:
    python3 live_view.py [--state-dir ~/dso-runs] [--run-dir DIR]
                         [--u10-v 5.0] [--u44-v 5.0]
                         [--interval 1.0] [--once]
"""

from __future__ import annotations

import argparse
import json
import time
from pathlib import Path
from typing import Optional


def _latest_run(state_dir: Path) -> Optional[Path]:
    runs = state_dir / "runs"
    if not runs.is_dir():
        return None
    dirs = sorted(p for p in runs.iterdir() if p.is_dir())
    return dirs[-1] if dirs else None


def _fmt(value, spec: str) -> str:
    return spec.format(value) if isinstance(value, (int, float)) else "-"


def _temp_c(value):
    return value / 10.0 if isinstance(value, (int, float)) else None


def _rh(value):
    return value / 100.0 if isinstance(value, (int, float)) else None


def _power(cur_ma, bus_mv, fallback_v: float):
    """Return (watts, volts_used). bus_mv (mV) wins when present.

    Power is a magnitude: a reversed shunt (negative current) still
    dissipates positive power. The signed current remains in the "mA"
    field, so the reverse direction is still visible.
    """
    if not isinstance(cur_ma, (int, float)):
        return None, None
    cur = abs(cur_ma)
    if isinstance(bus_mv, (int, float)) and bus_mv > 0:
        # mV * mA / 1e6 = W
        return bus_mv * cur / 1_000_000.0, bus_mv / 1000.0
    return fallback_v * cur / 1000.0, fallback_v


def _render(status: dict, u10_v: float, u44_v: float) -> str:
    modules = status.get("modules") or {}
    t = (modules.get("sht40") or {}).get("last_data") or {}
    u10 = (modules.get("ina226_u10") or {}).get("last_data") or {}
    u44 = (modules.get("ina226_u44") or {}).get("last_data") or {}
    p10, v10 = _power(u10.get("cur_ma"), u10.get("bus_mv"), u10_v)
    p44, v44 = _power(u44.get("cur_ma"), u44.get("bus_mv"), u44_v)
    return (
        "T={}C RH={}% ok={} lvl={} | "
        "U10={}mA P={}W@{}V lvl={} oc={} | "
        "U44={}mA P={}W@{}V lvl={} oc={}".format(
            _fmt(_temp_c(t.get("temp_dezi")), "{:.1f}"),
            _fmt(_rh(t.get("rh_centi")), "{:.1f}"),
            t.get("temp_ok", "-"),
            t.get("level", "-"),
            _fmt(u10.get("cur_ma"), "{:d}"),
            _fmt(p10, "{:.2f}"),
            _fmt(v10, "{:.2f}"),
            u10.get("level", "-"),
            u10.get("over_cur", "-"),
            _fmt(u44.get("cur_ma"), "{:d}"),
            _fmt(p44, "{:.2f}"),
            _fmt(v44, "{:.2f}"),
            u44.get("level", "-"),
            u44.get("over_cur", "-"),
        )
    )


def main() -> int:
    ap = argparse.ArgumentParser(description="DSO rack telemetry live view")
    ap.add_argument("--state-dir", default=str(Path.home() / "dso-runs"),
                    help="directory containing runs/<id>/status.json")
    ap.add_argument("--run-dir", default=None,
                    help="explicit run directory (overrides --state-dir)")
    ap.add_argument("--u10-v", type=float, default=5.0,
                    help="fallback U10 bus voltage when bus_mv is absent")
    ap.add_argument("--u44-v", type=float, default=5.0,
                    help="fallback U44 bus voltage when bus_mv is absent")
    ap.add_argument("--interval", type=float, default=1.0)
    ap.add_argument("--once", action="store_true", help="print one sample and exit")
    args = ap.parse_args()

    state_dir = Path(args.state_dir).expanduser()
    fixed_run = Path(args.run_dir).expanduser() if args.run_dir else None
    last_error = ""
    while True:
        run_dir = fixed_run or _latest_run(state_dir)
        if run_dir is None:
            print("waiting for %s/runs/<id>/status.json ..." % state_dir,
                  flush=True)
        else:
            path = run_dir / "status.json"
            try:
                status = json.loads(path.read_text(encoding="utf-8"))
                print("[%s] %s" % (run_dir.name,
                                   _render(status, args.u10_v, args.u44_v)),
                      flush=True)
            except (OSError, ValueError) as exc:
                msg = "waiting for %s (%s)" % (path, exc)
                if msg != last_error:
                    print(msg, flush=True)
                    last_error = msg
        if args.once:
            return 0
        try:
            time.sleep(max(0.2, args.interval))
        except KeyboardInterrupt:
            return 0


if __name__ == "__main__":
    raise SystemExit(main())
