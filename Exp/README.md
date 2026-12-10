# STM32H743 学习实验（Exp）

BIDT-GREP-CORE-BOARD（STM32H743II）教学实验的共享基线。M1 先建立
GCC/Makefile 可编译的 Common BSP 与 Lab00/01/02/04/05；Keil 5.41 与
STM32CubeIDE 最新版工程使用同一份 `App/`、`Common/` 源码，工程文件在
装有 CubeMX 6.18.1 / Keil 5.41 / CubeIDE 的机器上生成并回填。

## 目录

```text
Exp/
  Common/
    Inc/         exp_board.h, bsp_led.h, bsp_uart.h, bsp_delay.h, exp_clock.h,
                 bsp_i2c_soft.h, mcp23017.h
    Src/         bsp_led.c, bsp_uart.c, bsp_delay.c, exp_clock.c, exp_board.c,
                 bsp_i2c_soft.c, mcp23017.c, exp_it.c, exp_syscalls.c
    Linker/      STM32H743II_FLASH.ld
    exp_common.mk
  Lab00_Template/
  Lab01_Blink/
  Lab02_GPIO_Out/
  Lab03_GPIO_Input/
  Lab04_UART/
  Lab05_Clock_Timer/
  Lab06_EXTI_Key/
  Lab07_PWM/
  Lab08_InputCapture/
  Lab09_ADC/
  Lab10_InternalTemp/
  Lab11_DAC_DDS/
  Lab12_SDRAM/
  Lab13_SDRAM_DMA/
  Lab14_LTDC_RGB/
  Lab15_LCD_Font/
  Lab16_QSPI_Flash/
  Lab17_I2C_EEPROM/
  Lab18_MCP23017/
  Lab19_SD_FatFS/
  Lab20_RTC/
  Lab21_SPI_XO2/
  Lab22_FMC16_XO2/
  Lab23_FreeRTOS/
  Lab24_USB_Host/
  Lab25_USB_HID/
  Lab26_Watchdog_LowPower/
  Lab28_USB_CDC/
  Appendix_A_DSO/  附录 A：DSO 综合例程（DSO_V8.4 迁移，Keil + CubeIDE）
  Appendix_B_Ethernet/  附录 B：以太网遥测/控制（交付固件迁移，Keil + CubeIDE）
  Appendix_C_QtGUI/     附录 C：PySide6 上位机综合控制（主 DSO 固件）
  Appendix_D_FreqMeter/ 附录 D：频率计（TIM2 + 3.2" UI + PySide6）
  Appendix_E_EEPROM_Tool/ 附录 E：I2C EEPROM 工具（3.2" UI + PySide6）
  Appendix_F_QSPI_Flash/  附录 F：QSPI Flash 工具（32 MB NOR + PySide6）
  Appendix_G_SD_FatFS/    附录 G：SD 卡 / FAT32 工具（PySide6）
  Appendix_H_USB3300/     附录 H：USB3300 高速主机工具（PySide6）
  Doc/           公共文档与实验指导模板
  ci/            CI 脚本
```

每个实验：

```text
LabXX_Name/
  App/main.c       本实验业务代码（不放 CubeMX 生成内容）
  Makefile         GCC 构建入口
  README.md
  Doc/实验指导.md  教程源（最终导出 Word）
  MDK-ARM/         Keil 工程（Lab01/Lab02/Lab04/Lab05 已生成）
  STM32CubeIDE/    CubeIDE 工程（待生成）
  LabXX.ioc        CubeMX 配置（待生成）
```

## 工具链

| 用途 | 版本/工具 |
|---|---|
| MCU | STM32H743II，HSE 25 MHz bypass，SYSCLK 400 MHz（VOS1） |
| LED | BG_LED1~8：MCP23017 U6（0x26）GPA0~7，PB8/PB7 软件 I2C，低电平点亮 |
| XO2 | ModeA FMC16：NE1=PC7，16-bit，PH8 桥使能；8 按键/7 段/LED |
| EXTI | MCP23017 0x26 INTA=PB4（Lab06），GPB7..0=摇杆/EC11 |
| Keil | uVision V5.41.0.0，AC6，HAL |
| CubeMX | 6.18.1 |
| CubeIDE | 最新稳定版 |
| GCC 基线 | `arm-none-eabi-gcc`（CI 使用） |

## GCC 构建

```bash
cd Exp/Lab01_Blink
make            # 生成 build/Lab01_Blink.{elf,hex,bin,map}
make clean
```

依赖 `arm-none-eabi-gcc` 与 `make`。Windows 本机没有时用 WSL 或 CI；
Keil/CubeIDE 工程生成后也可直接用 IDE 编译。

## CI

GitHub Actions（`.github/workflows/exp-ci.yml`）：

1. `assets`：检查每个实验的 `Makefile`、`App/main.c`、`README.md`、
   `Doc/实验指导.md`；
2. `gcc`：Linux runner 安装 `gcc-arm-none-eabi`，逐个 `make`；
3. `keil`：Windows self-hosted runner（项目提供，Keil license 已具备），
   若实验已有 `MDK-ARM/*.uvprojx` 则 `UV4 -b` 全量编译；暂时没有工程时
   脚本跳过并输出提示。

## M1 范围

- Common BSP：BG_LED（MCP23017 0x26 / 软件 I2C）、USART1、DWT 延时、
  400 MHz 时钟、异常向量、syscalls；
- Lab00 模板；
- Lab01 BG_LED 闪烁；
- Lab02 三灯流水/组合；
- Lab03 XO2 8 按键输入（FMC16 GET_STATUS + 7 段/LED）；
- Lab04 USART1 串口收发与 printf；
- Lab05 SysTick + TIM6 1 ms 中断；
- Lab06 MCP23017 INTA（PB4）EXTI + 摇杆/EC11；
- Lab07 TIM1_CH1 PWM（PA8，1 kHz）+ BG_LED 呼吸灯；
- Lab08 测频：PA1 REF_CLK + TIM2_CH2 外部时钟（无线）；
- Lab09 ADC1 PA6 + ADC3 PC2/PC3/VREFINT（轮询基线，DMA 为选做）；
- Lab10 ADC3 内部温度传感器（ch18）+ VREFINT；
- Lab11 DAC1_OUT1 PA4：直流 / 查表+DMA / DDS（AD9833 选做，与 PA4 二选一）；
- Lab12 外部 SDRAM（W9825G6KH 32 MB，FMC bank1 @0xC0000000）：初始化、
  四类自检与带宽；MPU 设 non-cacheable；插扩展板时自动降频到 67 MHz；
- Lab13 SDRAM 大块搬运：CPU vs DMA（1 MB）吞吐对比、DWT 计时、
  D-Cache clean/invalidate 演示；
- Lab14 LTDC 3.2" RGB（TK032F8004/ILI9806E，480×800，24.44 MHz）：
  帧缓存放 SDRAM、旋转映射、纯色/色带/双缓冲；
- Lab15 中英文字符：UTF-8→Unicode→字模→描点，16×32 ASCII + 32×32 中文，
  字库由 `Exp/ci/gen_font.py` 用 Pillow 生成（自动扫描 main.c 字符串）；
- Lab16 QSPI W25Q256：JEDEC ID、扇区擦除、页编程、四线读；引脚为
  原理图确认的 PB6/PB2 + PF8/PF9/PF7/PF6（保留多映射探测）；
- Lab17 I2C EEPROM：AT24C128C 16 KB（0x50），页写/随机读/页回卷/
  掉电计数器；BSP 软件 I2C 新增 Start/Stop/WriteByte/ReadByte 原语；
- Lab18 MCP23017：GPA0..7 输出驱动 BG_LED1..8，GPB7..3 轮询 5 向摇杆、
  GPB2..0 读 EC11（正交解码表），U5_JP 需短接 2-3 选择 KEY 而非 EC2；
  Lab06 的 C/D/CENTER 硬件问题即由该跳线解决并结项；
- Lab19 SD/FAT：SDMMC1 4 位（PC8-12/PD2），手工解析 CID/BPB/FAT32
  根目录（不链接 FatFS）；
- Lab20 RTC：LSE 32768 Hz、日历、5 s 闹钟、1 Hz 唤醒、
  备份寄存器（magic/复位原因/启动计数）；
- Lab21 SPI-XO2（STM32 侧）：SPI4 主机（PE2/4/5/6，模式 0、1.56 MHz）、
  软件 NSS、`A5…crc8` 命令/寄存器帧、RX 上拉/下拉自检（数据回环为选做）、
  INT0（PE3）观测；与 Lab22 的 FMC16 二选一；
- Lab22 FMC16-XO2（STM32 侧）：FMC Bank1 0x60000000、16 位 Mode A、
  NE1=PC7/PH8 桥、GET_STATUS/SET_DISPLAY/SET_LED/SET_SEG_RAW、
  DWT 事务延迟、数码管/LED/按键演示；
- Lab23 FreeRTOS：4 任务（LED/生产者/消费者/日志）、队列、互斥量、
  2 s 软件定时器、堆/栈水位；SysTick 与 HAL 共用（`EXP_USE_FREERTOS`）；
- Lab24 USB Host：默认 OTG_FS 内嵌 PHY（PA11/PA12）主机 + MSC 枚举 U 盘、
  扇区级 FAT32 解析、8 KB 静态池；FS 需外部 5 V VBUS；`LAB24_USE_HS_ULPI=1`
  可切到 OTG_HS + USB3300 ULPI（该板 PHY 无 60 MHz，暂不可用）；
- Lab25 USB HID：OTG_FS 主机 + HID 类，键盘 boot 报文/ASCII、鼠标
  dx/dy/按键、Caps/Shift 跟踪与 BG LED 指示；同样需要外部 5 V VBUS；
- Lab26 看门狗/低功耗：IWDG 10 s 停喂复位、复位原因、STOP + RTC 5 s 唤醒、
  STANDBY + RTC 闹钟 10 s 唤醒、BKP 启动计数；
- Lab28 USB FS CDC（诊断）：PA11/PA12 设备枚举为虚拟串口，PC 端 COM 口回显，
  用于验证核心板 USB FS 口硬件；PC 供 VBUS，无需外部 5 V；
- 附录 A DSO 综合例程：从 `D:\DSO_V8.4` 迁入 `Appendix_A_DSO`，
  保留 Keil 工程与使用手册；新增 GCC Makefile、CubeIDE 工程、
  GCC 启动/链接脚本与 syscall/HardFault 适配（已上板验证）；
- 附录 B 以太网：从 `module_telemetry_delivery/firmware` 迁入
  `Appendix_B_Ethernet`，五模块 JSON 帧 + 控制 v0.9；Keil/GCC/CubeIDE
  三条构建链均已通过（TCP 传输上板验证通过）；
- 附录 C 上位机：`Appendix_C_QtGUI`（PySide6），开关/LED/温度/
  **DSO 真实波形（DSOW / TCP 5016）**/静音/复位 + `atecc.get_license`
  License 面板；主固件新增 `dso_eth_upload.c` 波形流，对接 5005+5016；
- 附录 D 频率计：`Appendix_D_FreqMeter`，TIM2 外部时钟测 PA1 REF_CLK，
  1 s/100 ms/10 ms 闸门，3.2" LCD 显示 + 串口 `FREQ` 行 + PySide6 趋势；
- 附录 E EEPROM 工具：`Appendix_E_EEPROM_Tool`，AT24C128C 0x50，
  `S/R/W/E/V` 串口命令、页拆分/ACK 轮询，3.2" LCD 状态 + PySide6
  读写/擦除/校验与 hex dump；
- 附录 F QSPI Flash 工具：`Appendix_F_QSPI_Flash`，W25Q256 32 MB
  （QSPI_BK1，4 字节地址模式），`S/R/W/E/V/Q` 串口命令、自动扇区
  擦除/页拆分，3.2" LCD 状态 + PySide6 读写/擦除/校验/四线读与
  hex dump；
- 附录 G SD 卡/FAT32 工具：`Appendix_G_SD_FatFS`，SDMMC1 4 位
  （PC8-12/PD2），CID/CSD、MBR/BPB、根目录与 FAT 链解析，
  `S/L/C/R/W/V/T` 串口命令（目录、文件读、扇区读写校验、吞吐），
  3.2" LCD 状态 + PySide6 目录/文件/扇区界面；
- 附录 H USB3300 高速主机工具：`Appendix_H_USB3300`，OTG_HS +
  USB3300 ULPI（480 Mbps，60 MHz），ULPI 时钟/GSNPSID/HPRT0 诊断、
  MSC U 盘枚举与 FAT32 解析，`S/P/D/M/L/R/T` 串口命令，
  3.2" LCD 状态 + PySide6 诊断/目录/扇区界面；
- 公共文档：环境、引脚冲突表、实验指导模板。

> Lab03 的 8 按键（F1..F8）经 XO2 FMC16 轮询，不在 STM32 EXTI 上；
> Lab06 用 MCP23017 INTA 做真正的 EXTI（摇杆/EC11）。
> 摇杆/EC11 的 MCP23017 0x26 GPB 映射见 `Doc/01_硬件资源与引脚冲突表.md`。

## 代码规则

- `App/` 只放本实验业务代码；CubeMX 生成的 `Core/` 不覆盖 `App/`；
- 公共驱动放 `Common/`，实验间不复制；
- C99/GNU11 可移植，避免 AC5/GCC 方言；
- 教程用 Markdown 源，最终导出 Word；**不生成图片**，用表格/文字/代码块；
- 新引脚必须在 `exp_board.h` 注册，并更新 `Doc/01_硬件资源与引脚冲突表.md`。
