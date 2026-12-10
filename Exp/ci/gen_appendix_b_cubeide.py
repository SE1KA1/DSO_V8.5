#!/usr/bin/env python3
"""Create the STM32CubeIDE project for Exp/Appendix_B_Ethernet.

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
APP = EXP / "Appendix_B_Ethernet"
SRC = EXP / "Lab25_USB_HID" / "STM32CubeIDE"
DST = APP / "STM32CubeIDE"
NAME = "Appendix_B_Ethernet"

LINKS = """	<linkedResources>
		<link>
			<name>User</name>
			<type>2</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/User</locationURI>
		</link>
		<link>
			<name>Libraries</name>
			<type>2</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Libraries</locationURI>
		</link>
		<link>
			<name>FreeRTOS</name>
			<type>2</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/FreeRTOS</locationURI>
		</link>
		<link>
			<name>LWIP</name>
			<type>2</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/LWIP</locationURI>
		</link>
		<link>
			<name>Middlewares</name>
			<type>2</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Middlewares</locationURI>
		</link>
		<link>
			<name>Drivers</name>
			<type>2</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Drivers</locationURI>
		</link>
		<link>
			<name>Linker/STM32H743II_ETH.ld</name>
			<type>1</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Linker/STM32H743II_ETH.ld</locationURI>
		</link>
		<link>
			<name>Project/MDK-ARM(uV5)/project.uvprojx</name>
			<type>1</type>
			<locationURI>$%7BPARENT-1-PROJECT_LOC%7D/Project/MDK-ARM(uV5)/project.uvprojx</locationURI>
		</link>
	</linkedResources>"""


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
    text = text.replace("Appendix_B_Ethernet", NAME)
    cproj.write_text(text, encoding="utf-8")

    for f in DST.glob("*.launch"):
        f.rename(DST / f"{NAME} Debug.launch")

    print(f"generated: {DST}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
