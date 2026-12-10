#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab23_FreeRTOS.

Lab22 is the template; this script adds the FreeRTOS kernel sources, the
Cortex-M7 GCC port, include paths, -DEXP_USE_FREERTOS and switches the Keil
C standard to gnu11 (the port uses 'inline').

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab23.py
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab22_FMC16_XO2"
DST = EXP / "Lab23_FreeRTOS"
OLD = "Lab22_FMC16_XO2"
NEW = "Lab23_FreeRTOS"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py", ".uvoptx"}

FREERTOS_BLOCK = """FREERTOS_SRC = [
    ('tasks.c', r'..\\..\\..\\FreeRTOS\\tasks.c'),
    ('queue.c', r'..\\..\\..\\FreeRTOS\\queue.c'),
    ('list.c', r'..\\..\\..\\FreeRTOS\\list.c'),
    ('timers.c', r'..\\..\\..\\FreeRTOS\\timers.c'),
    ('heap_4.c', r'..\\..\\..\\FreeRTOS\\portable\\MemMang\\heap_4.c'),
    ('port.c', r'..\\..\\..\\FreeRTOS\\portable\\GCC\\ARM_CM7\\r0p1\\port.c'),
]

"""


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
            # Windows may keep the directory itself locked (for example when
            # the shell cwd is inside it).  Copy over the existing tree.
            for item in src.iterdir():
                target = dst / item.name
                if item.is_dir():
                    shutil.copytree(item, target, dirs_exist_ok=True)
                else:
                    shutil.copy2(item, target)
            return dst
    shutil.copytree(src, dst)
    return dst


def patch_gen(gen: Path) -> None:
    text = gen.read_text(encoding="utf-8")

    if "FREERTOS_SRC" not in text:
        text = text.replace("CMSIS_SRC = [", FREERTOS_BLOCK + "CMSIS_SRC = [",
                            1)

    if "FreeRTOS\\include" not in text:
        anchor = (r"    r'..\..\..\Libraries\CMSIS\Device\ST\STM32H7xx"
                  r"\Include'," + "\n")
        extra = (r"    r'..\..\..\FreeRTOS\include'," + "\n" +
                 r"    r'..\..\..\FreeRTOS\portable\GCC\ARM_CM7\r0p1'," + "\n")
        text = text.replace(anchor, anchor + extra, 1)

    text = text.replace(
        "DEFINES = 'USE_HAL_DRIVER,STM32H743xx'",
        "DEFINES = 'USE_HAL_DRIVER,STM32H743xx,EXP_USE_FREERTOS'")

    if "freertos_files" not in text:
        text = text.replace(
            "    groups = [\n",
            "    freertos_files = [file_entry(name, path, 1)\n"
            "                      for name, path in FREERTOS_SRC]\n"
            "    groups = [\n", 1)
        text = text.replace(
            "        group_entry('CMSIS', cmsis_files),",
            "        group_entry('FreeRTOS', freertos_files),\n"
            "        group_entry('CMSIS', cmsis_files),", 1)

    text = text.replace("<v6Lang>1</v6Lang>", "<v6Lang>6</v6Lang>")
    gen.write_text(text, encoding="utf-8")


def main() -> int:
    # Do not hold the project (or a subdirectory) as the process cwd: Windows
    # refuses to remove a directory that is in use.
    os.chdir(EXP.parent)

    if not (DST / "App" / "main.c").is_file():
        print(f"ERROR: {DST}/App/main.c missing", file=sys.stderr)
        return 1
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab22.py first",
              file=sys.stderr)
        return 1

    # ---- Keil ------------------------------------------------------
    mdk = copy_tree("MDK-ARM")
    for f in list(mdk.iterdir()):
        if f.is_file() and OLD in f.name:
            f.rename(mdk / f.name.replace(OLD, NEW))

    gen = mdk / "gen_uvprojx.py"
    rewrite(gen)
    patch_gen(gen)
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
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
