# 00 实验环境与双 IDE 使用

## 1. 必需工具

| 工具 | 版本 | 用途 |
|---|---|---|
| Keil uVision | V5.41.0.0（AC6） | Keil 工程编译/下载/调试 |
| STM32CubeMX | 6.18.1 | 生成 `.ioc`、时钟/引脚初始化 |
| STM32CubeIDE | 最新稳定版 | CubeIDE 工程编译/下载/调试 |
| ST-LINK 驱动/Utility | 最新 | SWD 下载与调试 |
| CH340E 驱动 | 最新 | USB-UART 串口 |
| arm-none-eabi-gcc + make | 可选 | GCC/CI 构建（WSL 或 CI） |

> 本项目验证机使用 **已激活的 MDK-ARM Plus**（`D:\tools\keil538`），
> 无 32 KB 评估版限制。若换成未激活的 MDK-Lite，Lab03 等带
> XO2/FMC/MPU 的工程会报 `L6047U`；此时要么激活，要么先删掉
> `Exp/ci` 里未用到的 HAL 源文件，或改用 CubeIDE/GCC 验证。

硬件：BIDT-GREP-CORE-BOARD + 扩展底板（MCP23017 0x26、8 路 BG_LED）+
USB-UART；M1 不需要 3.2" RGB 屏。

Lab03/06 额外资源：
- Lab03：XO2 ModeA 8 按键（F1..F8）经 FMC16 读取；NE1=PC7，
  D0..D15，NOE=PD4，NWE=PD5，PH8 桥使能（低有效）；
- Lab06：MCP23017 0x26 INTA=PB4（低有效开漏），GPB7..3=摇杆，
  GPB2..0=EC11；
- 8 个 XO2 按键经 FMC16 轮询，不在 STM32 EXTI 上；Lab06 用 MCP INTA
  做真正的 EXTI。

## 2. GCC 基线构建（先验证代码）

```bash
cd Exp/Lab01_Blink
make
```

产物：`build/Lab01_Blink.elf/.hex/.bin/.map`。
首次构建会编译 `Common/` 与 `Libraries/STM32H7xx_HAL_Driver` 的公共源码。

## 3. 生成 Keil 工程（每个实验一次）

1. 打开 STM32CubeMX 6.18.1，新建 STM32H743IITx 工程；
2. 时钟：HSE bypass 25 MHz，PLL1 M=5/N=160/P=2/Q=4，SYSCLK 400 MHz，
   VOS1，Flash latency 4；
3. SYS：Debug = Serial Wire；USART1 = Asynchronous 115200；
   I2C1：PB8=SCL、PB7=SDA（本实验用软件 I2C，可只把两脚设为开漏 GPIO，
   不强制使能 I2C1 外设；BG_LED 通过 MCP23017 0x26 GPA0~7 控制）；
4. Project Manager：Toolchain = MDK-ARM V5.41；Application Structure =
   Advanced；**不生成 main()**（业务代码在 `App/`）；
5. 生成到 `LabXX/MDK-ARM/`，把 `App/`、`Common/Inc`、`Common/Src` 加入
   工程分组；包含路径指向 `Exp/Common/Inc` 与 `Libraries/...`；
6. 编译、下载，按 `Doc/实验指导.md` 验证现象。

## 4. 生成 CubeIDE 工程

1. 同一 `.ioc`，Toolchain = STM32CubeIDE；
2. 生成到 `LabXX/STM32CubeIDE/`；
3. 把 `App/`、`Common/Src` 加入源目录，`Common/Inc` 加入包含路径；
4. 链接脚本使用 `Exp/Common/Linker/STM32H743II_FLASH.ld`（或 CubeMX 生成
   的 H743II 脚本，确认内存区域一致）；
5. 编译、下载，按教程验证。

> 两个 IDE 共用同一份 `App/` 与 `Common/`；工程文件只维护包含路径、
> 宏、链接脚本，不复制业务代码。

## 5. 串口与调试

- USART1：PA9(TX)/PA10(RX)，115200 8N1，CH340E 的 Type-C 接 PC；
- I2C1：PB8(SCL)/PB7(SDA)，外部 4.7 kΩ 上拉；BG_LED1~8 在 MCP23017
  0x26 的 GPA0~7 上（低电平点亮）；
- SWD：ST-LINK 的 SWDIO/SWCLK/NRST/GND/VTref；
- 上电后串口应输出 `[LabXX] ...`；无输出先查波特率、TX/RX 交叉、
  CH340E 驱动和 `EXP_SystemClock_Config()`；LED 实验还应看到
  `MCP23017 @0x26: OK`。

## 6. 常见问题

| 现象 | 排查 |
|---|---|
| 串口乱码 | 波特率/时钟不对；确认 HSE 25 MHz bypass 与 PLL 配置 |
| 程序不运行 | BOOT 引脚、SWD 下载地址、`_estack`/链接脚本 |
| `printf` 无输出 | 先初始化 `BSP_UART_Init()`；GCC 的 `_write`/Keil 的 `fputc` |
| BG_LED 不亮 | 确认 MCP23017 0x26 ACK、PB8/PB7 上拉、底板供电；BG_LED 低电平点亮 |
| 编译报 HAL 头文件缺失 | 包含路径指向 `Libraries/STM32H7xx_HAL_Driver/Inc` 与 CMSIS |
| Keil 工程找不到 `Common` | 用相对路径 `..\..\Common` 并检查分组 |
