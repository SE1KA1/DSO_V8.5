# 附录 A：数字示波器 DSO 综合例程

本目录把 `D:\DSO_V8.4` 的数字示波器工程整体迁入 `Exp/Appendix_A_DSO`，
保留原 Keil 工程与使用文档，并新增 **STM32CubeIDE / GCC** 构建。

## 目录

```text
Appendix_A_DSO/
  User/            应用代码（main、dso、ui、bsp、segger）
  Libraries/       STM32H7 HAL + CMSIS
  FreeRTOS/        FreeRTOS 内核与 GCC/ARM_CM7 端口
  emWin/           STemWin（GUILib 为 Keil/ARMCC 静态库）
  Project/MDK-ARM(uV5)/   Keil 工程 project.uvprojx（相对路径保持不变）
  Linker/STM32H743II_DSO.ld   GCC 链接脚本（FLASH/DTCM/AXI/D2/D3）
  Makefile         由 Exp/ci/gen_appendix_a_make.py 生成
  STM32CubeIDE/    CubeIDE 工程（make_env.bat → make）
  Doc/ docs/       原工程说明与架构文档
  DSO_V8.4_用户手册(改).docx / DSO用户手册.pdf
```

## Keil（原工程）

打开 `Project/MDK-ARM(uV5)/project.uvprojx`，Rebuild → Download。
构建产物在 `Project/MDK-ARM(uV5)/Objects/output.hex`。
（后处理 `CopyHex_Flash.bat` 在本机可能报 `CreateProcess failed`，
这是环境问题，不影响 axf/hex 生成。）

## STM32CubeIDE

导入 `STM32CubeIDE` 工程（Makefile 方式，构建命令 `make_env.bat`），
或直接在该目录执行：

```bash
cd Exp/Appendix_A_DSO
STM32CubeIDE/make_env.bat -j4
```

生成 `build/Appendix_A_DSO.{elf,hex,bin}`。

> 若输出 `make: Nothing to be done for 'all'`，表示当前 `build/` 已是最新
> （可直接使用其中的 hex）。需要强制全量重编时执行
> `STM32CubeIDE\make_env.bat clean all`，或在 CubeIDE 里
> Project → Clean 后再 Build。

`make_env.bat` 会自动从 CubeIDE 安装目录（当前为
`F:\STM32CubeIDE\STM32CubeIDE_2.2.0`）查找 `make.exe` 与
`arm-none-eabi-gcc.exe`；若路径不同，修改脚本顶部的 `CUBEIDE_ROOT`。

## GCC Makefile

`Makefile` 由 Keil 工程自动生成（源文件、包含路径、宏均以 uvprojx 为准）：

```bash
python Exp/ci/gen_appendix_a_make.py
cd Exp/Appendix_A_DSO && make
```

## GCC 适配改动（相对 DSO_V8.4 原工程）

| 文件 | 改动 |
|---|---|
| `User/bsp/hardfault_gcc.c` | GCC naked `HardFault_Handler`（调用 SEGGER C dumper）；constructor 清零 `.RAM_D1/2/3` |
| `User/bsp/syscalls_gcc.c` | newlib 系统调用桩；`_write` 转发到 `fputc`（DSO UART FIFO） |
| `User/bsp/gcc_compat.h` | 强制包含，提供 `__weak/__packed/__align` 等 AC5 关键字 |
| `User/bsp/stm32h7xx_it.c` | `MemManage_Handler` 增加 GCC naked 分支 |
| `User/dso/dso_acq_10bit.c` | 删除与 `dso_acq_common.c` 全局函数冲突的 static 副本 |
| `Linker/STM32H743II_DSO.ld` | 按 Keil scatter 映射 FLASH/DTCM/AXI/D2/D3；`.bss` 放 AXI SRAM |
| `FreeRTOS` | GCC 使用 `portable/GCC/ARM_CM7/r0p1/port.c` |

## 已知限制

- `emWin/GUILib` 只有 **ARMCC** 静态库。GCC 可以链接（当前已验证链接成功），
  但链接器会提示 `2-byte wchar_t` 与 newlib 的 4-byte 不一致；
  本项目已用 `-fshort-wchar` 编译自有代码，与 emWin 匹配。
  若后续出现宽字符相关异常，需要换用 ST 提供的 GCC 版 STemWin。
- DSO 的 `stm32-v7.sct` 是 Keil 专用；GCC 使用 `Linker/STM32H743II_DSO.ld`。
- 上板功能验证待做（本目录目前完成的是双工具链构建）。

## 使用说明

- 用户手册：`DSO_V8.4_用户手册(改).docx`、`DSO用户手册.pdf`；
- 架构/维护文档：`docs/architecture/`、`Doc/`；
- 原工程文件分布：`程序文件位置分布.txt`。
