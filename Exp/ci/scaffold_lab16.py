#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab16_QSPI_Flash.

Lab15 is the template; its Keil generator still lists App/font_data.c,
which Lab16 does not have, so that line is dropped and the QSPI HAL
source is added instead.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab16.py
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab15_LCD_Font"
DST = EXP / "Lab16_QSPI_Flash"
OLD = "Lab15_LCD_Font"
NEW = "Lab16_QSPI_Flash"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py"}

EXTRA_HAL = ["stm32h7xx_hal_qspi.c"]


def rewrite(path: Path) -> None:
    text = path.read_text(encoding="utf-8", errors="replace")
    if OLD in text:
        path.write_text(text.replace(OLD, NEW), encoding="utf-8")


def copy_tree(name: str) -> Path:
    src = SRC / name
    dst = DST / name
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst)
    return dst


def main() -> int:
    if not (DST / "App" / "main.c").is_file():
        print(f"ERROR: {DST}/App/main.c missing", file=sys.stderr)
        return 1
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab15.py first",
              file=sys.stderr)
        return 1

    # ---- Keil ------------------------------------------------------
    mdk = copy_tree("MDK-ARM")
    for f in list(mdk.iterdir()):
        if f.is_file() and OLD in f.name:
            f.rename(mdk / f.name.replace(OLD, NEW))

    gen = mdk / "gen_uvprojx.py"
    rewrite(gen)
    lines = [ln for ln in gen.read_text(encoding="utf-8").splitlines()
             if "font_data.c" not in ln]
    text = "\n".join(lines) + "\n"
    missing = [f for f in EXTRA_HAL if f"'{f}'" not in text]
    if missing:
        text = text.replace(
            "    'stm32h7xx_hal_adc_ex.c',\n",
            "    'stm32h7xx_hal_adc_ex.c',\n"
            + "".join(f"    '{f}',\n" for f in missing))
    gen.write_text(text, encoding="utf-8")
    subprocess.run([sys.executable, str(gen)], cwd=mdk, check=True)
    for f in mdk.glob("*.uvprojx"):
        rewrite(f)

    # ---- CubeIDE ---------------------------------------------------
    ide = copy_tree("STM32CubeIDE")
    for f in list(ide.glob(f"{OLD}*.launch")):
        f.rename(ide / f.name.replace(OLD, NEW))
    for f in ide.rglob("*"):
        if f.is_file() and f.suffix in TEXT_SUFFIXES:
            rewrite(f)

    print(f"done: {DST}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
