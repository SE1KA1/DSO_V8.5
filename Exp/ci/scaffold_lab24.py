#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab24_USB_Host.

Lab22 is the template; this script adds the USB Host library (core + MSC),
the HCD/LL-USB HAL sources, include paths and switches Keil to gnu11.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab24.py
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab22_FMC16_XO2"
DST = EXP / "Lab24_USB_Host"
OLD = "Lab22_FMC16_XO2"
NEW = "Lab24_USB_Host"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py", ".uvoptx"}

USBH_BLOCK = """# USB Host library (core + MSC class)
USBH_SRC = [
    ('usbh_core.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_core.c'),
    ('usbh_ctlreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_ctlreq.c'),
    ('usbh_ioreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_ioreq.c'),
    ('usbh_pipes.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_pipes.c'),
    ('usbh_msc.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\MSC\\Src\\usbh_msc.c'),
    ('usbh_msc_bot.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\MSC\\Src\\usbh_msc_bot.c'),
    ('usbh_msc_scsi.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\MSC\\Src\\usbh_msc_scsi.c'),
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

    if "usbh_conf.c" not in text:
        text = text.replace(
            "    ('main.c', r'..\\App\\main.c'),",
            "    ('main.c', r'..\\App\\main.c'),\n"
            "    ('usbh_conf.c', r'..\\App\\usbh_conf.c'),", 1)

    if "stm32h7xx_hal_hcd.c" not in text:
        anchor = "    'stm32h7xx_hal_mdma.c',\n"
        text = text.replace(
            anchor,
            anchor + "    'stm32h7xx_hal_hcd.c',\n"
                     "    'stm32h7xx_ll_usb.c',\n", 1)

    if "USBH_SRC" not in text:
        text = text.replace("CMSIS_SRC = [", USBH_BLOCK + "CMSIS_SRC = [", 1)

    if "STM32_USB_Host_Library\\Core\\Inc" not in text:
        anchor = (r"    r'..\..\..\Libraries\CMSIS\Device\ST\STM32H7xx"
                  r"\Include'," + "\n")
        extra = (r"    r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Inc',"
                 + "\n" +
                 r"    r'..\..\..\Libraries\STM32_USB_Host_Library\Class\MSC"
                 r"\Inc'," + "\n")
        text = text.replace(anchor, anchor + extra, 1)

    if "usbh_files" not in text:
        text = text.replace(
            "    groups = [\n",
            "    usbh_files = [file_entry(name, path, 1)\n"
            "                  for name, path in USBH_SRC]\n"
            "    groups = [\n", 1)
        text = text.replace(
            "        group_entry('CMSIS', cmsis_files),",
            "        group_entry('USB_Host', usbh_files),\n"
            "        group_entry('CMSIS', cmsis_files),", 1)

    text = text.replace("<v6Lang>1</v6Lang>", "<v6Lang>6</v6Lang>")
    gen.write_text(text, encoding="utf-8")


def main() -> int:
    os.chdir(EXP.parent)

    if not (DST / "App" / "main.c").is_file():
        print(f"ERROR: {DST}/App/main.c missing", file=sys.stderr)
        return 1
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab22.py first",
              file=sys.stderr)
        return 1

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

    ide = copy_tree("STM32CubeIDE")
    for f in list(ide.glob(f"{OLD}*.launch")):
        f.rename(ide / f.name.replace(OLD, NEW))
    for f in ide.rglob("*"):
        if f.is_file() and f.suffix in TEXT_SUFFIXES:
            rewrite(f)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
