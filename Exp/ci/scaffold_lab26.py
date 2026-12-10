#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab26_Watchdog_LowPower.

Lab20 is the template (it already brings hal_rtc / hal_rtc_ex); this script
adds the IWDG driver to the Keil generator and renames the project.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab26.py
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab20_RTC"
DST = EXP / "Lab26_Watchdog_LowPower"
OLD = "Lab20_RTC"
NEW = "Lab26_Watchdog_LowPower"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py", ".uvoptx"}

EXTRA_HAL = ["stm32h7xx_hal_iwdg.c"]


def rewrite(path: Path) -> None:
    text = path.read_text(encoding="utf-8", errors="replace")
    if OLD in text:
        path.write_text(text.replace(OLD, NEW), encoding="utf-8")


def copy_tree(name: str) -> Path:
    src = SRC / name
    dst = DST / name
    if dst.exists():
        try:
            shutil.rmtree(dst)
        except PermissionError:
            for item in src.iterdir():
                target = dst / item.name
                if item.is_dir():
                    shutil.copytree(item, target, dirs_exist_ok=True)
                else:
                    shutil.copy2(item, target)
            return dst
    shutil.copytree(src, dst)
    return dst


def main() -> int:
    os.chdir(EXP.parent)

    if not (DST / "App" / "main.c").is_file():
        print(f"ERROR: {DST}/App/main.c missing", file=sys.stderr)
        return 1
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab20.py first",
              file=sys.stderr)
        return 1

    mdk = copy_tree("MDK-ARM")
    for f in list(mdk.iterdir()):
        if f.is_file() and OLD in f.name:
            f.rename(mdk / f.name.replace(OLD, NEW))

    gen = mdk / "gen_uvprojx.py"
    rewrite(gen)
    text = gen.read_text(encoding="utf-8")
    missing = [f for f in EXTRA_HAL if f"'{f}'" not in text]
    if missing:
        anchor = "    'stm32h7xx_hal_rtc.c',\n"
        text = text.replace(
            anchor, anchor + "".join(f"    '{f}',\n" for f in missing))
        gen.write_text(text, encoding="utf-8")
    subprocess.run([sys.executable, str(gen)], cwd=mdk, check=True)
    for f in mdk.glob("*.uvprojx"):
        rewrite(f)

    ide = copy_tree("STM32CubeIDE")
    for f in list(ide.glob(f"{OLD}*.launch")):
        f.rename(ide / f.name.replace(OLD, NEW))
    for f in ide.rglob("*"):
        if f.is_file() and f.suffix in TEXT_SUFFIXES:
            rewrite(f)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
