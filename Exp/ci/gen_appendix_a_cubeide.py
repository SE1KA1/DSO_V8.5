#!/usr/bin/env python3
"""Create the STM32CubeIDE project for Exp/Appendix_A_DSO.

Reuses the lab CubeIDE template (make_env.bat -> make) and repoints the
linked resources to the appendix source tree.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\gen_appendix_a_cubeide.py
"""
from __future__ import annotations

import re
import shutil
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
APP = EXP / "Appendix_A_DSO"
SRC = EXP / "Lab25_USB_HID" / "STM32CubeIDE"
DST = APP / "STM32CubeIDE"
NAME = "Appendix_A_DSO"

LINKS = """\t<linkedResources>
\t\t<link>
\t\t\t<name>User</name>
\t\t\t<type>2</type>
\t\t\t<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/User</locationURI>
\t\t</link>
\t\t<link>
\t\t\t<name>Libraries</name>
\t\t\t<type>2</type>
\t\t\t<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Libraries</locationURI>
\t\t</link>
\t\t<link>
\t\t\t<name>FreeRTOS</name>
\t\t\t<type>2</type>
\t\t\t<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/FreeRTOS</locationURI>
\t\t</link>
\t\t<link>
\t\t\t<name>emWin</name>
\t\t\t<type>2</type>
\t\t\t<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/emWin</locationURI>
\t\t</link>
\t\t<link>
\t\t\t<name>Linker/STM32H743II_DSO.ld</name>
\t\t\t<type>1</type>
\t\t\t<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Linker/STM32H743II_DSO.ld</locationURI>
\t\t</link>
\t\t<link>
\t\t\t<name>Project/MDK-ARM(uV5)/project.uvprojx</name>
\t\t\t<type>1</type>
\t\t\t<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Project/MDK-ARM(uV5)/project.uvprojx</locationURI>
\t\t</link>
\t</linkedResources>"""


def main() -> int:
    if not SRC.is_dir():
        print(f"ERROR: template {SRC} missing", file=sys.stderr)
        return 1
    if DST.exists():
        shutil.rmtree(DST)
    shutil.copytree(SRC, DST)

    project = DST / ".project"
    text = project.read_text(encoding="utf-8", errors="replace")
    text = re.sub(r"<name>[^<]*</name>", f"<name>{NAME}</name>", text,
                  count=1)
    text = re.sub(r"<comment>[^<]*</comment>",
                  f"<comment>STM32CubeIDE MCU project for {NAME} "
                  "(STM32H743IITx)</comment>", text, count=1)
    text = re.sub(r"\t<linkedResources>.*?</linkedResources>", LINKS, text,
                  flags=re.S)
    project.write_text(text, encoding="utf-8")

    cproj = DST / ".cproject"
    text = cproj.read_text(encoding="utf-8", errors="replace")
    text = text.replace("Lab10_InternalTemp", NAME)
    text = text.replace("Lab25_USB_HID", NAME)
    cproj.write_text(text, encoding="utf-8")

    for f in DST.glob("*.launch"):
        f.rename(DST / f"{NAME} Debug.launch")

    print(f"generated: {DST}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
