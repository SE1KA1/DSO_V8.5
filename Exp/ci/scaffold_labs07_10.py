#!/usr/bin/env python3
"""Generate Keil + CubeIDE projects for Lab07..Lab10.

Copies the validated Lab03 project templates, retargets the names and
file lists, and runs each lab's gen_uvprojx.py.  Source/Makefile/Doc must
already exist (they are part of the repo).

Run from anywhere:
    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_labs07_10.py
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
TEMPLATE = EXP / "Lab03_GPIO_Input"
LABS = {
    "Lab07_PWM": False,
    "Lab08_InputCapture": False,
    "Lab09_ADC": True,
    "Lab10_InternalTemp": True,
}


def make_keil(lab: Path, name: str, need_adc: bool) -> None:
    src = (TEMPLATE / "MDK-ARM" / "gen_uvprojx.py").read_text(encoding="utf-8")
    src = src.replace("Lab03_GPIO_Input", name)

    # Lab07..10 do not use the XO2/FMC path.
    drop = ("xo2_modea.c", "stm32h7xx_hal_sram.c",
            "stm32h7xx_ll_fmc.c", "stm32h7xx_hal_mdma.c")
    src = "\n".join(line for line in src.splitlines()
                    if not any(tok in line for tok in drop)) + "\n"

    if need_adc and "'stm32h7xx_hal_adc.c'" not in src:
        src = src.replace(
            "    'stm32h7xx_hal_flash_ex.c',\n",
            "    'stm32h7xx_hal_flash_ex.c',\n"
            "    'stm32h7xx_hal_adc.c',\n"
            "    'stm32h7xx_hal_adc_ex.c',\n")

    mdk = lab / "MDK-ARM"
    mdk.mkdir(parents=True, exist_ok=True)
    gen = mdk / "gen_uvprojx.py"
    gen.write_text(src, encoding="utf-8")
    subprocess.run([sys.executable, str(gen)], cwd=mdk, check=True)


def make_cubeide(lab: Path, name: str) -> None:
    dst = lab / "STM32CubeIDE"
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(TEMPLATE / "STM32CubeIDE", dst)

    for f in dst.rglob("*"):
        if f.is_file() and f.name in (".project", ".cproject", ".mxproject"):
            s = f.read_text(encoding="utf-8", errors="replace")
            f.write_text(s.replace("Lab03_GPIO_Input", name), encoding="utf-8")

    for lf in list(dst.glob("Lab03_GPIO_Input*.launch")):
        s = lf.read_text(encoding="utf-8", errors="replace")
        nf = dst / lf.name.replace("Lab03_GPIO_Input", name)
        lf.unlink()
        nf.write_text(s.replace("Lab03_GPIO_Input", name), encoding="utf-8")


def main() -> int:
    for name, need_adc in LABS.items():
        lab = EXP / name
        if not (lab / "App" / "main.c").is_file():
            print(f"ERROR: {lab}/App/main.c missing", file=sys.stderr)
            return 1
        print(f"== {name} ==")
        make_keil(lab, name, need_adc)
        make_cubeide(lab, name)
    print("done")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
