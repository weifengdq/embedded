# YT8010A (100BASE-T1 PHY) 寄存器与接口时序参考 —— 固件开发者版

> **来源**：Motorcomm **YT8010A Datasheet**, Rev **v1.10** (2022-11-23), 48 页
> **交叉参考**：**YT8010A 应用说明 V1.3** (2026-03-03), 55 页
> **页码标注**：[DS p.N] = 数据手册第 N 页（该文档页脚页码与 PDF 页序一致）；[AN §x / p.N] = 应用说明章节 / 印刷页码。
> **数值纪律**：所有位域、默认值、时序数字逐字取自原文；原文未出现的数值一律不写。由"位默认值"合并出的整寄存器值标注 **(推导)**。原文未定义的位标 "—"，不做猜测。
> **用途**：可直接照表写 MDIO/MDC 驱动（第 4、5 章）、配 MAC 时序（第 6、7 章）、写复位/中断/低功耗流程（第 8~11 章）；第 14 章是 RMII2 模式下 MCU 侧时钟方向与 ST-Link 调试建议。

---

## 页码索引（DS 文本提取版的 PAGE n 与本文 [DS p.n] 一一对应）

| DS 页 | 内容 | 本文对应章节 |
|------:|------|--------------|
| 8~9 | 概述 / 特性 | §1.1 |
| 10 | QFN36 引脚图 + 引脚类型缩写 | §2.1 |
| 11~13 | 引脚描述（pin1~36） | §2.1 |
| 13 | **Strapping 表（图片）** | §2.2 |
| 14~15 | 功能框图、MII/RMII/RGMII/管理接口、DAC/ADC/均衡器/回声消除 | §6.1 |
| 15~16 | 时钟恢复、Link Monitor、极性检测 | §11.1, §11.3 |
| 16 | **复位（200us）、PHY 地址（strap4+1）** | §8.1, §2.3 |
| 17~19 | XMII 接口：MII / RMII / RGMII / REMII，**RMII1/RMII2 时钟方向** | §6.1 |
| 20 | SQI 计算、Internal loopback | §5.5, §11.5, §11.6 |
| 21 | External / Remote loopback | §11.6 |
| 22 | Master-Slave、中断、Power saving | §11.2, §9, §10.1 |
| 23 | Sleep 模式、应用说明、INH 控制 | §10.1~10.3 |
| 24~26 | **Sleep 协商状态机（Figure 12~14）** | §10.5 |
| 27 | Remote wakeup；寄存器总览；**MII 0x00** | §10.4, §4.1 |
| 28 | MII 0x00 续、**0x01 / 0x02 / 0x03 / 0x0F** | §4.2~4.4 |
| 29 | MII 0x0F 续、**0x12 / 0x13** | §4.4~4.6 |
| 30 | MII 0x13 续、**0x16 / 0x17 / 0x1E** | §4.6~4.9 |
| 31 | MII 0x1F；扩展寄存器总览；**ext 0x1000** | §4.9, §5.2 |
| 32 | ext 0x1000 续、**0x1003 / 0x1004** | §5.2~5.4 |
| 33 | ext 0x1004 续、**0x1005 / 0x1006 / 0x1007 / 0x4000** | §5.4~5.8 |
| 34 | ext 0x4000 续、**0x4001 / 0x4002** | §5.8~5.10 |
| 35 | DC characteristics | §7.7 |
| 36 | 极限参数、推荐工作条件、晶体要求 | §7.6, §7.8 |
| 37 | 振荡器要求、RGMII timing w/o delay | §7.3, §7.6 |
| 38 | RGMII timing with internal delay | §7.4 |
| 39 | **MII 发送周期时序** | §7.1 |
| 40 | **MII 接收周期时序** | §7.2 |
| 41 | **RMII1 发送/接收时序** | §6.3 |
| 42 | **RMII2 发送/接收时序** | §6.4 |
| 43 | **MDC/MDIO 时序 + 上电时序图** | §7.5, §8.3 |
| 44 | 上电时序正文、功耗表 | §8.3, §10.2 |
| 45~48 | 机械/热阻/订货信息 | §7.9 |

## 0. 速查：这个 PHY 的 10 个关键事实

| # | 事实 | 依据 |
|---|------|------|
| 1 | 单对线 100BASE-T1 (IEEE 802.3bw)，全双工，仅 100 Mbps（无 10/1000M 链路） | [DS p.8, p.9] |
| 2 | 管理接口 = IEEE 802.3 Clause 22，MII 寄存器 0x00~0x1F；扩展寄存器经 0x1E/0x1F 间接访问 | [DS p.27] |
| 3 | PHY 地址 = Strapping[4] + 1（即 1 或 2）；**始终响应地址 0**；另有可配广播地址（默认 0x1F） | [DS p.16, p.17] |
| 4 | 支持 4 种 xMII：MII / RMII / RGMII / REMII，由 Strapping[2:0] 或 ext 0x4000[15:13] 选择 | [DS p.17~19, p.33] |
| 5 | RMII 的 REF_CLK 用的是 **TXC 引脚(31)**；RMII2 = PHY 输出 50 MHz，RMII1 = MAC 输出 50 MHz | [DS p.17, p.18] |
| 6 | 复位：RESET_N 低有效 >=200 us；上电/唤醒后必须硬复位；软复位 = MII 0x00 bit15（自清零） | [DS p.16] |
| 7 | 中断脚 = LED_N/INT_N(pin5)，开漏、低有效，默认是 LED 功能，需 ext 0x4001[14]=1 切到中断 | [DS p.22, p.34] |
| 8 | 中断状态寄存器 0x13 / 0x17 是 **读清**（读一次 INT_N 就回高、状态位清零） | [DS p.29, p.30] + [AN §5.5.2/5.5.3, p.25] |
| 9 | 休眠电流 <20 uA（典型 12 uA @TT/25°C，最大 15.3 uA @FF/125°C） | [DS p.23, p.44] |
| 10 | Master/Slave：Strapping[3]（上拉=Master / 下拉=Slave）或 ext 0x1000[9]，**改寄存器后必须软复位才生效** | [DS p.22, p.31] + [AN §5.3, p.23] |

---

## 1. 芯片概览

### 1.1 特性表 [DS p.9]

| 项目 | 内容 |
|------|------|
| 标准 | 100BASE-T1, IEEE 802.3bw；全双工；快速链路建立 (Rapid linkup time) |
| 线缆诊断 | 自动线缆检测 + 工作模式选择；车载线缆诊断 (Automotive Cable Diagnostics) |
| 主机接口 | MII / RMII / RGMII；RGMII/RMII/MII 可选 3.3 V 或 2.5 V 信号 |
| 管理接口 | MDC/MDIO，Clause 22 |
| 时钟 | 25 MHz 晶体或外部 25 MHz 时钟 |
| 802.1AS | 支持（SYNC_IO / SYNC_IN 引脚） |
| 唤醒 | Remote Wake-up，3.3 V 模拟域常供 |
| 低功耗 | standby / sleep 两种省电模式，支持本地唤醒 |
| 环回 | Internal / External / Remote loopback |
| 巨帧 | 最大 16 kB（[DS p.9] 写 "Jumbo frame supports up to 16 kB"；ext 0x4000[5] 描述为 "up to 18KB"，关闭时 4.5KB —— 两处数字不一致，见 §13） |
| ESD | MDI 引脚 6 kV HBM |
| 封装/温度 | QFN36 6x6mm；AEC-Q100 Grade 1，-40~125 °C |
| 供电 | VDD33 3.3 V 主电源；内置 LDO + 外置 PNP 产生 1.2 V (AVDDL/DVDDL)；OVDD 2.5/3.3 V IO |

### 1.2 电源引脚与电压域 [DS p.11~13, p.35~36]

| 引脚 | 名称 | 电压/作用 | 备注（固件/硬件要点） |
|------|------|-----------|------------------------|
| 2 | OVDD | 2.5 V 或 3.3 V，非 RGMII 数字 pad 电源 | 选 2.5 V 时 RESET/MDIO/LED 引脚**不耐 3.3 V** [DS p.11] |
| 21 | OVDD_RGMII | 2.5/3.3 V，RGMII/RMII/MII IO | 与 OVDD_RMII 内部短接 |
| 25 | OVDD_RMII | 同上 | 与 OVDD_RGMII 内部短接 |
| 8 | VDD33_MAIN | 3.3 V 主核 | |
| 11 | VDD33_DAC | 3.3 V DAC | |
| 15 | VDD33_AUX | 3.3 V 辅助域，**必须常电** | 睡眠时只有它和常电域工作 |
| 10 | AVDDL | 1.2 V 模拟 | 由内置 LDO（pin3/4 + 外置 PNP）产生 |
| 32 | DVDDL | 1.2 V 数字核 | |

---

## 2. 引脚定义与 Strapping

### 2.1 QFN36 引脚表 [DS p.11~13]

引脚类型缩写 [DS p.10~11]：I=输入，O=输出，I/O=双向，OD=开漏输出，OT=三态，B=偏置，PU=内部上拉，PD=内部下拉，SOR=复位时采样，CS=持续采样，ST=施密特触发，XT=晶振，D=数字，G=RGMII，A=模拟。

| Pin | 符号 | 类型 | 描述（原文要点） | 固件要点 |
|----:|------|------|------------------|----------|
| 1 | MDC | I, ST | 管理数据时钟，"Only need to be effect during mdio operation" | 仅 MDIO 事务期间翻转；空闲建议低 |
| 2 | OVDD | PWR, IO | 2.5/3.3 V 非 RGMII pad 电源；2.5 V 时 RESET/MDIO/LED 不 3.3 V 容忍 | 决定 MDIO/MDC/RESET_N 电平 |
| 3 | VCNTL | A | 内部误差放大器输出，接外置 PNP 基极 | 电源设计 |
| 4 | VSENSE | A | 外置 PNP 的 1.2 V 采样点 | 电源设计 |
| 5 | LED_N/INT_N | O, OD | LED/中断双功能，低有效 | 开漏，需板上上拉；默认 LED |
| 6 | XTAL_OUT | O/A | 25 MHz 晶振输出 | 用外部时钟时悬空 |
| 7 | XTAL_IN | I/A | 25 MHz 晶振输入 | |
| 8 | VDD33_MAIN | PWR, I | 3.3 V 主核 | |
| 9 | RBIAS | A | 偏置电阻，2.4 kΩ ±1% 到 GND | |
| 10 | AVDDL | PWR, I | 1.2 V 模拟 | |
| 11 | VDD33_DAC | PWR, I | 3.3 V DAC | |
| 12 | TRP | A | 收发差分对正端；内部 50 Ω 端接；电压驱动 DAC，无需中心抽头供电 | 接 CMC + 连接器 |
| 13 | TRN | A | 收发差分对负端 | |
| 14 | WAKE | I, PD | 高有效；sleep 中 low->high 唤醒 PHY | MCU 可控 |
| 15 | VDD33_AUX | PWR, I | 3.3 V 辅助域，**必须保持 3.3 V** | 常电 |
| 16 | INH | O | 控制外部 LDO：进 sleep 拉低关断，退出拉高使能 | 可接 MCU 电源使能 |
| 17 | EN | I, PD | 与 INH 配合，使能 sleep / 本地唤醒；**不用时必须外部 4.7 k 上拉** | MCU 可控（下降沿睡眠） |
| 18 | RX_DV / Strapping[4] | IO, PD | RMII 的 CRS_DV / MII 的 RX_DV；复位期间作 Strapping[4]（PHY 地址） | 复位期间是输入，不要被 MCU 驱动 |
| 19 | RXD[3] / Strapping[3] | IO, PD | MII RXD3（MSB）/ Strapping[3]（Master/Slave） | 同上 |
| 20 | RXD[2] / Strapping[2] | IO, PD | MII RXD2 / Strapping[2]（xMII 模式 bit2） | 同上 |
| 21 | OVDD_RGMII | PWR, I | 2.5/3.3 V，与 OVDD_RMII 内部短接 | |
| 22 | RXD[1] / Strapping[1] | IO, PD | RMII RXD1 / MII RXD1 / Strapping[1] | |
| 23 | RXD[0] / Strapping[0] | IO, PD | RMII RXD0 / MII RXD0（LSB）/ Strapping[0] | |
| 24 | RXC | IO, PU | 2.5M/25M 输出或输入；方向与频率由 MII 模式和链路模式决定 | **RMII 模式不用此脚** |
| 25 | OVDD_RMII | PWR, I | 2.5/3.3 V，与 OVDD_RGMII 内部短接 | |
| 26 | TX_EN | I, ST | 发送使能，高有效 | |
| 27 | TXD[3] | I, PD | 发送数据（MII MSB），随 TXC 输入 | RMII 模式不用 |
| 28 | TXD[2] | I, PD | 同上 | RMII 模式不用 |
| 29 | TXD[1] | I, PD | RMII TXD1 / MII TXD1 | |
| 30 | TXD[0] | I, PD | RMII TXD0 / MII TXD0（LSB） | |
| 31 | TXC | IO, PD | 发送时钟，2.5M/25M/50M 输出或输入；**RMII 中即 REF_CLK** | RMII2 时由 PHY 输出 50 MHz |
| 32 | DVDDL | PWR, I | 1.2 V 数字核 | |
| 33 | SYNC_IO | IO, PD | 802.1AS 帧同步脉冲输入/输出 | |
| 34 | SYNC_IN | I, ST | 802.1AS 帧同步输入 | |
| 35 | RESET_N | I, PU | 复位，低有效 | 内部上拉；建议 MCU GPIO 驱动 |
| 36 | MDIO | IO, PU | 管理数据双向，**在 MDC 上升沿被采样** | 需 1.5~4.7 k 上拉到 OVDD |

### 2.2 Strapping 引脚表 [DS p.13 表（原文为图片，已渲染核对）]

Strapping 只在 RESET_N 有效期间锁存 [DS p.16]。所有 strapping 脚内部为下拉 (PD)，因此**默认值全为 0**。

| Pin | 引脚名 | 类型 | Strapping 功能 | 取值 |
|----:|--------|------|----------------|------|
| 18 | RX_DV / Strapping[4] | IO, PD | PHY 地址配置 | **PHY_AD = Strapping[4] + 1'b1**（0 -> 地址1，1 -> 地址2） |
| 19 | RXD[3] / Strapping[3] | IO, PD | Master/Slave 配置 | **Pull high: Master；Pull low: Slave** |
| 20 | RXD[2] / Strapping[2] | IO, PD | xMII 模式配置（Strapping[2:0]） | 见下表 |
| 22 | RXD[1] / Strapping[1] | IO, PD | 同上 | |
| 23 | RXD[0] / Strapping[0] | IO, PD | 同上 | |

**Strapping[2:0] = xMII 模式** [DS p.13, p.18]（与 [AN Table 4, p.19] 一致）：

| Strapping[2:0] | 模式 | REF_CLK/TXC 方向 | 说明 |
|----------------|------|------------------|------|
| 3'b000 | **MII**（默认，因为内部 PD） | TXC/RXC 均为 PHY 输出 | 25 MHz（100M） |
| 3'b001 | **RMII2** | **PHY 输出** 50 MHz | MAC 侧 TXC 设为输入 |
| 3'b010 | **RMII1** | **MAC 输出** 50 MHz | MAC 侧 TXC 设为输出 |
| 3'b100 | REMII (Reverse MII) | TXC/RXC 为输入 | 两个 PHY 背靠背互连用 |
| 3'b110 | RGMII | 见 §6.1 | 仅 100 Mbps |
| 3'b111 | Scan mode (for internal test) | — | 量产/应用禁用 |
| 其它 | Reserved | — | 禁用 |

上电默认（全 0）= **MII 模式 + Slave + PHY 地址 1**。

硬件注意 [AN §4, p.21]：Strapping 脚（RXDV、RXD[3:0]）的上拉必须上拉到 **OVDD_RGMII / OVDD_RMII**，**不要用 OVDD**（睡眠时 OVDD 可能断电，会把 strapping 拉错并且漏电）。

### 2.3 PHY 地址规则 [DS p.16, p.17]

| 地址 | 来源 | 默认 | 说明 |
|------|------|------|------|
| 0 | 固定 | 总是响应 | "YT8010A always responses to phy address 0" |
| 1 或 2 | Strapping[4] + 1 | 1（strap4=0） | 主用地址 |
| 广播地址 | 扩展寄存器 **0x0000[4:0]**（使能位 [5]） | 0x1F（5'b11111），使能位默认 1 | 详见 §5.1 |

> **驱动探测策略**：先读地址 0（一定应答），再读 strap4+1（1 或 2），最后可试广播地址（默认 31）。0x02/0x03 的 ID 值见 §4.3，注意 ID1 复位值是 0（不能当"探测失败"）。

---

## 3. 管理接口与寄存器访问协议

### 3.1 Clause 22 帧格式 [AN §2.1.1, p.10；DS p.27]

| 帧 | PRE | ST | OP | PHYAD | REGAD | TA | DATA | IDLE |
|----|-----|----|----|-------|-------|----|------|------|
| 读 | 32 x 1 | 01 | **10** | PHYAD[4:0] | REGAD[4:0] | Z0 | 16 bit | Z |
| 写 | 32 x 1 | 01 | **01** | PHYAD[4:0] | REGAD[4:0] | 10 | 16 bit | Z |

- MDC 由 MAC 产生；MDIO 数据在 **MDC 上升沿**被 PHY 采样 [DS p.13 pin36]。
- 读帧的 TA 段由 MAC 释放总线、PHY 回 Z0；随后 16 bit 由 PHY 驱动。

### 3.2 扩展寄存器访问（间接）[AN §2.1.2, p.10；DS p.30~31]

MII 寄存器只有 32 个，扩展寄存器通过 **0x1E（地址偏移）/ 0x1F（数据）** 间接访问：

```
u16 ext_read (u8 phy, u16 addr) {          // 例: 读 ext 0x1000
    mii_write(phy, 0x1E, addr);            // 1) 写扩展寄存器地址
    return    mii_read (phy, 0x1F);        // 2) 读数据
}
void ext_write(u8 phy, u16 addr, u16 v) {  // 例: 写 ext 0x1000 = 0x3456
    mii_write(phy, 0x1E, addr);
    mii_write(phy, 0x1F, v);
}
```

**固件硬性要求**：
1. 0x1E/0x1F 是**共享指针**，ext_read/ext_write 不是原子操作 —— 多任务/中断里访问必须加互斥锁，否则指针会被改错（读到别的寄存器数据）。
2. 不要依赖"地址自增"：每次访问都要重写 0x1E。
3. 位域改写要**读-改-写**（[AN §2.3, p.17] 明确要求保留其它位）。
4. **MII 寄存器 0x1D 在 DS 中没有任何定义/表格**（不要照搬其它 PHY 的 0x1D 用法）；AN 中 Clause 45 MMD 访问用的是 mii_reg 0x0D/0x0E [AN p.11~12]。
5. MMD（Clause 45）在本 DS 中完全未定义，如需 PTP/1588 相关 MMD 寄存器请以 Motorcomm 其它文档为准。

### 3.3 寄存器访问类型缩写

DS 未给出图例（[DS p.10~11] 只定义了引脚类型），下表按业内惯例 + [AN §5.5.2, p.25] 的"读取后自动清零"描述解释：

| 缩写 | 含义 |
|------|------|
| RO | 只读 |
| RW | 读写 |
| RC | **读清**：读操作后该位自动清 0 |
| LH | latch-high：事件置 1 后锁存，直到被读取/清除 |
| LL | latch-low：事件置 0 后锁存，直到被读取 |
| SC | self-clear：写 1 后由硬件自动清零（如 0x00 bit15） |
| SWC | software clear：软件清除（读-改-写写 0） |

> 组合标注（如 RO/RC/SWC、RO LH RC SWC）= 可读 + 读清 + 可软件清 + 锁存。含义在原文中未逐条说明，驱动里按"读一次即清"处理最安全。

---

## 4. Clause 22 MII 寄存器（地址 0x00 ~ 0x1F）

### 4.0 总表

复位值列 = 用下表各"默认"位值合并出的整寄存器值（**(推导)**；未定义位按 0 计，实际读回值不要依赖未定义位）。

| 地址 | 名称 | 复位值 | 已定义位 | 用途 |
|------|------|--------|----------|------|
| 0x00 | Basic Control (BMCR) | **0x3140** (推导) | 15,14,13,12,11,10,9,8,7,6,5:0 | 软复位 / 环回 / 掉电 / 隔离 |
| 0x01 | Basic Status (BMSR) | **0x0000** (推导，仅 bit2:1 定义) | 2,1 | 链路状态 / jabber |
| 0x02 | PHY ID 1 | **0x0000** | 15:0 | OUI bit[18:3] |
| 0x03 | PHY ID 2 | **0x0309** (推导) | 15:10, 9:4, 3:0 | OUI bit[24:19] / 型号 / 版本 |
| 0x0F | Extended Status | **0x0080** (推导) | 15,14,13,12, 11:8, 7, 6, 5:0 | 能力（100BASE-T1） |
| 0x12 | Interrupt Mask | **0x0000** | 11,10,9,8,7,0 | link/1588/jabber 中断使能 |
| 0x13 | Interrupt Status | **0x0000** | 11,10,9,8,7,0 | 读清的状态 |
| 0x16 | Interrupt Mask (车规) | **0x0000** | 15:9, 7,6,5,4,3,2,1 | sleep/wake/training 中断使能 |
| 0x17 | Interrupt Status (车规) | **0x0000** | 7,6,5,4,3,2,1 | 读清的状态 |
| 0x1E | Debug Addr Offset | **0x0000** | 15:0 | 扩展寄存器地址指针 |
| 0x1F | Debug Data | **0x0000** | 15:0 | 扩展寄存器数据 |

### 4.1 MII 0x00 —— Basic Control Register [DS p.27~28]

地址 0x00，复位值 **0x3140**（推导），混合读写。

| 位 | 符号 | 访问 | 默认 | 描述（原文） | 固件要点 |
|----|------|------|------|--------------|----------|
| 15 | Reset | RW SC | 1'b0 | PHY 软件复位。写 1 立即复位；完成后自动清零。0=正常，1=复位 | 写 1 后必须轮询到读回 0 再继续；复位期间 REF_CLK 可能停（见 §14） |
| 14 | Loopback | RW SWC | 1'b0 | Internal loopback 控制：0 关，1 开 | 100BASE-T1 下为 PCS 数字回环 [DS p.20] |
| 13 | Reserved | RO | **1'b1** | Reserved | 读回恒 1 —— 整寄存器复位值因此是 0x3140 而不是 0x1140 |
| 12 | Reserved | RO | 1'b1 | Reserved | 读回恒 1 |
| 11 | Power_down | RW SWC | 1'b0 | 1=Power down；0=正常 | 置 1 进 standby（见 §10.1） |
| 10 | Isolate | RW SWC | 1'b0 | 将 PHY 与 MII/GMII/RGMII 隔离：不响应 TXD/TX_CTL，RXD/RX_CTL 高阻。0=正常，1=隔离 | 兼容性测试用 |
| 9 | Reserved | RO | 1'b0 | Reserved | |
| 8 | Reserved | RO | 1'b1 | Reserved | |
| 7 | Reserved | RO | 1'b0 | Reserved | |
| 6 | Reserved | RO | 1'b1 | Reserved | |
| 5:0 | Reserved | RO | 5'b0 | Reserved | 标准 BMCR 的 bit5..0（autoneg/duplex/speed 等）**在本芯片无效** |

> 注意：**没有自协商**（100BASE-T1 无 autoneg），不要按标准 BMCR 去置 bit 9/12/13 做速率选择。

### 4.2 MII 0x01 —— Basic Status Register [DS p.28]

地址 0x01，复位值 **0x0000**（推导；**仅 bit2、bit1 有定义，bit15:3 在原文档中未定义**）。

| 位 | 符号 | 访问 | 默认 | 描述（原文） | 固件要点 |
|----|------|------|------|--------------|----------|
| 2 | Link_Status | RO **LL** SWC | 1'b0 | 0=Link down，1=Link up | **查链路状态的主寄存器**；LL=link down 会被锁存，读后更新（按 IEEE 惯例） |
| 1 | Jabber_Detect | RO RC LH SWC | 1'b0 | 10Baset1 jabber detected：0=无，1=检测到 jabber | 读清 |
| 15:3 | — | — | — | 原文档未给出定义 | 不要用 bit5(autoneg able) 之类标准位判断能力；能力请看 0x0F |

> 轮询链路的标准写法：while (!(mii_read(0x01) & 0x0004)) { ... }，建议加超时（链路建立时间见 §11.4）。

### 4.3 MII 0x02 / 0x03 —— PHY Identification [DS p.28]

**0x02（PHY ID1）**：地址 0x02，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:0 | Phy_Id | RO | 16'b0 | Organizationally Unique Identifier 的 bit[18:3] |

> 原文默认值就是 **16'b0**（即读回 0x0000）。**不能用"ID1 非 0"来判定 PHY 存在**，也不要期望读到 Motorcomm 的 OUI 高 16 位。

**0x03（PHY ID2）**：地址 0x03，复位值 **0x0309**（推导）。

| 位 | 符号 | 访问 | 默认 | 描述 | 固件要点 |
|----|------|------|------|------|----------|
| 15:10 | Phy_Id | RO | 6'b0 | OUI bit[24:19] | |
| 9:4 | Type_No | RO | 6'h30 | "For motor phy, 30" | 型号字段 = 0x30 |
| 3:0 | Revision_No | RO | 4'h9 | 4 bit 厂商版本号 | 例 0x9 |

> 判别式建议：id2 = mii_read(0x03)，型号取 (id2 >> 4) & 0x3F，期望 **0x30**；版本取 id2 & 0x0F。整值期望 **0x0309**（推导）。

### 4.4 MII 0x0F —— Extended Status Register [DS p.28~29]

地址 0x0F，复位值 **0x0080**（推导）。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15 | 1000Base-X_Fd | RO | 1'b0 | 不支持 1000BASE-X 全双工 |
| 14 | 1000Base-X_Hd | RO | 1'b0 | 不支持 1000BASE-X 半双工 |
| 13 | 1000Base-T_Fd | RO | 1'b0 | 不支持 1000BASE-T 全双工 |
| 12 | 1000Base-T_Hd | RO | 1'b0 | 不支持 1000BASE-T 半双工 |
| 11:8 | Reserved | RO | **1'b0**（原文如此，4 位字段写了 1 位宽默认值，见 §13） | Reserved |
| 7 | 100Base-T1 | RO | **1'b1** | PHY 支持 100BASE-T1 |
| 6 | 1000Base-T1 | RO | 1'b0 | 不支持 1000BASE-T1 |
| 5:0 | Reserved | RO | 6'b0 | Reserved |

### 4.5 MII 0x12 —— Interrupt Mask Register（通用中断）[DS p.29]

地址 0x12，复位值 **0x0000**。1 = 使能中断，0 = 屏蔽。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 11 | Link_Failed_int_mask | RW | 1'b0 | 1=使能，0=屏蔽 |
| 10 | Link_Succeed_int_mask | RW | 1'b0 | 同上 |
| 9 | IEEE1588_Misc_int_mask | RW | 1'b0 | 同上 |
| 8 | IEEE1588_Rx PTP_message_int_mask | RW | 1'b0 | 同上 |
| 7 | IEEE1588_Tx PTP_message_int_mask | RW | 1'b0 | 同上 |
| 0 | Jabber_Happened_int_mask | RW | 1'b0 | 同上 |
| 15:12, 6:1 | — | — | — | **原文档未定义**（bit6:1 空档，注意不是标准 PHY 的中断位布局） |

### 4.6 MII 0x13 —— Interrupt Status Register（通用中断）[DS p.29~30]

地址 0x13，复位值 **0x0000**，位定义与 0x12 一一对应，**RO RC（读清）**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 11 | Link_Failed_INT | RO RC | 1'b0 | 1=发生 link down；0=无 |
| 10 | Link_Succeed_INT | RO RC | 1'b0 | 1=发生 link up；0=无 |
| 9 | IEEE1588_Misc_INT | RO RC | 1'b0 | 1=1588 模块 MISC 中断发生 |
| 8 | IEEE1588_Rx_PTP_message_INT | RO RC | 1'b0 | 1=收到 1588 报文 |
| 7 | IEEE1588_Tx PTP message INT | RO RC | 1'b0 | 1=发出 1588 报文 |
| 0 | Jabber_Happened_INT | RO RC | 1'b0 | 1=发生 jabber |

> **读一次就清**，且会让 INT_N 回高 [AN §5.5.2, p.25]。ISR 里读一次并转存到 RAM，不要在中断里反复读。

### 4.7 MII 0x16 —— Interrupt Mask Register（车规/sleep-wake 事件）[DS p.30]

地址 0x16，复位值 **0x0000**。1 = 使能。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:9 | Reserved | RO | 7'b0 | "Always 0" |
| 7 | Link_status_change_int_mask | RW | 1'b0 | 1=使能，0=屏蔽 |
| 6 | Loc_rcvr_status_change_int_mask | RW | 1'b0 | 同上 |
| 5 | Rem_rcvr_status_change_int_mask | RW | 1'b0 | 同上 |
| 4 | Training_failed_int_mask | RW | 1'b0 | 同上 |
| 3 | LPS_recv_int_mask | RW | 1'b0 | 同上（收到低功耗睡眠请求） |
| 2 | Wake_recv_int_mask | RW | 1'b0 | 同上（收到远程唤醒） |
| 1 | Sleep_fail_int_mask | RW | 1'b0 | 同上 |
| 8, 0 | — | — | — | 原文档未列出（[AN Table 13, p.26] 把 15:8 统一写为 reserved，默认 0，无实质差别） |

### 4.8 MII 0x17 —— Interrupt Status Register（车规/sleep-wake 事件）[DS p.30]

地址 0x17，复位值 **0x0000**，全部 **RO RC（读清）**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 7 | Link_status_change_int | RO RC | 1'b0 | 链路状态发生变化 |
| 6 | Loc_rcvr_status_change_int | RO RC | 1'b0 | 本地接收状态变化 |
| 5 | Rem_rcvr_status_change_int | RO RC | 1'b0 | 远端接收状态变化 |
| 4 | Training_failed_int | RO RC | 1'b0 | 训练失败 |
| 3 | LPS_recv_int | RO RC | 1'b0 | 收到 LPS（低功耗睡眠请求） |
| 2 | Wake_recv_int | RO RC | 1'b0 | 收到远程唤醒请求（WUP） |
| 1 | Sleep_fail_int | RO RC | 1'b0 | 睡眠协商失败 |

> 原文这 7 位的 Description 栏为空，含义取自 [AN Table 14, p.26]。**读 0x17 会清状态并让 INT_N 回高** [AN §5.5.3, p.26]。

### 4.9 MII 0x1E / 0x1F —— 扩展寄存器指针与数据 [DS p.30~31]

**0x1E**：地址 0x1E，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:0 | Extended_Register_Address_Offset | RW | 16'h0 | 将要读/写的扩展寄存器地址偏移 |

**0x1F**：地址 0x1F，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:0 | Extended_Register_Datas | RW | 16'b0 | 写入由 0x1E 指明的扩展寄存器的数据，或从该寄存器读出的数据 |

---

## 5. 扩展寄存器（经 0x1E/0x1F 访问）

### 5.0 总表

| 扩展地址 | 名称 | 复位值 | 用途 |
|----------|------|--------|------|
| 0x0000 | 广播 PHY 地址 | **0x003F** (推导) | 广播地址 + 使能（DS 只有正文描述，无正式位表） |
| 0x1000 | basic auto100 Control1 | **0x8088** (推导) | link 使能 / 发送禁止 / 测试模式 / Master-Slave / 极性检测 |
| 0x1003 | basic auto100 Status1 | 0x0000 | 符号错误计数 |
| 0x1004 | auto100 Status2 | 0x0000 | 接收/扰码/极性/链路失败计数/SSD/ESD 错误 |
| 0x1005 | auto100 Status3 | 0x0000 | MSE（链路质量）-> 可换算 SQI |
| 0x1006 | auto100 Status4 | 0x0000 | 本地/远端接收器异常次数 |
| 0x1007 | auto100 low power control | **0x005A** (推导) | 唤醒/睡眠请求、直接进睡眠、阈值 |
| 0x4000 | extended combo control1 | 0x0000 | **xMII 模式选择** / 外部回环 / 远端回环 / 巨帧 |
| 0x4001 | extended pad control | **0x30EF** (推导) | INT_N/LED 选择 + 各引脚驱动强度 |
| 0x4002 | extended clock delay control | **0x00AA** (推导) | MII/RGMII 时钟延迟选择 |

### 5.1 扩展 0x0000 —— 广播 PHY 地址 [DS p.17（仅正文描述，无正式表）]

原文："Bit[4:0] of extended register (address 0x0) is broadcast phy address and its default value is 5'b11111. Bit[5] of extended register (address 0x0) is enable control for broadcast phy address and its default value is 1'b1."

| 位 | 符号 | 访问 | 默认 | 描述 | 说明 |
|----|------|------|------|------|------|
| 15:6 | — | — | — | 原文档未定义 | |
| 5 | broadcast_en | RW（推定） | 1'b1 | 广播 PHY 地址使能 | 置 0 可关掉广播响应，避免地址冲突 |
| 4:0 | broadcast_addr | RW（推定） | 5'b11111 (0x1F) | 广播 PHY 地址 | 与主地址(1/2)并存 |

> 复位值 0x003F 为推导。访问属性原文未标注，按配置寄存器推定为 RW —— 写入前建议先读回确认，或直接使用默认值。

### 5.2 扩展 0x1000 —— basic auto100 Control1 [DS p.31~32]

地址 0x1000，复位值 **0x8088**（推导，仅按已定义位）。

| 位 | 符号 | 访问 | 默认 | 描述（原文） | 固件要点 |
|----|------|------|------|--------------|----------|
| 15 | Link_control | RW | **1'b1** | Link control：0=disable，1=enable | 置 0 可强制断链（远端唤醒时要用，见 §10.4） |
| 14 | Transmit_Disable | RW | 1'b0 | 1'b0=正常，1'b1=禁止发送 | |
| 13 | Test_Mode_En | RW | 1'b0 | 测试模式总开关：0=关，1=开 | 量产禁用 |
| 12:10 | Test_Mode | RW | 3'b000 | 000=无；001=test 1；010=test 2；100=test 4；101=test 5；其它保留 | 与 [13] 配合 |
| 9 | Pma_Config | RW | **1'b0** | PHY Master/Slave 配置：**0=Slave，1=Master** | **改完必须软复位（0x00[15]）才生效** [AN §5.3, p.23] |
| 8 | — | — | — | 原文档未定义 | |
| 7 | Scrambler_Sync_Err_En | RW | **1'b1** | 使能扰码同步错误计算：0=disable data upload，1=enable data upload | AN 初始化建议写 0 以优化 link up 时间 [AN §3, p.17] |
| 6 | Uldata_rloopback | RW | 1'b0 | 远端回环时仍上传数据：0=禁止，1=使能 | |
| 5 | — | — | — | 原文档未定义 | |
| 4 | Super_Isolate | RW | 1'b0 | 与 MII/RMII/RGMII/REMII 全隔离：0=正常，1=隔离 | 比 0x00[10] 更彻底 |
| 3 | Polar_Det_En | RW | **1'b1** | slave 模式下线序极性检测：0=关，1=开 | |
| 2:0 | — | — | — | 原文档未定义 | |

### 5.3 扩展 0x1003 —— basic auto100 Status1（符号错误计数）[DS p.32]

地址 0x1003，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:0 | Sym_Err_Cnt | RO/RC/SWC | 16'b0 | 收到非法码符号（含 idle 符号）时 +1；一帧内多于 1 个错误也只 +1 |

> **读清**：想统计错误率必须周期性读并累加。

### 5.4 扩展 0x1004 —— auto100 Status2（链路诊断核心）[DS p.32~33]

地址 0x1004，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述（原文） | 固件要点 |
|----|------|------|------|--------------|----------|
| 15 | Loc_Rcvr_Status | RO SWC | 1'b0 | 本地接收状态：0=down，1=ok | 与 0x01[2] 配合判断链路 |
| 14 | Rem_Rcvr_Status | RO SWC | 1'b0 | （原文 Description 写作 "Local receiving status"，实为远端）0=remote down，1=remote ok | |
| 13 | Scr_Locked | RO SWC | 1'b0 | 本地扰码器锁定：0=未锁，1=已锁 | 未锁 -> 对端训练未完成/线缆问题 |
| 12 | Polarity_inv | RO SWC | 1'b0 | 极性反转：0=未检测到，1=检测到（自动纠正） | |
| 11 | Interleave_Detect | RO SWC | 1'b0 | 接收三进制符号交织顺序：0=TAn,TBn；1=TBn,TAn | 诊断用 |
| 10:6 | Linkfail_Cnt | RO RC SWC | 5'b0 | 链路失败次数（**读清**） | link 稳定性统计 |
| 5 | Ssd_Err | RO LH RC SWC | 1'b0 | SSD 错误状态 | 锁存，读清 |
| 4 | Esd_Err | RO LH RC SWC | 1'b0 | ESD 错误状态 | 锁存，读清 |
| 3 | Receive_Err | RO LH RC SWC | 1'b0 | 接收错误状态 | 锁存，读清 |
| 2 | Transmit_Err | RO LH RC SWC | 1'b0 | 发送错误状态 | 锁存，读清 |
| 1 | Scr_Locked_Err | RO LH RC SWC | 1'b0 | 扰码器失锁 | 锁存，读清 |
| 0 | Sym_Err | RO LH RC SWC | 1'b0 | 符号错误 | 锁存，读清 |

### 5.5 扩展 0x1005 —— auto100 Status3（MSE / 链路质量）[DS p.33]

地址 0x1005，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15 | Reserved | RO | 1'b0 | Reserved |
| 14:0 | Mse | RO SWC | 1'b0（原文如此，15 位字段写了 1 位宽默认值） | mse 值，用于指示链路质量 |

**SQI 换算流程** [DS p.20, §5.4]：

| 步骤 | 做法 |
|------|------|
| a | 读 mse = ext_read(0x1005) & 0x7FFF（bit14:0） |
| b | SNR = 10 * log10( 32768 / (3 * mse) ) |
| c | 连续读 200 次取平均 A = avg(SNR) |
| d | 分级：A>25 -> SQI=5；23<A<25 -> 4；21<A<23 -> 3；19<A<21 -> 2；17<A<19 -> 1；A<17 -> 0 |

> 注意：mse 为 0 时上述公式除零 —— 先判 mse==0（多为链路未建立）。AN 提示 MSE/SQI 是瞬时值，必须在 link up 之后读。

### 5.6 扩展 0x1006 —— auto100 Status4 [DS p.33]

地址 0x1006，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:8 | Loc_Rcvr_cnt | RO RC SWC | 8'b0 | 本地接收器 not OK 的次数（读清） |
| 7:0 | Rem_Rcvr_cnt | RO RC SWC | 8'b0 | 远端接收器 not OK 的次数（读清） |

### 5.7 扩展 0x1007 —— auto100 low power control [DS p.33]

地址 0x1007，复位值 **0x005A**（推导）。

| 位 | 符号 | 访问 | 默认 | 描述 | 固件要点 |
|----|------|------|------|------|----------|
| 15 | Loc_Wake_Req | RW SC | 1'b0 | 向 link partner 发送 WUP 或唤醒命令 | 见 §10.4 |
| 14 | Loc_Sleep_Req | RW SC | 1'b0 | 启动 LP（低功耗）握手 | 发起 sleep 协商 |
| 13 | Loc_Sleep_Abort | RW SC | 1'b0 | 中止 LP 握手 | 拒绝睡眠请求 |
| 12 | Sleep_Mode_En | RW | 1'b0 | 直接进 sleep | 第二种进睡眠方式 |
| 11 | En_Sleep_cap | RW | 1'b0 | 旁路 LP 握手流程（声明具备 sleep 能力） | AN: 双方都配 [AN §8, p.41] |
| 10 | Bypass_Power_Control | RW | 1'b0 | 旁路整个电源控制管理 | 慎用 |
| 9:4 | Lps_recv_th | RW | **6'd5** | LPS 命令接收门限 | |
| 3:0 | Wake_recv_th | RW | **4'd10** | Wake 命令接收门限 | |

### 5.8 扩展 0x4000 —— extended combo control1（模式选择）[DS p.33~34]

地址 0x4000，复位值 **0x0000**。

| 位 | 符号 | 访问 | 默认 | 描述 | 固件要点 |
|----|------|------|------|------|----------|
| 15:13 | MII_mode | RW | 3'b000 | xMII 模式：**3'b000=MII；3'b010=RMII1（refclk input）；3'b001=RMII2（refclk output）；3'b110=RGMII；3'b100=REMII**；其它保留 | 改完需软复位 [AN §5.1, p.21]；优先用 strapping |
| 12 | External_Loopback | RW | 1'b0 | 外部回环：0=关，1=开 | 需 Master 模式 [AN p.23] |
| 11 | Remote_Loopback | RW | 1'b0 | 远端回环：0=关，1=开 | |
| 10:6 | Reserved | RW | 5'b0 | Reserved | 写时保持 |
| 5 | Jumbo_Enable | RW | 1'b0 | 巨帧接收：0=关（最大 4.5KB），1=开（最大 **18KB**） | 与 [DS p.9] "16 kB" 说法不一致，取 18KB |
| 4:0 | Reserved | RW | 5'b0 | Reserved | |

> **易错点**：RMII1 与 RMII2 的编码是 **010 / 001**（RMII2 编码比 RMII1 小）。与 strapping 表一致，但和"1 在前"的直觉相反。

### 5.9 扩展 0x4001 —— extended pad control [DS p.34]

地址 0x4001，复位值 **0x30EF**（推导）。

| 位 | 符号 | 访问 | 默认 | 描述 | 固件要点 |
|----|------|------|------|------|----------|
| 15 | Reserved | RO | 1'b0 | Reserved | |
| 14 | Int_led_sel | RW | 1'b0 | 1=中断功能，0=LED 功能 | **要用中断必须置 1** [AN §5.5.1, p.24] |
| 13:12 | Xmii_dr_rgmii | RW | 2'b11 | RGMII pad 驱动强度 | |
| 11:8 | Reserved | RO | 4'b0 | Reserved | |
| 7:6 | Int_N_Led_Dr | RW | 2'b11 | INT_N/LED 引脚驱动强度 | 开漏输出，强度不影响上拉 |
| 5:4 | Xmii_Dr | RW | **2'b10** | xMII 接口驱动强度 | EMI 调试用（降低驱动强度） |
| 3:2 | Mdio_Dr | RW | 2'b11 | MDIO 引脚驱动强度 | |
| 1:0 | Sync_Io_Dr | RW | 2'b11 | SYNC_IO 引脚驱动强度 | |

### 5.10 扩展 0x4002 —— extended clock delay control [DS p.34]

地址 0x4002，复位值 **0x00AA**（推导）。

| 位 | 符号 | 访问 | 默认 | 描述 |
|----|------|------|------|------|
| 15:12 | Mii_Rxc_Delay_Sel | RW | 4'd0 | RXC 输出延迟选择 |
| 11:8 | Mii_Txc_Delay_Sel | RW | 4'd0 | TXC 输入延迟选择 |
| 7:4 | Rgmii_Rxc_Delay_Sel | RW | 4'd10 | RXC 输出延迟选择 |
| 3:0 | Rgmii_Txc_Delay_Sel | RW | 4'd10 | TXC 输入延迟选择 |

> 用 RMII 时这几个字段无关（RMII 走 TXC 作 REF_CLK，不走 MII 的延迟单元）；用 MII/RGMII 且时序余量不足时再调。

## 6. xMII 接口模式与 RMII1 / RMII2

### 6.1 四种接口模式对比 [DS p.17~19]

| 模式 | 选择值（strap[2:0] / ext0x4000[15:13]） | 数据位宽 | 时钟频率 | TXC 方向 | RXC 方向 | REF_CLK 来源 | 备注 |
|------|------------------------------------------|----------|----------|----------|----------|--------------|------|
| **MII** | 000 / 000 | TXD[3:0] + TX_EN，RXD[3:0] + RX_DV | 100M: 25 MHz；10M: 2.5 MHz | PHY 输出 | PHY 输出 | — | YT8010A 省略 TX_ER/RX_ER/CRS/COL [DS p.17] |
| **RMII1** | 010 / 010 | TXD[1:0] + TX_EN，RXD[1:0] + CRS_DV | 50 MHz | **MAC 输出**（REF_CLK 由 MAC 提供） | 不用 | MAC | "MAC should be set to TXC output" [DS p.18] |
| **RMII2** | 001 / 001 | 同上 | 50 MHz | **PHY 输出**（REF_CLK 由 PHY 提供） | 不用 | PHY | "MAC should be set to TXC input" [DS p.18] |
| **RGMII** | 110 / 110 | TXD[3:0]+TX_CTL，RXD[3:0]+RX_CTL（双沿） | 100M: 25 MHz | 依 RGMII 规范由 MAC 驱动 | 依 RGMII 规范由 PHY 驱动 | — | DS 正文未明示方向，仅给时序表（§7.3/7.4） |
| **REMII** | 100 / 100 | 同 MII | 25 MHz | **输入**（反向） | **输入** | — | "tx clock and rx clock are input"，两个 PHY 背靠背 [DS p.19] |

RMII 的 7 根信号 [DS p.17]：**REF_CLK（=TXC/pin31）、TX_EN、TXD[1:0]、RX_DV(=CRS_DV)、RXD[1:0]**。
原文："In YT8010/YT8050, we use TXC as REF_CLK. For 100M application, REF_CLK is 50MHz" [DS p.17]。
10M 时 REF_CLK 仍是 50 MHz，数据在 20 ns 周期内重复 10 次 [DS p.18]（本 PHY 只跑 100BASE-T1，无 10M 链路）。

### 6.2 RMII 引脚对接表（PHY 侧固定，MCU 侧按型号 AF 表核对）

| RMII 信号 | PHY 引脚 | PHY 符号 | 方向（相对 PHY） | 说明 |
|-----------|---------:|----------|------------------|------|
| REF_CLK | 31 | TXC | RMII1 输入 / RMII2 输出 | 50 MHz；接 MCU 的 ETH_REF_CLK |
| TX_EN | 26 | TX_EN | 输入 | |
| TXD0 | 30 | TXD[0] | 输入 | |
| TXD1 | 29 | TXD[1] | 输入 | |
| CRS_DV | 18 | RX_DV | 输出（复位期间是 strapping 输入） | 兼 Strapping[4] |
| RXD0 | 23 | RXD[0] | 输出（复位期间 strapping） | 兼 Strapping[0] |
| RXD1 | 22 | RXD[1] | 输出（复位期间 strapping） | 兼 Strapping[1] |
| MDC | 1 | MDC | 输入 | |
| MDIO | 36 | MDIO | 双向 | |
| （RXC） | 24 | RXC | — | **RMII 模式不使用** |

### 6.3 RMII1 时序 [DS p.41]

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| REFCLK Frequency | 参考时钟频率 | — | 50 | — | MHz |
| REFCLK Duty Cycle | 参考时钟占空比 | 35 | — | 65 | % |
| T_ipsu_tx_rmii | TXD[1:0]/TXEN 相对 REFCLK 的 **setup** 时间 | **4** | — | — | ns |
| T_iphd_tx_rmii | TXD[1:0]/TXEN 相对 REFCLK 的 **hold** 时间 | **2** | — | — | ns |
| T_ophd_rx_rmii | RXD[1:0]/CRS_DV/RXER 相对 REFCLK 的**输出延迟** | **6** | — | **12** | ns |

### 6.4 RMII2 时序 [DS p.42]

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| REFCLK Frequency | 参考时钟频率 | — | 50 | — | MHz |
| REFCLK Duty Cycle | 参考时钟占空比 | 35 | — | 65 | % |
| T_ipsu_tx_rmii | TXD[1:0]/TXEN 相对 REFCLK 的 **setup** 时间 | **4** | — | — | ns |
| T_iphd_tx_rmii | TXD[1:0]/TXEN 相对 REFCLK 的 **hold** 时间 | **2** | — | — | ns |
| T_ophd_rx_rmii | RXD[1:0]/CRS_DV/RXER 相对 REFCLK 的**输出延迟** | **0** | — | **3** | ns |

**两表唯一差别**：T_ophd_rx_rmii —— RMII1 是 **6~12 ns**（PHY 跟着 MAC 给的时钟走），RMII2 是 **0~3 ns**（PHY 用自己的时钟，延迟很小）。

**采样关系（推导，供 MAC 侧时序核算）**：两种模式下 PHY 都在 REFCLK 边沿之后才改变 RXD/CRS_DV，因此 MAC 实际上是在**下一个 REFCLK 沿**采样上一个沿发出的数据：

| 模式 | setup 裕量（20 ns - 输出延迟 max） | hold 裕量（输出延迟 min） |
|------|-----------------------------------|---------------------------|
| RMII1 | ~ 20 - 12 = **8 ns** | ~ **6 ns** |
| RMII2 | ~ 20 - 3 = **17 ns** | ~ **0 ns**（MCU 侧 REFCLK 走线延迟会把这 0 ns 变成正的保持裕量） |

> 结论：RMII2 的 setup 裕量最大，但 hold 裕量只有 0~3 ns，**必须保证 REFCLK 与 RXD 走线等长/短**，且 MCU 侧不要额外加 RX 采样延迟/反相时钟。详见 §14。

---

## 7. 时序与 AC/DC 参数

### 7.1 MII 发送周期 [DS p.39]

| 符号 | 描述 | 100M Min | 100M Typ | 100M Max | 10M Min | 10M Typ | 10M Max | 单位 |
|------|------|------|------|------|------|------|------|------|
| t1 | TXCLK 高脉宽 | 14 | 20 | 26 | 140 | 200 | 260 | ns |
| t2 | TXCLK 低脉宽 | 14 | 20 | 26 | 140 | 200 | 260 | ns |
| t3 | TXCLK 周期 | — | 40 | — | — | 400 | — | ns |
| t4 | TXEN、TXD[0:3] 相对 TXCLK 上升沿的 setup | **10** | — | — | **5** | — | — | ns |
| t5 | TXEN、TXD[0:3] 相对 TXCLK 上升沿的 hold | **0** | — | — | **0** | — | — | ns |
| t6 | TXEN 采样到 CRS 拉高 | — | — | 40 | — | — | 400 | ns |
| t7 | TXEN 采样到 CRS 拉低 | — | — | 160 | — | — | 2000 | ns |

### 7.2 MII 接收周期 [DS p.40]

| 符号 | 描述 | 100M Min | 100M Typ | 100M Max | 10M Min | 10M Typ | 10M Max | 单位 |
|------|------|------|------|------|------|------|------|------|
| t1 | RXCLK 高脉宽 | 14 | 20 | 26 | 140 | 200 | 260 | ns |
| t2 | RXCLK 低脉宽 | 14 | 20 | 26 | 140 | 200 | 260 | ns |
| t3 | RXCLK 周期 | — | 40 | — | — | 400 | — | ns |
| t4 | RXER、RX_DV、RXD[0:3] 相对 RXCLK 上升沿 setup | **10** | — | — | **10** | — | — | ns |
| t5 | RXER、RX_DV、RXD[0:3] 相对 RXCLK 上升沿 hold | **10** | — | — | **10** | — | — | ns |
| t6 | 收到帧到 CRS 拉高 | — | — | 130 | — | — | 2000 | ns |
| t7 | 帧结束到 CRS 拉低 | — | — | 240 | — | — | 1000 | ns |
| t8 | 收到帧到 RX_DV 采样沿 | — | — | 150 | — | — | 3200 | ns |
| t9 | 帧结束到 RX_DV 采样沿 | — | — | 120 | — | — | 1000 | ns |

### 7.3 RGMII 无内部延迟 [DS p.37]

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| TskewT | 发送端 数据相对时钟的输出偏斜 | -500 | 0 | 500 | ps |
| TskewR | 接收端 数据相对时钟的输出偏斜 | 1 | — | — | ns |
| Tcyc | 时钟周期 | 36.0 | 40.0 | 44.0 | ns |
| Duty_T | 100M 占空比 | 40 | 50 | 60 | % |

### 7.4 RGMII 带内部延迟 [DS p.38]

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| TsetupT | 发送端 数据到时钟 output setup（含内部延迟） | 1.65 | 2.0 | 2.2 | ns |
| TholdT | 发送端 时钟到数据 output hold（含内部延迟） | 1.65 | 2.0 | 2.2 | ns |
| TsetupR | 接收端 数据到时钟 input setup（含内部延迟） | 1.0 | 2.0 | — | ns |
| TholdR | 接收端 时钟到数据 input hold（含内部延迟） | 1.0 | 2.0 | — | ns |

### 7.5 MDC / MDIO 时序 [DS p.43]

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| t1 | MDC 时钟周期 | **80** | — | — | ns |
| t2 | MDC 高电平时间 | **32** | — | — | ns |
| t3 | MDC 低电平时间 | **32** | — | — | ns |
| t4 | MDIO 到 MDC 上升沿的 setup（数据输入方向） | **10** | — | — | ns |
| t5 | MDIO 到 MDC 上升沿的 hold（数据输入方向） | **10** | — | — | ns |
| t6 | MDC 上升沿到 MDIO 有效（数据输出方向） | **0** | — | **20** | ns |

**上限结论**：t1 = 80 ns => **MDC 最高 12.5 MHz**。
（[DS p.15] §4.4 又说 "support MDC clock rates up to 25 MHz" —— 两处矛盾，见 §13。**固件按 <=12.5 MHz 设计**，即分频系数 >= ceil(总线时钟 x 80 ns)；例：50 MHz PCLK -> 分频 >= 4；200 MHz -> 分频 >= 16。）

**实现要点**：
- MDC 空闲建议保持低电平（pin1 只在 MDIO 事务时需要翻转）[DS p.11]。
- 写：在 MDC 下降沿改变 MDIO，保证上升沿前 setup >=10 ns、之后 hold >=10 ns [t4/t5]。
- 读：TA 段释放总线，PHY 在上升沿后 0~20 ns 内给出数据 -> 主机在上升沿后 >=20 ns 再采样最稳。

### 7.6 时钟 / 晶体要求

**晶体** [DS p.36]：

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| F ref | 晶体参考频率 | — | 25 | — | MHz |
| F ref Tolerance | 频率容差 | -50 | — | 50 | ppm |
| Duty Cycle | 参考时钟占空比 | 40 | — | 60 | % |
| ESR | 等效串联电阻 | — | — | 50 | ohm |
| DL | 驱动电平 | — | — | 0.5 | mW |
| Vih | 晶体输出高电平 | 1.4 | — | — | V |
| Vil | 晶体输出低电平 | — | — | 0.4 | V |

**外部时钟（振荡器）** [DS p.36~37]：

| 参数 | 条件 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| 频率 | | — | 25 | — | MHz |
| 频率容差 | Ta = -40~125 °C | -50 | — | 50 | ppm |
| 占空比 | | 40 | — | 60 | % |
| 峰峰抖动 | | — | — | 200 | ps |
| Vih | | 1.4 | — | AVDD33+0.3 | V |
| Vil | | — | — | 0.4 | V |
| 上升时间 | 10%~90% | — | — | 10 | ns |
| 下降时间 | 10%~90% | — | — | 10 | ns |

用外部时钟时 XTAL_OUT 悬空 [DS p.11]。

### 7.7 DC 特性 [DS p.35]

| 符号 | 参数 | 条件 | Min | Typ | Max | 单位 |
|------|------|------|-----|-----|-----|------|
| VDD33 | 3.3 V 电源 | | 2.97 | 3.3 | 3.63 | V |
| 3.3 V (optional) | 3.3 V RGMII/RMII/MII 供电 | MDIO, MDC, RGMII I/O | 2.97 | 3.3 | 3.63 | V |
| 2.5 V (optional) | 2.5 V RGMII/RMII/MII 供电 | MDIO, MDC, RGMII I/O | 2.25 | 2.5 | 2.75 | V |
| Voh (3.3V) | 输出高电平 | — | 2.4 | — | 3.6 | V |
| Voh (2.5V) | 输出高电平 | — | 2 | — | 2.8 | V |
| Vol (3.3V) | 输出低电平 | — | -0.3 | — | 0.4 | V |
| Vol (2.5V) | 输出低电平 | — | -0.3 | — | 0.4 | V |
| Vih (3.3V) | 输入高电平门限 | — | 2 | — | — | V |
| Vil (3.3V) | 输入低电平门限 | — | — | — | 0.8 | V |
| Vih (2.5V) | 输入高电平门限 | — | 1.7 | — | — | V |
| Vil (2.5V) | 输入低电平门限 | — | — | — | 0.7 | V |

### 7.8 极限参数与推荐工作条件 [DS p.36]

| 符号 | 描述 | Min | Max | 单位 |
|------|------|-----|-----|------|
| VDD33 | 3.3 V 电源（绝对最大） | -0.3 | 3.80 | V |
| AVDDL | 1.2 V 电源（绝对最大） | -0.3 | 1.40 | V |
| DVDDL | 1.2 V 电源（绝对最大） | -0.3 | 1.40 | V |
| — | 最大结温 | — | 150 | °C |

推荐工作条件：VDD33 2.97/3.30/3.63 V；AVDDL 1.08/1.20/1.32 V；DVDDL 1.08/1.20/1.32 V；环境温度 Ta -40 ~ 125 °C。

### 7.9 热阻 [DS p.47]

| 符号 | 参数 | 条件 | Typ | 单位 |
|------|------|------|-----|------|
| θJA | 结到环境热阻 | JEDEC 3in x 4.5in 4 层板，无风，TA=25°C | 30 | °C/W |
| θJA | 结到环境热阻 | 同上，TA=125°C | 26.1 | °C/W |
| θJC | 结到外壳热阻 | JEDEC 无风 | 16.8 | °C/W |
| θJB | 结到板热阻 | JEDEC 无风 | 10.4 | °C/W |

---

## 8. 复位与上电时序

### 8.1 硬件复位 [DS p.16, §5.1]

| 要求 | 数值 | 说明 |
|------|------|------|
| RESET_N 有效（低）时间 | **>= 200 us** | "should be active for at least 200us to make sure all internal logic is reset to a known state"（修订记录 1.06 把该值从 5 us 改为 200 us） |
| 复位施加时机 | 上电后、以及**从 sleep 唤醒后**必须做硬件复位 | "Hardware reset should be applied after power up including wakeup from sleep mode" |
| 复位期间的作用 | 锁存 RX_DV 与 RXD[3:0] 作为 Strapping[4:0] | 复位期间这 5 根脚是输入 |

### 8.2 软件复位 [DS p.16, p.27]

- 写 **MII 0x00 bit15 = 1**；完成后该位**自动清零**。
- 复位"所有内部逻辑，但保留部分 MDIO 配置寄存器"。
- 修改 **ext 0x4000[15:13]（xMII 模式）** 或 **ext 0x1000[9]（Master/Slave）** 之后必须软复位才生效 [AN §5.1, p.21；§5.3, p.23]。
- 驱动写法：写 1 -> 轮询到 0（带超时）-> 再等 >=10 ms 让链路重新建立。

### 8.3 上电/时钟/复位时序 [DS p.43~44, §7.13]

时序图（原文为矢量图，已渲染核对）标注：

| 标注 | 含义（按图中位置） |
|------|--------------------|
| a | VDD33 上升时间 |
| t1 | VDD33 稳定 -> VDDL 上升的延迟，**t1 >= 0** |
| b | VDDL 上升 |
| t2 | VDDL 稳定 -> 25 MHz 时钟起振：**t2 >= 10 ms** |
| t2 | 时钟稳定 -> Reset 释放/再次有效：图中同一标注出现两次，**t2 >= 10 ms** |
| t3 | Reset 有效（低）时间：**t3 >= 10 ms** |

正文补充 [DS p.44]："When using crystal, the clock is generated internally after power is stable. For a reliable power on reset, suggest to keep asserting the reset low long enough (**10 ms**) to ensure the clock is stable and clock-to-reset 10 ms requirement is satisfied."

[AN Table 5, p.20] 给出的同一组参数（更完整）：

| 符号 | 描述 | Min | Typ | Max | 单位 |
|------|------|-----|-----|-----|------|
| a | VDD33 上升时间 | 0.15 | — | 100 | ms |
| b | 外部 VDDL 上升时间 | 0.15 | — | 50 | ms |
| t1 | VDDL 上电延迟 | 0 | — | — | ms |
| t2 | CLK 稳定后到 PHY 复位的延迟 | 10 | — | — | ms |
| t3 | PHY 复位有效时间 | 10 | — | — | ms |

> **固件结论**：RESET_N 拉低 **>=200 us 是芯片最低要求**，但上电场景请按 **10 ms** 做（DS 与 AN 都建议 10 ms）；释放后**再等 >=10 ms** 才能访问 MDIO / 建立链路。

### 8.4 推荐初始化顺序（固件）

```
// 1) 电源就绪、25MHz 时钟稳定
// 2) 硬复位
gpio_set(RESET_N, 0);  delay_ms(10);          // DS p.16 >=200us; 上电场景按 10ms
gpio_set(RESET_N, 1);  delay_ms(10);          // t2 >= 10ms 后才访问 MDIO
// 3) 读 ID 确认通信
id1 = mii_read(0x02);                          // 期望 0x0000
id2 = mii_read(0x03);                          // 期望 0x0309 (type=0x30, rev=0x9)
// 4) 读回 strapping 决定的模式
mode = ext_read(0x4000) & 0xE000;              // 000 MII / 010 RMII1 / 001 RMII2 / 110 RGMII
// 5) 如需改模式/Master-Slave：写寄存器 -> 软复位 -> 等 >=10ms
// 6) 配中断（见 §9）
// 7) 等 link（见 §11）
```

---

## 9. 中断结构

### 9.1 硬件与使能 [DS p.22, p.34] + [AN §5.5, p.24~26]

| 项目 | 内容 |
|------|------|
| 引脚 | pin 5 = **LED_N / INT_N** 复用，开漏 (OD) 输出，**低有效** |
| 上拉 | 板上必须外部上拉（AN 建议 4.7 k 到 VDD33_MAIN） |
| 功能选择 | **ext 0x4001[14] = 1 -> 中断**；= 0 -> LED（默认 LED） |
| 两组中断 | 通用（link/1588/jabber）：mask **0x12** / status **0x13**；车规（link 变化/接收状态/训练/LPS/Wake/Sleep-fail）：mask **0x16** / status **0x17** |
| 清除方式 | **读 status 寄存器即清**，并让 INT_N 回高 [AN §5.5.2/5.5.3, p.25~26] |

### 9.2 中断向量表（照表配置）

| 事件 | mask 位 | status 位 | 备注 |
|------|---------|-----------|------|
| Link up | 0x12[10] | 0x13[10] | |
| Link down | 0x12[11] | 0x13[11] | |
| Jabber | 0x12[0] | 0x13[0] | 10BASE-T1 jabber |
| 1588 Misc | 0x12[9] | 0x13[9] | |
| 1588 RX PTP | 0x12[8] | 0x13[8] | |
| 1588 TX PTP | 0x12[7] | 0x13[7] | |
| Link 状态变化 | 0x16[7] | 0x17[7] | |
| 本地接收状态变化 | 0x16[6] | 0x17[6] | |
| 远端接收状态变化 | 0x16[5] | 0x17[5] | |
| 训练失败 | 0x16[4] | 0x17[4] | 链路建立失败诊断 |
| 收到 LPS（睡眠请求） | 0x16[3] | 0x17[3] | sleep 协商用 |
| 收到 Wake（WUP） | 0x16[2] | 0x17[2] | |
| 睡眠协商失败 | 0x16[1] | 0x17[1] | |

### 9.3 初始化与 ISR 伪代码

```
// 初始化：引脚切中断 + 开 mask
ext_write(0x4001, ext_read(0x4001) | (1u<<14));   // INT_N 功能
mii_write(0x12, (1u<<10) | (1u<<11));             // link up/down
mii_write(0x16, (1u<<7) | (1u<<4));               // link change + training failed

// ISR：只读一次，转存 shadow（读即清！）
void INT_N_ISR(void) {
    u16 s1 = mii_read(0x13);      // 读清通用状态
    u16 s2 = mii_read(0x17);      // 读清车规状态；INT_N 回高
    g_irq_shadow = ((u32)s1 << 16) | s2;
}
```

**坑**：0x13、0x17、0x1003、0x1004[10:6]/[5:0]、0x1006 都有"读清"语义 —— 调试器 live-watch 或 printf 打印会**吞掉事件**。ISR 里绝不要循环读状态寄存器。

---

## 10. 功耗与 Sleep / Wake

### 10.1 三种功耗状态 [DS p.22~23]

| 状态 | 进入方法 | 退出方法 | INH | 供电 | 链路 | 备注 |
|------|----------|----------|-----|------|------|------|
| Normal | 默认（Power_down=0） | — | 高 | 全开 | 正常 | 上电后自动进入 |
| **Standby** | 写 **MII 0x00[11] = 1** | 写同一 bit = 0 | 高 | 全开 | **link down** | 关 ADC/DAC/PLL，数字逻辑除 MDIO 外全 gate；恢复快 |
| **Sleep** | (1) 本地 EN 拉低；(2) 写 **ext 0x1007[12] = 1**；(3) TC10 远端协商 [DS p.22] | (1) EN 拉高；(2) WAKE 拉高；(3) MDI（TRP/TRN）注入唤醒信号 **>100 us** | **低**（关外部 LDO） | 仅 3.3 V 常电 | 无 | 只剩 INH 生成电路 + 信号检测；电流 **<20 uA** |

上电流程：上电后进入 standby；Power down 寄存器默认 0 -> **PHY 会直接进入 normal，无需 MCU 干预** [DS p.25]。

### 10.2 功耗数据 [DS p.44]

| 模式 | 电源 | 电流 (典型值, TT/25 °C, RGMII, OVDD=3.3 V) | 最大 (FF/125 °C) |
|------|------|-------------------------------------------|------------------|
| Reset | 3.3 V / 1.2 V | 4.1 mA / 2.0 mA | 4.9 mA / 2.4 mA |
| Traffic（100BASE-T1 满流量） | 3.3 V / 1.2 V | 25.7 mA / 49.7 mA | 30.2 mA / 58.3 mA |