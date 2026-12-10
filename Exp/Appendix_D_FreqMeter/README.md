# 附录 D：频率计（3.2" UI & PC Qt UI）

以 Lab15 的 3.2" RGB/LTDC 显示与字库为基础，加入 Lab08 的 **TIM2 外部时钟测频**
（PA1 = RMII_REF_CLK，50 MHz 或 25 MHz），在 LCD 上显示频率/周期/闸门/统计，
并通过 USART1 输出 `FREQ` 行给 PC 端 PySide6 界面。

> 依赖：Lab08（TIM2 外部时钟测频）、Lab14/15（LTDC 与字库）。
> PA1 上的频率来自底板的 LAN8720A REF_CLK（本板为 50 MHz）；无网口模块时
> 会显示 `NO SIGNAL`。

## 测频与闸门

- TIM2_CH2（PA1，AF1）配置为外部时钟模式 1（TI2FP2），32 位自由计数；
- 闸门时间：**1 s（默认）/ 100 ms / 10 ms**，通过串口单字符切换：
  `1` / `2` / `3`；`r` 清零统计；`?` 帮助；
- 每次闸门输出：

```text
FREQ hz=50000000 gate_ms=1000 min=49999990 max=50000010 samples=12
```

- LCD 显示：FREQ、PERIOD、GATE、MIN/MAX、SAMPLES；无信号显示 `NO SIGNAL`。

## 构建

Keil：`MDK-ARM/Appendix_D_FreqMeter.uvprojx`（Target Flash，AC5）；
CubeIDE：`STM32CubeIDE`（`make_env.bat` → make）；
GCC：`make`（依赖 arm-none-eabi-gcc 9+）。

> Keil 后处理若报 `CreateProcess failed`，是环境问题；手动复制
> `Objects/Appendix_D_FreqMeter.hex` 即可。

## PC 端（PySide6）

**推荐：直接运行 `pc\run.bat`**（首次会自动创建 `.venv` 并安装
PySide6/pyserial），或手动：

```bash
cd Exp/Appendix_D_FreqMeter/pc
python -m venv .venv
.venv\Scripts\pip install -r requirements.txt
.venv\Scripts\python freq_meter.py COMx
```

> 直接用系统 `python` 运行时若报 `No module named 'PySide6'`，说明没有装依赖；
> 用 `run.bat` 或上面的 venv 命令即可。也可以借用现有环境：
> `D:\DSO_V8.5\pc_switch_panel\.venv\Scripts\python.exe freq_meter.py COMx`。

- 串口 115200（与固件 `EXP_UART_BAUD` 一致）；
- 大字号显示频率，附闸门、min/max、样本数，以及最近 120 个闸门的趋势图；
- 串口断开时界面保留最后一帧。

## 现象

```text
[Appendix D] frequency meter: PA1/TIM2 + 3.2" LCD + PC UI
[D] SDRAM ready, SDCLK=100 MHz, walk_err=0/256
FREQ hz=50000000 gate_ms=1000 min=50000000 max=50000000 samples=1
```

PC 端显示 `50.000000 MHz`，趋势为一条稳定直线。
