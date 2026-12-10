#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab28_USB_CDC.

Lab24 (USB host) is the template; this script swaps the USB Host library for
the USB Device library + CDC class and renames the project.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab28.py
"""
from __future__ import annotations

import os
import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab24_USB_Host"
DST = EXP / "Lab28_USB_CDC"
OLD = "Lab24_USB_Host"
NEW = "Lab28_USB_CDC"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py", ".uvoptx"}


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

    old_app = ("APP_SRC = [\n"
               "    ('main.c', r'..\\App\\main.c'),\n"
               "    ('usbh_conf.c', r'..\\App\\usbh_conf.c'),\n"
               "]")
    new_app = ("APP_SRC = [\n"
               "    ('main.c', r'..\\App\\main.c'),\n"
               "    ('usbd_conf.c', r'..\\App\\usbd_conf.c'),\n"
               "    ('usbd_desc.c', r'..\\App\\usbd_desc.c'),\n"
               "    ('usbd_cdc_if.c', r'..\\App\\usbd_cdc_if.c'),\n"
               "]")
    text = text.replace(old_app, new_app)

    text = text.replace("    'stm32h7xx_hal_hcd.c',",
                        "    'stm32h7xx_hal_pcd.c',\n"
                        "    'stm32h7xx_hal_pcd_ex.c',")

    if "USBH_SRC = [" in text:
        start = text.index("USBH_SRC = [")
        end = text.index("]", start) + 1
        block = (
            "USBD_SRC = [\n"
            "    ('usbd_core.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Core\\Src\\usbd_core.c'),\n"
            "    ('usbd_ctlreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Core\\Src\\usbd_ctlreq.c'),\n"
            "    ('usbd_ioreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Core\\Src\\usbd_ioreq.c'),\n"
            "    ('usbd_cdc.c', r'..\\..\\..\\Libraries\\STM32_USB_Device_Library\\Class\\CDC\\Src\\usbd_cdc.c'),\n"
            "]"
        )
        text = text[:start] + block + text[end:]
        text = text.replace("USBH_SRC", "USBD_SRC")
        text = text.replace("usbh_files", "usbd_files")
        text = text.replace("USB_Host", "USB_Device")

    text = text.replace(
        r"r'..\..\..\Libraries\STM32_USB_Host_Library\Core\Inc'",
        r"r'..\..\..\Libraries\STM32_USB_Device_Library\Core\Inc'")
    text = text.replace(
        r"r'..\..\..\Libraries\STM32_USB_Host_Library\Class\MSC\Inc'",
        r"r'..\..\..\Libraries\STM32_USB_Device_Library\Class\CDC\Inc'")
    # The USB_Host -> USB_Device rename above already turned the MSC path
    # into the Device_Library variant, so fix that form as well.
    text = text.replace(
        r"r'..\..\..\Libraries\STM32_USB_Device_Library\Class\MSC\Inc'",
        r"r'..\..\..\Libraries\STM32_USB_Device_Library\Class\CDC\Inc'")

    gen.write_text(text, encoding="utf-8")


def main() -> int:
    os.chdir(EXP.parent)

    if not (DST / "App" / "main.c").is_file():
        print(f"ERROR: {DST}/App/main.c missing", file=sys.stderr)
        return 1
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab24.py first",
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
