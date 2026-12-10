#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab25_USB_HID.

Lab24 (USB Host MSC) is the template: the host core and the FS/HS low-level
glue are shared, only the class sources differ (MSC -> HID).  The generator
is patched to swap the class source list and include path.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab25.py
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab24_USB_Host"
DST = EXP / "Lab25_USB_HID"
OLD = "Lab24_USB_Host"
NEW = "Lab25_USB_HID"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py"}

HID_SRC = """USBH_SRC = [
    ('usbh_core.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_core.c'),
    ('usbh_ctlreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_ctlreq.c'),
    ('usbh_ioreq.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_ioreq.c'),
    ('usbh_pipes.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Core\\Src\\usbh_pipes.c'),
    ('usbh_hid.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\HID\\Src\\usbh_hid.c'),
    ('usbh_hid_keybd.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\HID\\Src\\usbh_hid_keybd.c'),
    ('usbh_hid_mouse.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\HID\\Src\\usbh_hid_mouse.c'),
    ('usbh_hid_parser.c', r'..\\..\\..\\Libraries\\STM32_USB_Host_Library\\Class\\HID\\Src\\usbh_hid_parser.c'),
]"""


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
        print(f"ERROR: {SRC}/MDK-ARM missing", file=sys.stderr)
        return 1

    # ---- Keil ------------------------------------------------------
    mdk = copy_tree("MDK-ARM")
    for f in list(mdk.iterdir()):
        if f.is_file() and OLD in f.name:
            f.rename(mdk / f.name.replace(OLD, NEW))

    gen = mdk / "gen_uvprojx.py"
    rewrite(gen)
    text = gen.read_text(encoding="utf-8")
    start = text.find("USBH_SRC = [")
    end = text.find("]", start)
    if start < 0 or end < 0:
        print("ERROR: USBH_SRC block not found in gen_uvprojx.py",
              file=sys.stderr)
        return 1
    text = text[:start] + HID_SRC + text[end + 1:]
    text = text.replace(
        r"..\..\..\Libraries\STM32_USB_Host_Library\Class\MSC\Inc",
        r"..\..\..\Libraries\STM32_USB_Host_Library\Class\HID\Inc")
    text = text.replace("# USB Host library (core + MSC class)",
                        "# USB Host library (core + HID class)")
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
