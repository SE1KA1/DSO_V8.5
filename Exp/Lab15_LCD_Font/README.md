# Lab15 3.2" LCD 中英文字符显示

在 Lab14 的帧缓存与旋转映射之上，实现 **UTF-8 → Unicode → 字模 → 描点**
的文字渲染：ASCII 用 16×32、中文用 32×32，两种字号同一条代码路径。

## 字库怎么来的

`App/font_data.c` 由脚本生成，不复制任何第三方字模表：

```bat
.venv\Scripts\python.exe Exp\ci\gen_font.py
```

- ASCII 0x20–0x7E：系统等宽字体（consola）自动选最大可用字号（16×32）；
- 中文：微软雅黑 32 px，字符集由脚本里的 `CJK_TEXT` 决定（当前 60 个，
  覆盖本实验全部文案）；
- 每个字形存为 `{code, bmp[]}`，**按 Unicode 查表**；
  想加字就改 `CJK_TEXT` 重跑脚本。

## 渲染链路

```text
UTF-8 字节流 --utf8_next()--> 码点 --font_lookup()--> 位图 --逐点--> 帧缓存
```

- `utf8_next()` 处理 1–4 字节序列，非法字节返回 U+FFFD；
- 码点 < 0x80 查 16×32 表，其余查 32×32 表；
- 找不到字形时画一个空心方框，便于发现缺字；
- 绘制坐标是逻辑 800×480，经 `fb_index()` 旋转到面板原生 480×800。

## 现象

```text
[Lab15] Chinese/English text on the 3.2" RGB panel
[Lab15] font tables: ascii=95 (16x32) cjk=60 (32x32)
[Lab15] SDRAM ready, SDCLK=67 MHz, walk_err=0/256
[Lab15] panel registers loaded
[Lab15] backlight on
[Lab15] A: ASCII 16x32
[Lab15] B: Chinese 32x32
[Lab15] C: mixed UI layout + live counter
[Lab15] done, static frame + LED heartbeat
```

屏幕上依次出现：

1. ASCII 三行（标题、字符集示例）；
2. 五行中文（“嵌入式学习实验”“中文字符显示”“示波器 温度 电压 频率”等）；
3. 一个简易界面：顶部标题栏“系统状态”，三行参数，计数器与进度条；
4. 结束页“实验完成 / Lab15 OK”。

## 常见问题

| 现象 | 处理 |
|---|---|
| 中文显示成空心框 | 该字不在 `CJK_TEXT` 里：加字后重跑 `gen_font.py` |
| 中文乱码/错位 | 源文件必须是 **UTF-8**；`utf8_next()` 按 UTF-8 解析 |
| 字太宽/太窄 | 改 `gen_font.py` 里的字宽（8/16）或字体文件 |
| 文字方向不对 | 与 Lab14 相同：`LAB15_ROTATE`（当前 270） |
| 屏幕无显示 | 同 Lab14：0xB0=0x05、0x29、PB14 背光、SDCLK=67 MHz |

## 构建

```bash
cd Exp/Lab15_LCD_Font
make
```

Keil：`MDK-ARM/Lab15_LCD_Font.uvprojx`；CubeIDE：`STM32CubeIDE` 工程
（`python Exp/ci/scaffold_lab15.py` 生成）。
