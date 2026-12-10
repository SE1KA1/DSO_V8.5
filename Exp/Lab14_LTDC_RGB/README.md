# Lab14 LTDC：3.2" RGB LCD 基础显示

驱动板载 3.2" RGB 屏 **TK032F8004（ILI9806E 控制器）**，用 LTDC 在
SDRAM 帧缓存上做清屏、色带和双缓冲动画。

## 硬件与参数

| 项 | 值 |
|---|---|
| 面板 | TK032F8004，3.2"，**原生 480×800**，RGB565 |
| 安装 | 横装（长边对使用者），代码按 **旋转 270°** 映射成 800×480 逻辑坐标 |
| 像素时钟 | PLL3：25 MHz / 5 × 88 / 18 = **24.44 MHz** |
| 时序 | hsw=hbp=hfp=1、vsw=vbp=vfp=1 → 482×802，约 **63 Hz** |
| 极性 | HS/VS 高有效、DE 高有效、像素在 **时钟下降沿** 采样 |
| 帧缓存 | RGB565，480×800×2 = **768 000 B**；FB0=0xC0000000，FB1=0xC00C0000 |
| 背光 | PB14，高电平点亮 |
| 面板控制 | 三线串行：CS=PH6、SCK=PH7、SDA=PH8（新转接板；旧板 CS=PG10） |

> **PH6/PH7/PH8 与扩展板隔离复用**：`EXP_FpgaBusIsolate()` 会先驱动这三个脚，
> 随后面板初始化把它们接管成串行控制。扩展板 FPGA 由 **PC6=nCONFIG 保持复位**，
> 所以不会回到 FMC 总线上。

## 构建

```bash
cd Exp/Lab14_LTDC_RGB
make
```

Keil：`MDK-ARM/Lab14_LTDC_RGB.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab14.py` 生成）。

## 现象

```text
[Lab14] LTDC 3.2" RGB panel TK032F8004 (ILI9806E)
[Lab14] native 480x800, RGB565, framebuffer @0xC0000000/0xC00C0000
[Lab14] logical 800x480, rotate 270 deg
[Lab14] extension FPGA held in reset (PC6 low)
[Lab14] SDRAM ready, SDCLK=67 MHz, walk_err=0/256
[Lab14] panel registers loaded (DPI mode, RGB565)
[Lab14] LTDC running, pixel clock 24.44 MHz, ~63.2 Hz
[Lab14] backlight on
[Lab14] 0: orientation check
[Lab14]    expect RED top-left, GREEN top-right, BLUE bottom-left, YELLOW bottom-right
[Lab14] A: full-screen colours
[Lab14] B: 8 colour bars
[Lab14] C: double buffering, moving box
[Lab14] done, static frame + LED heartbeat
```

## 常见现象与处理

| 现象 | 处理 |
|---|---|
| 花屏/彩色噪点 | 先把 SDRAM 降到 67 MHz（本代码自动做）；仍花屏则把 PLL3R 改大（如 22 → 20 MHz） |
| 方向不对 | 看方向检查页：四角颜色与预期不符时改 `LAB14_ROTATE`（90 ↔ 270 相差 180°，0/180 为竖装） |
| 红蓝颠倒 | 面板 `MADCTL` 从 `0x00` 改成 `0x08` |
| 全白/无显示 | 背光 PB14、面板 0x29(Display On)、0xB0=0x05(DPI) 三个点依次查 |
| 图像整体偏移/黑边 | 调 hbp/hfp/vbp/vfp（当前都是 1，属面板实测值） |
| 图像撕裂 | 双缓冲切换不在消隐期，属正常；Lab15 可用行中断在 VBlank 切换 |

## 说明

- SDRAM 区域是 **non-cacheable**，CPU 写完 LTDC 立刻能读到，不需要 clean；
- LTDC 持续从 SDRAM 读 48 MB/s（480×800×2×63），与 CPU 抢带宽，
  所以 67 MHz 下绘制一屏需要几十毫秒，动画帧率有限；
- 面板初始化用 0x70(命令)/0x72(数据) 前缀的三线串行，不是标准 SPI。
