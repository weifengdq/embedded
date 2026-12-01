# YT8010A 最小系统板 硬件说明

> 依据: 本板真实原理图 [yt8010a_sch.pdf](../yt8010a_sch.pdf) (单页 A4), 器件位号与参数取自
> 原理图文本; 电气配置以实测寄存器为准 (见 README 的 [实测: 识别与链路](../README.md#实测-识别与链路))。
> 官方参考设计 (Motorcomm YT8010A Reference Design V1.5) 是另一个设计, 差异见
> [README](../README.md) 与 [yt8010a_refdesign.md](yt8010a_refdesign.md)。

## 概览

单板 = **YT8010A** (QFN36) + 25MHz 无源晶振 + 内部 LDO/外置 PNP 产生 1.2V +
2x7 2.54mm 排针 (接 MCU) + 2-pin 100BASE-T1 连接器 + 单颗 LED。

- 单 **3V3** 供电 (无独立常电, 不适合 TC10 休眠/唤醒应用)
- xMII: **RMII2** (PHY 输出 50MHz REF_CLK 给 MCU)
- PHY 地址 **2**, 角色 **Slave** (实测)
- 接口: 2x7 排针引出 RMII + MDC/MDIO + 复位 + nINT + 3V3/GND

![原理图](../README.assets/yt8010a-sch.png)

## 器件与网络

### PHY 与晶振

| 位号 | 器件/参数 | 说明 |
| :--- | :--- | :--- |
| U1 | YT8010A | 100BASE-T1 PHY, QFN36, EP(37) 接地 |
| X1 | X322525MOB4SI | 25MHz 无源晶振 |
| C17/C18 | 20pF | 晶振负载电容 |
| R2 | 2.4K | RBIAS 到 GND (手册要求 2.4K ±1%) |
| R1 | 4.7K | MDIO 上拉到 3V3 |

### 电源

![电源区](../README.assets/yt8010a-sch-power.png)

| 网络 | 来源/说明 |
| :--- | :--- |
| 3V3 | 单板输入 |
| VDD33_MAIN / VDD33_DAC | 3V3, 本地 10uF + 100nF 去耦 (C3~C8) |
| VDD33_AUX | 3V3 经 FB1 (BLM18PG121SN1D) + C1 1uF |
| OVDD_RMII | 3V3 经 FB2 (BLM18PG121SN1D) + C13/C14 1uF |
| 1V2 (AVDDL/DVDDL) | 内部 LDO + 外置 PNP **Q1 SS8550** (可替 FMMT723QTA) 产生; 经 FB3 滤波; C9~C12/C15/C16 去耦 |
| U2 | NC/ME6211C12M5G-N | 外部 1.2V LDO 备选位, **未贴** (默认用内部 LDO + PNP) |

### Strapping / EN

- 实测上电配置: **PHYAD=2 / Slave / RMII2(REF_CLK 输出)**;
  上电后读 `ext 0x4000 = 0x2000` 确认 RMII2, `ext 0x1000[9]=0` 为 Slave
- 原理图注释: `PHYAddr=00000+PHYA[0]+1=2`、`RMII2 模式, 输出50MHz给MCU`、
  `[2:0]=3'b001: RMII2 (REF_CLK output)`、`0 Slave, 1 Master`
- 相关电阻: R6/R10/R11/R12 = 4.7K; R7/R13/R3/R5/R8/R14 = NC
  (具体哪个电阻对应哪一位 strap 以原理图连线为准; 地址/角色/xMII 以实测为准)
- **EN**: R4 4.7K 上拉到 3V3 (不使用休眠功能时手册要求 EN 上拉)

### LED / nINT (pin5)

- `3V3 — R15 5.1K — LED1 (KT-0603W) — pin5`, **开漏低电平点亮**
- 4.7K 上拉位 **R8 = NC (未贴)** → nINT 开漏**没有硬件上拉**:
  要用中断必须使能 MCU 内部上拉, 或补焊 4.7K 到 3V3
- pin5 功能由 `ext 0x4001[14]` 选择: 0=LED (默认), 1=nINT; 两者二选一
- nINT 同时引到 2x7 排针, 可接 MCU 外部中断 (也可不接, 用 MDIO 轮询链路状态)
- 实测 LED 行为见 README 的 nINT/LED 专题

### MDI / 连接器

| 位号 | 器件/参数 | 说明 |
| :--- | :--- | :--- |
| C19/C20 | 100nF/50V | 隔直电容 (TRP/TRN) |
| L1 | ACT1210L-201-2P-TL00 | 共模扼流圈 (CMC) |
| J1 | c50126v-2p0g56 | 2-pin 100BASE-T1 连接器 |
| R16/R17 | 1K | 连接器外壳/屏蔽到公共点 |
| R18 | 100K | 公共点到 GND |
| C21 | 4.7nF | 公共点到 GND |
| MOV1/MOV2 | NC (AVRH10C221KT1R5YA8) | 预留压敏电阻位, 未贴 |

### 2x7 排针 H1

型号 PZ2.54-2X7P (2x7, 2.54mm), 引出信号 (顺序以原理图/丝印为准):

- RMII: `RMII_TXCK` (REF_CLK, PHY 输出 50MHz)、`RMII_TXD0`、`RMII_TXD1`、
  `RMII_TXEN`、`RMII_RXD0`、`RMII_RXD1`、`RMII_RXDV` (CRS_DV)
- 管理: `MDC`、`MDIO`
- 控制: `PHY_NRST`、`nINT`
- 电源: `3V3`、`GND`

> 排针信号电平为 3.3V (OVDD_RMII = 3V3), 与 STM32H723 的 ETH RMII 电平兼容。

## 与官方参考设计的差异 (摘要)

| 项目 | 官方参考设计 V1.5 | 本板 |
| :--- | :--- | :--- |
| 1.2V 电源 | 内部 LDO + FMMT723QTA | 内部 LDO + **SS8550**; 外部 LDO U2 位 **NC** |
| VDD33_AUX | 独立常电 VDD_AUX | 3V3 经 FB1 (无常电, 不适合 TC10) |
| xMII strap | RGMII(110b) | **RMII2(001)** |
| LED | R9 1K + D2, R8 4.7K 上拉 NC | **R15 5.1K + LED1**, R8 NC |
| MDI | CMC + 预留 LPF + 隔直 + Mini50 | 隔直 + CMC + **2-pin J1**; LPF 无, MOV NC |
| 对外接口 | 2x7 排针 | 2x7 排针 H1 |

## 已知硬件限制

1. **无 TC10 常电**: VDD33_AUX 由 3V3 供电, 进 sleep 后整板掉电, 无法软件唤醒;
   TC10 休眠/唤醒功能在本板上不可测 (需要改硬件)
2. **nINT 无硬件上拉** (R8 NC): 开漏中断需 MCU 内部上拉或补 4.7K
3. **无 SYNC_IN/SYNC_IO 引出**: PTP 的 PPS/Trigger/Event Capture 无法物理验证
4. **单 3V3 供电**, 无独立 1.2V 外部电源测试点; 1.2V 由内部 LDO + PNP 提供
5. 板上无 ESD/TVS (MOV NC), 台架短线测试 OK, 车载线束 EMC 需另行评估