#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab11_DAC_DDS.

Lab10 already has both IDE projects validated, and its CubeIDE .project
carries the DAC HAL links, so Lab11 is produced by copying Lab10 and
retargeting the names.  The Keil generator is extended with
stm32h7xx_hal_dac.c / stm32h7xx_hal_dac_ex.c and re-run.

Source / Makefile / README / Doc must already exist (they are part of the
repo).  Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab11.py
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab10_InternalTemp"
DST = EXP / "Lab11_DAC_DDS"
OLD = "Lab10_InternalTemp"
NEW = "Lab11_DAC_DDS"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py"}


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

    # ---- Keil ------------------------------------------------------
    mdk = copy_tree("MDK-ARM")
    for f in list(mdk.iterdir()):
        if f.is_file() and OLD in f.name:
            f.rename(mdk / f.name.replace(OLD, NEW))

    gen = mdk / "gen_uvprojx.py"
    rewrite(gen)
    text = gen.read_text(encoding="utf-8")
    if "'stm32h7xx_hal_dac.c'" not in text:
        text = text.replace(
            "    'stm32h7xx_hal_adc_ex.c',\n",
            "    'stm32h7xx_hal_adc_ex.c',\n"
            "    'stm32h7xx_hal_dac.c',\n"
            "    'stm32h7xx_hal_dac_ex.c',\n")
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
