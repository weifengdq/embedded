# YT8010A 参考设计原理图解读（Reference Design V1.5，2024-07-09）

> 资料：Motorcomm YT8010A Reference Design V1.5（2024-07-09，2 页；官方版权资料，未随仓库分发）
> 分析方式：pymupdf 400 dpi 整页渲染 + 局部 5~22 倍放大逐区域读图
> 无法从图面确定的点集中列在第 11 节，请勿当作定论。

![官方参考设计整页](../README.assets/yt8010a-refdesign-official.jpg)

---

## 0. 图页结构（先纠正一个容易踩的坑）

这份 PDF 共 2 页，但只有 1 页是原理图：

| 页 | 内容 | 渲染图 |
|---|---|---|
| Page 1 | 封面/修订历史页（Title、Revision 1.0~1.5、Size A3、"Sheet 1 of 2"），无任何电路 | `page1_400dpi.png` |
| Page 2 | 唯一一张原理图（"Sheet 2 of 2"，Sheet Title = YT8010A），含 MAC 侧标签、主芯片、晶振、strapping、电源滤波、MDI/连接器全部内容 | `page2_400dpi.png` |

修订历史（Page 1，逐字摘录）：

| Rev | 日期 | 说明 |
|---|---|---|
| 1.0 | 01/08/2019 | initial version |
| 1.1 | 07/09/2020 | CMC update |
| 1.2 | 05/14/2021 | termination update / notes update |
| 1.3 | 11/23/2021 | Add reserved LPF |
| 1.4 | 12/04/2023 | LPF update / ESD protection update |
| 1.5 | 07/09/2024 | notes and strapping pins update；set R6 R7 FB5 NC；update VDD33_AUX and OVDD_RGMII for sleep mode |

整页分区与对应放大图：

| 区域 | 内容 | 放大图 |
|---|---|---|
| 左上 | "To RGMII&MDIO interface at MAC side" + "Other Signals"（全部是层次/网络标签，不是连接器） | `pmac_block.png` |
| 左中 | U1 YT8010A 引脚全图 | `p2_4_u1_pins.png` |
| 左中下 | 25 MHz 晶振 Y1、C6/C7 | `xtal_full.png`、`pxtal_left.png` |
| 左下 | 上下拉电阻阵列（EN/INH/WAKE、LED、strapping、MDIO） | `p2_1_strap_block.png` |
| 中上 | Reserved LPF + CMC + TVS（MDI 前段） | `pfull_lpf_ctx.png` |
| 右上 | 100 nF 串联电容、OA TC2 端接、varistor、X1 | `p2_7_mdi_right.png` |
| 右下 | 电源滤波/去耦（FB1~FB7、C8~C21） | `p2_8_power.png` |
| 右中 | 1.2 V 内部 LDO 外置 PNP（Q1 FMMT723QTA） | `p2_6_mdi_left.png` 右下角 |

---

## 1. 主芯片 U1 = YT8010A（37 引脚，含 GND_PAD）

引脚连接表（编号与网名按图面；括号内为外部元件）：

| Pin | 符号 | 图上连接 |
|---|---|---|
| 1 | MDC | 网络标签 MDC（→MAC），无外部元件 |
| 2 | OVDD | 与 OVDD_RGMII 经 FB3（BLM18PG330SN1D）互连；C19 10uF + C20 100nF 到 GND |
| 3 | VCNTL | → Q1 基极（1.2V LDO 误差放大器输出） |
| 4 | VSENSE | 1.2 V 输出节点（= Q1 集电极 = DVDDL）；C10 10uF + C11 100nF |
| 5 | LED_n/INT_n | R9 1K → D2 绿色 LED → 3V3；并联 R8 4.7K/NC 到 3V3（详见第 6 节） |
| 6 | XTAL_OUT | 网络 XO → Y1 pin1(XTAL1) + C6 到 GND |
| 7 | XTAL_IN | 网络 XI → Y1 pin3(XTAL2) + C7 到 GND |
| 8 | VDD33_MAIN | 3V3 经 FB6（BLM18PG330SN1D）供电，C21 100nF（在 FB6 的 3V3 侧） |
| 9 | RBIAS | R4 2.4K/1% → GND |
| 10 | AVDDL | DVDDL 经 FB2（BLM18PG330SN1D）；C12 10uF + C13 100nF 到 GND |
| 11 | VDD33_DAC | 3V3 经 FB4（BLM18PG330SN1D）；C16 100nF（3V3 侧）、C17 10uF + C18 100nF（DAC 侧） |
| 12 | TRP | 网络 TRD_P → MDI 链路（第 7 节） |
| 13 | TRN | 网络 TRD_N → MDI 链路 |
| 14 | WAKE | 网络标签 WAKE（→MAC）；R7 4.7K/NC 上拉到 VDD_AUX |
| 15 | VDD33_AUX | VDD_AUX 经 FB1（BLM18PG330SN1D）；C9 1uF 到 GND（FB1 之前另有 C8 1uF） |
| 16 | INH | 网络标签 INH（→ 外部 LDO 使能）；R6 4.7K/NC 上拉到 VDD_AUX |
| 17 | EN | 网络标签 EN（→MAC）；R5 4.7K 上拉到 VDD_AUX（已贴装） |
| 18 | RX_DV / Strap4 | 网络 RXDV（→MAC）+ R12 4.7K↑ / R22 4.7K/NC↓ |
| 19 | RXD3 / Strap3 | + R20 4.7K/NC↑ / R21 4.7K↓ |
| 20 | RXD2 / Strap2 | + R11 4.7K↑ / R19 4.7K/NC↓ |
| 21 | OVDD_RGMII | 与 pin25 短接；经 FB3 与 OVDD 互连；C14 1uF + C15 1uF 到 GND |
| 22 | RXD1 / Strap1 | + R10 4.7K↑ / R18 4.7K/NC↓ |
| 23 | RXD0 / Strap0 | + R23 4.7K/NC↑ / R24 4.7K↓ |
| 24 | RXC | 网络标签 RXC（→MAC），无外部元件 |
| 25 | OVDD_RMII | 图上与 pin21 直接短接（内部短接） |
| 26 | TX_EN | ←MAC |
| 27~30 | TXD3~TXD0 | ←MAC |
| 31 | TXC | ←/→MAC（RGMII 下为 PHY 输出时钟） |
| 32 | DVDDL | 1.2 V 节点（见第 2 节），C10/C11 |
| 33 | SYNC_IO | 红叉未连接（NC） |
| 34 | SYNC_IN | 红叉未连接（NC） |
| 35 | RESET_n | 网络标签 RESET_N（→MAC）+ C5 100pF 到 GND；板上无上拉 |
| 36 | MDIO | 网络标签 MDIO（↔MAC）+ R13 4.7K 上拉到 OVDD_RGMII |
| 37 | GND_PAD | GND |

---

## 2. 电源树

### 2.1 总览

图注原文："If sleep and low power mode are used, VDD33_AUX should be always on. Other 3V3 and OVDD_RGMII can be from power supply controlled by INH"

    常电域（always-on）                          受控域（由 INH 控制的 LDO 输出）
    VDD_AUX (3.3V) ──FB1──> VDD33_AUX (pin15)      3V3 ──FB6──> VDD33_MAIN (pin8)
       ├─ C8 1uF          ├─ C9 1uF                    ├─ C21 100nF(3V3侧)
       ├─ R5 4.7K → EN                                 └─ (MAIN 侧图中无独立电容，见 §11)
       └─ R6/R7 4.7K/NC → INH/WAKE
                                                   3V3 ──FB4──> VDD33_DAC (pin11)
                                                       ├─ C16 100nF(3V3侧)
                                                       └─ C17 10uF + C18 100nF

    内部 LDO + 外置 PNP（1.2V）                    3V3 ──FB5──> OVDD        （FB5 = NC，未贴）
    3V3 ─> Q1(E)                                   OVDD <─FB3─> OVDD_RGMII(pin21/25)
           Q1(B) <─ VCNTL(pin3)                       ├─ C19 10uF + C20 100nF (OVDD)
           Q1(C) ─> VSENSE(pin4) = DVDDL(pin32)       └─ C14 1uF + C15 1uF  (OVDD_RGMII)
           C4 1uF/16V 在 3V3 侧                          VDDIO ──FB7(NC)──> OVDD_RGMII 节点
           DVDDL: C10 10uF + C11 100nF
           AVDDL(pin10) = DVDDL 经 FB2 + C12 10uF + C13 100nF

### 2.2 要点

1. 1.2 V 不是外部电源，而是"内部 LDO + 外置 PNP 管"方案：U1 的 VCNTL（pin3）是内部误差放大器输出，接外部 PNP Q1 = FMMT723QTA 的基极；PNP 发射极（pin2）接 3V3 并经 C4 1uF 去耦；集电极（pin3）= 1.2 V 输出，直接接 VSENSE（pin4）与 DVDDL（pin32）。没有外部分压电阻（VSENSE 直接接输出，靠内部基准固定 1.2 V）。
2. DVDDL 与 VSENSE 是同一个网络；AVDDL 是 DVDDL 经 FB2（BLM18PG330SN1D 磁珠）滤波后的模拟 1.2 V。图注："C10 should be close to U1's pin 4 VSENSE"。
3. VDD33_AUX 是常电：由独立网络 VDD_AUX 经 FB1 供电（C8 在 VDD_AUX 侧、C9 在 VDD33_AUX 侧）。VDD_AUX 同时是 EN/INH/WAKE 上拉的网络——休眠时主 3V3 掉电，PHY 仍能被 EN/WAKE 唤醒。
4. OVDD / OVDD_RGMII 的处理（V1.5 为 sleep 模式改过）：OVDD(pin2) 与 OVDD_RGMII(pin21，pin25 与其内部短接) 经 FB3 互连（已贴装）；3V3→OVDD 的 FB5 为 NC（V1.5 明确置 NC）；VDDIO→OVDD_RGMII 的 FB7 为 NC。也就是说本设计里 OVDD 由 OVDD_RGMII（外部受控 3.3 V）经磁珠供电，而不是板内自产；这与应用说明"OVDD_RGMII 接受控电源、不要用 OVDD 供电"的意图基本一致（OVDD 域含 RESET_N/MDC/MDIO/LED，休眠时应随之掉电）。
5. 电源滤波/去耦元件全部是磁珠 BLM18PG330SN1D + 10uF/1uF/100nF 组合；图注强调"器件数量、种类和参数值请以参考设计为准"。
6. RBIAS：R4 2.4K/1% 到 GND（手册要求 2.4 kΩ±1%）。

电源区放大图：`pz_1_fb1_aux.png`（VDD_AUX/FB1）、`pz_2_ovdd_fb3.png`（OVDD/FB3/FB7）、`pz_3_3v3_dac.png`（3V3/FB4）、`pz_4_3v3_ovdd_main.png`（FB5/FB6）、`pz_5_vsense_dvddl.png`（1.2 V/FB2）。

---

## 3. 25 MHz 晶振

- Y1：25 MHz、4 焊盘贴片晶振；图上引脚定义为 pin1 = XTAL1、pin3 = XTAL2、pin2/pin4 = NC（红叉未连接）。符号内画的是无源石英晶振（不是有源振荡器）。
- pin1(XTAL1) → XO → U1 pin6 (XTAL_OUT) + C6 到 GND；
- pin3(XTAL2) → XI → U1 pin7 (XTAL_IN) + C7 到 GND。
- C6、C7 图上只画了电容符号、没有标容值，旁边图注："Calculate the value of external load capacitor according to the crystal load capacitance"（按晶体 CL 计算，典型 CL=10 pF 约 2x(CL-Cstray) ≈ 12~15 pF）。没有任何串联电阻、也没有并联 1 MΩ 反馈电阻（依赖芯片内部）。
- 手册补充：也可用外部 25 MHz 时钟直接驱动 XTAL_IN，此时 XTAL_OUT 悬空。

图：`xtal_full.png`、`pxtal_left.png`

---

## 4. 复位与 MDIO/MDC

- RESET_N（pin35）：只接了一个 C5 100 pF 到 GND（小电容滤波/抗干扰），然后作为网络标签 RESET_N 引出到 MAC 侧。板上没有上拉电阻。
  - 图注："RESET_N signaling voltage should be same as OVDD"（复位电平必须与 OVDD 同域）。
  - 应用说明：如需上拉，应上拉到 OVDD；休眠掉电后 MDIO/RESET_N 为高电平，MAC 侧 IO 要拉高或加隔离防止漏电。
- MDIO（pin36）：R13 4.7K 上拉到 OVDD_RGMII（已贴装），再引出到 MAC。
- MDC（pin1）：直连网络标签，无外部元件。

图：`preset.png`、`p2_1_strap_block.png`

---

## 5. Strapping 电阻网络（RXDV / RXD[3:0]）

结构：每根 strapping 线都有两个可选电阻位——一个上拉到 OVDD_RGMII（外侧右侧母线），一个下拉到 GND（内侧母线）；"4.7K/NC" 表示有焊盘但不贴装。RXD 在手册里带内部下拉（图中标 "(IPD)"）。

图：`pstr_rx01.png`、`pstr_rx23.png`、`pstr_rails.png`（右母线 = OVDD_RGMII，内母线 = GND）

| 信号 | 上拉位（→OVDD_RGMII） | 下拉位（→GND） | 实际电平 |
|---|---|---|---|
| RXD0（pin23, Strap0） | R23 4.7K/NC | R24 4.7K（贴） | 0 |
| RXD1（pin22, Strap1） | R10 4.7K（贴） | R18 4.7K/NC | 1 |
| RXD2（pin20, Strap2） | R11 4.7K（贴） | R19 4.7K/NC | 1 |
| RXD3（pin19, Strap3） | R20 4.7K/NC | R21 4.7K（贴） | 0 |
| RXDV（pin18, Strap4） | R12 4.7K（贴） | R22 4.7K/NC | 1 |
| MDIO（pin36，非 strapping） | R13 4.7K（贴） | — | 上拉 |

### 推断结论（与图面红字图注完全吻合）

- Strapping[4:0] = RXDV, RXD3, RXD2, RXD1, RXD0 = 1,0,1,1,0
- PHY 地址 = 2：手册定义 PHY Address = Strapping[4] + 1，Strapping[4]=RXDV=1，故为 2。图注："PHY address = 2"。
- Slave 模式：Strapping[3]=RXD3=0，即 Slave（1=Master）。图注："Slave mode"。
- RGMII：Strapping[2:0] = RXD2,RXD1,RXD0 = 110b，即 RGMII（表：000=MII、001=RMII2、010=RMII1、100=REMII、110=RGMII、111=Reserved/Scan）。图注："Set to RGMII"。
- 三条图注（Set to RGMII / Slave mode / PHY address = 2）与电阻读数互相印证，可认为读数可靠。
- 板上 strapping 图注原文：RX_DV (IPD): PHYA = 00000 + PHYA[0] + 1；RXD3 (IPD): 0 = Slave; 1 = Master；RXD2/RXD1/RXD0 (IPD): 000=MII; 100=REMII; 001=RMII2; 110=RGMII; 010=RMII1; 111=Reserved。

---

## 6. LED_N / INT_N（pin5）——本任务重点

### 6.1 图面事实

放大图：`p2_2_intled_zoom.png`（最清楚的一张，可直接读）

    （上拉到 3V3 的预留位，灰色 + 红 NC = 有焊盘、不贴装）
                        R8  4.7K / NC
                     ┌──────///──────┐
    INT/LED (pin5) ──┤                 ├────── 3V3（受控电源）
                     └── R9 1K ──>|────┘
                        （已贴装）   D2 GREEN LED

- pin5 → R9 1K（已贴装）→ D2（GREEN LED）→ 3V3。
- LED 极性：阳极接 3V3，阴极朝 pin5 一侧（绿色三角形箭头指向 pin5 方向、竖杠在 pin5 侧），即电流路径为 3V3 → LED 阳极 → 阴极 → R9 1K → pin5；pin5 被内部开漏拉低时 LED 点亮，R9 是 1 kΩ 限流电阻。
- R8 = 4.7K/NC：与 LED+R9 支路并联、从 INT/LED 节点上拉到 3V3 的预留上拉位，出厂不贴装。
- 3V3 是受控电源（INH 控制的 LDO 输出），与"LED 的阳极接受控电源"的应用说明一致；V1.5 的图注也特别提到休眠时 3V3/OVDD_RGMII 由 INH 控制。
- 除 R8/R9/D2 外，pin5 上没有任何其他外部元件（无下拉、无串阻、无缓冲器）。

### 6.2 对"nINT 能不能省掉"的直接含义（重要）

1. 手册定义 pin5 为 LED_N/INT_N 双功能、开漏输出（O, od）、低有效，上电默认是 LED 功能；要当 INT_N 用必须通过 MDIO 寄存器改成中断功能。参考设计没有把 INT_N 接到任何 MCU 引脚（图上 pin5 只到 LED 支路，没有任何"→MAC"的网络标签），也就是参考设计本身就不使用 nINT——它只当 LED 用。
2. 参考设计没有为 INT_N 贴任何上拉电阻：唯一"存在"的上拉是 R8 4.7K/NC（未贴）。应用说明明确写："INT_N 如要使用，4.7K 上拉到受控电源"。所以：
   - 不用 nINT（只用 LED 或完全不用该脚）：可以直接省，最小系统不受影响，也不需要补任何电阻；
   - 要用 nINT：必须补上拉（贴 R8 4.7K 到 3V3，或在 MCU 端开内部上拉），否则开漏输出没有确定的高电平；同时 MCU 端要有 GPIO/EXTI 并做中断配置。
3. 注意 LED 支路对 nINT 电平的影响：LED 支路（3V3-LED-1K）不是真正的上拉（LED 有约 2 V 正向压降，高阻态下几乎不导通，只提供 uA 级微弱上拉），不能替代 4.7 kΩ 上拉；若把该脚既当 LED 又当 INT_N，LED 电流会灌入 MCU 输入，需评估（参考设计没有这种复用接法）。
4. 图中 R8 的 NC 与 R5(EN) 的已贴装形成对照：说明 V1.5 有意把"INT_N 上拉"做成可选（板子上留位但不贴）。

---

## 7. MDI 与连接器（TRP/TRN → X1）

### 7.1 信号链（极性对照表）

| 段 | P 侧 | N 侧 |
|---|---|---|
| PHY | U1 pin12 TRP | U1 pin13 TRN |
| 网名 1 | TRD_P | TRD_N |
| ESD | D1（TVS，3 脚：两路 + GND），跨接在 LPF 之后、CMC 之前 | 同左 |
| "Reserved LPF" | L2 120nH 串联；R14/R15 49.9Ω + C22 47pF 端接（L2 之前）；R16/R17 49.9Ω + C23 47pF（L2 之后） | L3 120nH 串联；R14/R15→C22；R16/R17→C23 |
| 共模扼流圈 | L1（CMC）pin2 → pin3，不换极性 | pin1 → pin4 |
| 网名 2 | RTX_P | RTX_N |
| 串联电容（OA TC2） | C1 100nF/100V（串联） | C2 100nF/100V（串联） |
| 网名 3 | TRX_P | TRX_N |
| 端接（连接器侧） | R1 1K 到公共节点 | R2 1K 到公共节点 |
| 公共节点 | C3 4.7nF/100V → GND；R3 100K → GND | 同左 |
| ESD（靠近连接器） | V1 Chip Varistor → GND | V2 Chip Varistor → GND |
| 连接器 | X1 = Molex 34793-0040（Mini50，4 位，2.0 mm 单排直角板端公头），pin 2 | pin 3 |

X1 只有 pin2/pin3 使用；pin1 与 pin4 打红叉（NC）。见 `px1_wide.png`。

### 7.2 说明与规则

- 极性保持：TRP→P、TRN→N 全程不变；CMC 符号为直通（pin2→3、pin1→4），图中没有交叠/反接标记。真正上板后建议用万用表/链路测试确认 CMC 与连接器定义。
- P/N 命名规律：TRD_*（PHY 侧）→ RTX_*（CMC 输出）→ TRX_*（连接器侧），三段的 P/N 一一对应。
- "Reserved LPF"（红色虚线框 + 红字标题，位置在 PHY 与 CMC 之间）：L2/L3 120 nH 串联在两根线上，前后各有一组 49.9Ωx2 + 47pF 到 GND 的端接/滤波（两组 49.9Ω 分别取自 P、N 两根线并在中点汇合，等效约 100 Ω 差分端接 + 共模电容，详见 `pfull_lpf_ctx.png`）。注意：L2/L3 是串联在信号路径上的，所以"预留"只能是"可裁剪、但必须贴装（或 0Ω 短接）"，否则链路断开；图中这些元件没有标 NC（对比 R6/R7/R8 等灰色+NC 的画法），按图应为贴装。装配状态请以 BOM 为准。
- OA TC2 端接（图注逐字）："According to OPEN Alliance TC2: C1 C2 and C3's tolerance <= 10%; C1 C2 and C3's voltage range: For 48V electrical systems, typically 100V min. For 12V systems typically 50V electrical strength is sufficient. R1 R2's tolerance <= 1%; R1 R2's power rating >= 0.4W; R3's tolerance <= 10%; R3's power rating >= 0.1W"。
- 差分阻抗 100 Ω（绿色图注 "Differential 100 Ohm impedance"）：PCB 上 TRD/RTX/TRX 差分对按 100 Ω 差分走线。
- V1/V2 要靠近连接器（图注 "V1 V2 should be close to connector"）；D1 在 LPF 与 CMC 之间（靠近 PHY 侧）。
- 器件参数留白：L1 只写 "CMC"、D1 只写 "TVS"、V1/V2 只写 "Chip Varistor"、D2 只写 "GREEN LED"——图上没有具体料号/参数，需查 BOM。C1/C2 是串联在 MDI 上的 100 nF/100 V（OA TC2 要求），不是对地电容。
- 连接器料号：34793-0040 = Molex Mini50 系列 34793、4 位、2.0 mm 间距、单排、直角、板端公头（unsealed），对应母座为 Mini50 34791 系列（来源：Molex 产品页/分销商页面，仅作参考）。

图：`p2_c_mdi.png`（整体）、`p2_6_mdi_left.png`（LPF/CMC/TVS）、`p2_7_mdi_right.png`（C1/C2、TC2 端接、X1）。

---

## 8. 其他信号、测试点/跳线

- MAC 侧没有任何连接器/串阻，只有层次标签（红色箭头）指示 "To RGMII&MDIO interface at MAC side"：
  - 发送（MAC→PHY）：TXD0~TXD3、TXEN、TXC；
  - 接收（PHY→MAC）：RXD0~RXD3、RXDV、RXC；
  - 管理：MDIO（双向）、MDC。
- Other Signals（单独一组网络标签）：RESET_N、WAKE、INH、EN——都直接引到 MAC/外部电路，板上只有第 2~6 节所述的电容/上拉。
- SYNC_IN(34)、SYNC_IO(33)：打红叉，未连接。
- 没有测试点（TP）、没有跳线/0Ω 选择位：全板唯一的物理连接器是 X1（MDI），唯一的指示器件是 D2（绿 LED）；所有功能选择靠贴/不贴电阻（R6、R7、R8、R18~R23 等 NC 位）完成。
- 该参考设计未包含 RJ45/变压器（100BASE-T1 是单对车载以太网，只走 X1 的 2 根线）。

图：`pmac_block.png`、`p2_9_mac_left.png`

---

## 9. 与数据手册/应用说明的对照（用于判断可信度）

| 项 | 参考设计图面 | 手册/应用说明 | 一致性 |
|---|---|---|---|
| 1.2 V 产生 | VCNTL→PNP 基极、VSENSE 接 1.2 V 输出，无分压 | DS：VCNTL 接外部 PNP 基极；VSENSE 接外部 1.2 V | 一致 |
| RBIAS | 2.4K/1% 到 GND | DS：2.4 kΩ±1% | 一致 |
| PHY 地址 | RXDV 上拉=1 即 addr 2 | DS/应用说明：PHY Address = Strapping[4]+1 | 一致 |
| Master/Slave | RXD3 下拉=0 即 Slave | 0=Slave、1=Master | 一致 |
| xMII | RXD2/RXD1/RXD0 = 110 即 RGMII | 3'b110=RGMII | 一致 |
| EN 未用 | 4.7K 上拉 VDD_AUX（R5 贴装） | 应用说明：4.7K 上拉到 VDD33_AUX | 一致（同属常电域，VDD_AUX 经 FB1 即 VDD33_AUX） |
| VDD33_AUX | 由 VDD_AUX 常电经 FB1 | 应用说明：需单独常电 3.3 V | 一致 |
| MDIO 上拉 | 4.7K 到 OVDD_RGMII | 应用说明：上拉到 OVDD（两者经 FB3 同域） | 一致 |
| RESET_N 上拉 | 板上无上拉，只有 100 pF | 应用说明：RESET_N（如要上拉）上拉到 OVDD（可选） | 一致（不强制） |
| LED 阳极 | 接 3V3（受控） | 应用说明：LED 阳极接受控电源 | 一致 |
| INT_N 上拉 | R8 4.7K/NC 预留、不贴 | 应用说明：INT_N 如要使用，4.7K 上拉到受控电源 | 一致（参考设计不用 INT_N） |
| OVDD_RGMII | 由外部受控电源，经 FB3 供 OVDD；FB5(NC) 3V3→OVDD | 应用说明：OVDD_RGMII 接受控电源，不要用 OVDD 供电 | 基本一致（本设计 OVDD 作为负载，见 §11） |

---

## 10. 给"是否省掉 nINT"决策的要点（提炼）

1. 参考设计本身就没有把 nINT 引到 MCU，pin5 只驱动 LED；不接 MCU 完全不影响 PHY 上电/链路/PHY 地址（地址由 RXDV 决定，与 pin5 无关）。
2. 板上没有已贴装的 INT_N 上拉（R8 4.7K 为 NC 预留位）；要用中断就必须补 R8 或在 MCU 侧开内部上拉，并注意 3V3（受控域）与 MCU IO 电平是否同域。
3. LED 支路（3V3→LED→1K→pin5）不能当作可靠上拉；如果不用 LED、只用 nINT，建议 D2/R9 不贴、改贴 R8。
4. 若既不用 LED 也不用中断：pin5 悬空即可（内部为开漏输出，不驱动时不会漏电到外部）。
5. 休眠（TC10）场景下 pin5 所在域是 OVDD（受控域，随 3V3 掉电），此时 nINT 不会工作；需要唤醒应使用 WAKE（pin14）/EN（pin17）。

---

## 11. 不确定项 / 待复核（明确标注，勿当定论）

1. VDD33_MAIN 侧去耦：图上 3V3→FB6→VDD33_MAIN，只有 C21 100nF 画在 FB6 的 3V3 侧，VDD33_MAIN 侧未画独立电容。按常规应有 MAIN 侧去耦，建议核对 BOM/PCB 或原始工程（可能是画在磁珠之前共用，也可能是图纸简化）。
2. "Reserved LPF" 的装配状态：整块标 Reserved（预留），但元件全部按正常（非 NC）绘制且串联在信号路径上。判断为"贴装"（否则链路断开），但最终以 BOM 为准。
3. LPF 内 R14~R17 与 P/N 的精确对应：从对称布局看是每组 2x49.9Ω 分别取 P、N 并在中点汇合，等效 100 Ω 差分端接 + 47 pF 共模电容；具体 R14/R15/R16/R17 哪只接 P、哪只接 N 建议以原始工程文件复核。
4. L1/D1/V1/V2/D2 无具体料号：只写了 CMC / TVS / Chip Varistor / GREEN LED，需查 BOM。
5. C6/C7 无容值：按晶振 CL 计算，图上留白（不是漏读）。
6. OVDD 的属性：手册把 OVDD 描述为 IO 电源（PWR, IO），应用说明表格里写成"电源输出"；本设计通过 FB3 让 OVDD 与 OVDD_RGMII 同域、由外部受控 3.3 V 供电，FB5(3V3→OVDD) 置 NC。二者不矛盾（本设计按"外部供电"用法），但若严格按应用说明做休眠设计，需确认 FB3 是否应该保留（应用说明写"不要使用 OVDD 供电"）。
7. 图签：Sheet 2 of 2、Project "YT8010A reference design"、Rev 1.5、Size A3、Date 2024/7/9、Drawn By QWB（见 `p2_10_titleblock.png`）。
8. 本文对 X1 = Molex 34793-0040（Mini50，4 位，2.0 mm）的厂商/系列信息来自网络检索，仅作选型参考，图纸只给了料号。

---

## 附录 A：元件清单（按图面读数，NC = 不贴装）

电容：C1/C2 100nF/100V、C3 4.7nF/100V、C4 1uF/16V、C5 100pF/16V、C6/C7 无值（晶振负载电容）、C8/C9 1uF/16V、C10 10uF/16V、C11 100nF/16V、C12 10uF/16V、C13 100nF/16V、C14/C15 1uF/16V、C16 100nF/16V、C17 10uF/16V、C18 100nF/16V、C19 10uF/16V、C20 100nF/16V、C21 100nF/16V、C22/C23 47pF。

电阻：R1/R2 1K、R3 100K、R4 2.4K/1%、R5 4.7K、R6 4.7K/NC、R7 4.7K/NC、R8 4.7K/NC、R9 1K、R10/R11/R12 4.7K、R13 4.7K、R14~R17 49.9、R18 4.7K/NC、R19 4.7K/NC、R20 4.7K/NC、R21 4.7K、R22 4.7K/NC、R23 4.7K/NC、R24 4.7K。

电感/磁珠：L1 CMC（无型号）、L2/L3 120nH；FB1~FB6 BLM18PG330SN1D、FB7 BLM18PG330SN1D/NC。

半导体/其它：U1 YT8010A（37 pin）、Q1 FMMT723QTA（PNP）、D1 TVS、D2 GREEN LED、V1/V2 Chip Varistor、Y1 25MHz 4-pad、X1 Molex 34793-0040。

已贴装"功能选择"位：R5（EN 上拉）、R10/R11/R12（RXD 上拉）、R21/R24（RXD 下拉）、R13（MDIO 上拉）；NC 位：R6、R7、R8、R18、R19、R20、R22、R23、FB5、FB7。

---

## 附录 B：图注/Notes 摘录（原文，便于引用）

1. "The quantity, type, and specifications of the devices should be in accordance with the reference design / 器件数量，种类和参数值请以参考设计为准"
2. "RESET_N signaling voltage should be same as OVDD"
3. "Calculate the value of external load capacitor according to the crystal load capacitance"
4. Open Alliance TC2 note（C1/C2/C3 容差 <=10%、耐压；R1/R2 容差 <=1%、功率 >=0.4 W；R3 容差 <=10%、功率 >=0.1 W）
5. "C10 should be close to U1's pin 4 VSENSE"
6. "If sleep and low power mode are used, VDD33_AUX should be always on. Other 3V3 and OVDD_RGMII can be from power supply controlled by INH"
7. "V1 V2 should be close to connector"
8. "Differential 100 Ohm impedance"
9. Strapping 表："RX_DV (IPD): PHYA = 00000 + PHYA[0] + 1；RXD3 (IPD): 0 = Slave; 1 = Master；RXD2/RXD1/RXD0 (IPD): 000 = MII; 100 = REMII; 001 = RMII2; 110 = RGMII; 010 = RMII1; 111 = Reserved"
10. 芯片侧网络标签："To RGMII&MDIO interface at MAC side"、"Other Signals"