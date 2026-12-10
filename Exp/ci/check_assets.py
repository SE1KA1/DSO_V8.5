#!/usr/bin/env python3
"""Check the Exp teaching-lab structure.

M1 baseline: source/Makefile/README/tutorial must exist.  IDE project files
(.ioc, MDK-ARM, STM32CubeIDE) are reported as warnings until they are
generated; use --strict-ide in the release pipeline.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
LAB_GLOB = "Lab[0-9][0-9]_*"

REQUIRED_COMMON = [
    "Common/exp_common.mk",
    "Common/Inc/exp_board.h",
    "Common/Inc/bsp_led.h",
    "Common/Inc/bsp_uart.h",
    "Common/Inc/bsp_delay.h",
    "Common/Inc/exp_clock.h",
    "Common/Src/bsp_led.c",
    "Common/Src/bsp_uart.c",
    "Common/Src/bsp_delay.c",
    "Common/Src/exp_clock.c",
    "Common/Src/exp_board.c",
    "Common/Src/exp_it.c",
    "Common/Src/exp_syscalls.c",
    "Common/Linker/STM32H743II_FLASH.ld",
]


def check_lab(lab: Path, strict_ide: bool, errors: list[str], warnings: list[str]) -> None:
    required = ["Makefile", "App/main.c", "README.md", "Doc/实验指导.md"]
    for rel in required:
        if not (lab / rel).is_file():
            errors.append(f"{lab.name}: missing {rel}")

    ide = {
        f"{lab.name}.ioc": lab / f"{lab.name}.ioc",
        "MDK-ARM/*.uvprojx": lab / "MDK-ARM",
        "STM32CubeIDE/.cproject": lab / "STM32CubeIDE" / ".cproject",
    }
    for name, path in ide.items():
        ok = path.is_file()
        if not ok and path.is_dir():
            ok = any(path.glob("*.uvprojx"))
        if not ok:
            msg = f"{lab.name}: IDE file not generated yet: {name}"
            (errors if strict_ide else warnings).append(msg)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--strict-ide", action="store_true",
                    help="fail when .ioc/Keil/CubeIDE project files are missing")
    args = ap.parse_args()

    errors: list[str] = []
    warnings: list[str] = []

    for rel in REQUIRED_COMMON:
        if not (EXP / rel).is_file():
            errors.append(f"Common: missing {rel}")

    labs = sorted(p for p in EXP.glob(LAB_GLOB) if p.is_dir())
    if not labs:
        errors.append("no LabXX_* directories found")
    for lab in labs:
        check_lab(lab, args.strict_ide, errors, warnings)

    for w in warnings:
        print(f"WARN  {w}")
    for e in errors:
        print(f"ERROR {e}")
    print(f"checked {len(labs)} labs, {len(warnings)} warning(s), {len(errors)} error(s)")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
