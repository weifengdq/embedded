# YT8010A 应用说明要点与配置序列

> **来源**：`YT8010A_应用说明_V1.3.pdf`（裕太微，Rev V1.3，2026-03-03，共 55 页）。
> 少量内容引用数据手册 `YT8010A_DS.pdf`，以 **DS** 标注。
> **页码约定**：本文 **pN = PDF 文件第 N 页**（该 PDF 印刷页码 = N − 2）。
> **寄存器类型**：`mii_reg` = IEEE802.3 Clause22 标准寄存器（0x00~0x1F）；`ext_reg` = 扩展寄存器（经 mii 0x1E/0x1F 间接访问）；`mmd_reg` = MMD 寄存器（Clause45，直接帧或经 mii 0x0D/0x0E 间接访问）。
> 凡源文档未写明的，本文注明"文档未给出"，不做推测；源文档疑似笔误/自相矛盾处集中列在 **附录 B**。

---

## 0. 速查（先看这里）

| 项目 | 结论 | 页码 |
|---|---|---|
| 芯片定位 | 单口 100BASE-T1 车载以太网 PHY，IEEE 802.3bw；支持 MII / RMII / RGMII / ReMII | p11 |
| 初始化时机 | 上电 reset 释放后 **约 10 ms 之后** 执行第 3 章初始化序列，序列末尾必须软件复位 | p19 |
| 三种寄存器 | mii / ext（0x1E 地址 + 0x1F 数据）/ mmd（0x0D/0x0E 间接 或 Clause45 直接） | p12~18 |
| xMII 模式 | strap RXD[2:0] 或 `ext_reg 0x4000[15:13]`；寄存器方式改完**必须软件复位**（mii 0x0[15]=1） | p21, p23 |
| Master/Slave | strap RXD[3] 或 `ext_reg 0x1000[9]`；**改完必须软件复位** | p21, p24~25 |
| RGMII 延时 | RX = `ext_reg 0x4002[7:4]`（默认 0xa ≈ 2 ns）；TX = `ext_reg 0x4002[3:0]`（默认 0xa ≈ 2 ns） | p35 |
| 中断引脚 | pin5 LED_N/INT_N，**OD 开路、低有效、默认是 LED**；外部 4.7 kΩ 上拉到 VDD33_MAIN；`ext_reg 0x4001[14]=1` 切成 INT_N | p26, DS p11/p22 |
| 通用中断 | mask = mii 0x12（bit 11/10/9/8/7/0），status = mii 0x13（RC，读后自动清、INT_N 回高） | p27 |
| 专用中断 | mask = mii 0x16（bit 7~1，Sleep/Wake 类），status = mii 0x17 | p28 |
| CSD 线缆诊断 | 0x4083/0x4082 初始化 → 0x4080=0x40cb 启动 → 轮询 0x4080[0]=0 → 读 0x4084[1:0] 状态 + 0x4085[14:0] 故障距离(cm) | p37~38 |
| SQI | 读 mii 0x1[2] 判 link，读 `ext_reg 0x1005[14:0]` 得 MSE；SNR=10·log10(32768/(3·MSE))，再查 SQI 表；SQI<3 判链路差 | p36 |
| PTP | `ext_reg 0x3000` 选 PTP 时钟与 GPIO 模式；0x3040/0x3041 RTC step；0x3061/0x3062+0x3064/0x3065 起始时间；0x3060[0]=1 起算 | p43~47 |
| TC10 休眠/唤醒 | EN/WAKE/INH 三引脚；`ext_reg 0x1007[11]` 使能 sleep 能力、[14] 发起协商、[12] 直接进 sleep、[15] 发 WUP；`ext_reg 0x1000[15]` = link_control | p41~42 |
| 硬件必须项 | 需休眠唤醒时 VDD33_AUX 必须单独 3.3 V 常电（不做休眠可共用）；AVDDL/DVDDL=1.2 V（内置 LDO 需外置 PNP）；EN 不用时 4.7 kΩ 上拉到 VDD33_AUX；reset 低电平 ≥10 ms | p20~22 |

---

## 1. 简介（p11）

YT8010A 是单口百兆车载以太网 PHY，符合 IEEE 802.3bw 定义的 100BASE-T1 物理层，支持 **MII、RMII、RGMII 和 ReMII** 接口。

---

## 2. 寄存器类型及访问方法（p12~18）

### 2.1 三种寄存器（p12~13）

| 类型 | 地址空间 | 访问方式 |
|---|---|---|
| MII 寄存器 `mii_reg` | 0x00~0x1F | IEEE802.3 Clause22 标准 MDC/MDIO 帧 |
| 扩展寄存器 `ext_reg` | 16 bit 地址（如 0x1000、0x4000、0x30a0） | 经 `mii_reg 0x1E`（地址）/ `0x1F`（数据）间接访问 |
| MMD 寄存器 `mmd_reg` | device + reg（16 bit） | ① Clause45 直接帧（Address 帧 + Read/Write 帧）；② 经 `mii_reg 0x0D` / `0x0E` 间接访问 |

### 2.2 MII 寄存器（p12）

MII 寄存器地址 0x0~0x1F，遵从 IEEE802.3 Clause22。MDC/MDIO 帧字段（读/写）：

| 帧 | PRE | ST | OP | PHYAD | REGAD | TA | DATA |
|---|---|---|---|---|---|---|---|
| Read | 32×1 | 01 | 10 | PHYAD[4:0] | REGAD[4:0] | Z0 | 16 bit |
| Write | 32×1 | 01 | 01 | PHYAD[4:0] | REGAD[4:0] | 10 | 16 bit |

### 2.3 扩展寄存器 ext_reg 的访问（p12、p15）

顺序固定，**先写地址、再读写数据**：

1. 把要访问的 ext_reg 地址写入 `mii_reg 0x1E`；
2. 读/写 `mii_reg 0x1F`。

文档示例（p12）：
```
读 ext_reg 0x1000：write mii_reg 0x1e = 0x1000; read mii_reg 0x1f;
写 ext_reg 0x1000 = 0x3456：write mii_reg 0x1e = 0x1000; write mii_reg 0x1f = 0x3456;
```

### 2.4 MMD 寄存器（p13、p16）

**(a) Clause45 直接访问**：先发 Address 帧，再发 Write/Read 帧。帧格式（p13）：

| 帧 | PRE | ST | OP | PRTAD | DEVAD | TA | DATA |
|---|---|---|---|---|---|---|---|
| Address | 32×1 | 00 | 00 | PRTAD[4:0] | DEVAD[4:0] | 10 | ADDR[15:0] |
| Write | 32×1 | 00 | 01 | PRTAD[4:0] | DEVAD[4:0] | 10 | DATA[15:0] |
| Read | 32×1 | 00 | 11 | PRTAD[4:0] | DEVAD[4:0] | Z0 | DATA[15:0] |
| Post-read increment address | 32×1 | 00 | 10 | PRTAD[4:0] | DEVAD[4:0] | Z0 | DATA[15:0] |

**(b) 经 mii 0x0D/0x0E 间接访问**（p13，顺序不可交换）：

```
write mii_reg 0x0D = device address;
write mii_reg 0x0E = reg address;
write mii_reg 0x0D = 0x4000 + device address;   /* 0x4000 置位 = 数据访问, Function=01 不后自增 */
write mii_reg 0x0E = data;   或   read mii_reg 0x0E;
```

文档示例（p13）：
- 读 MMD3 的 0x05：`0x0D=0x3; 0x0E=0x5; 0x0D=0x4003; read 0x0E`
- 写 MMD7 的 0x3c = 0x6：`0x0D=0x7; 0x0E=0x3c; 0x0D=0x4007; 0x0E=0x6`

**Table 1 / MMD Access Control Register（mii_reg 0x0D，p13~14）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15:14 | Function | RW | 0x0 | 00=Address；01=Data, 不后自增；10=Data, 读写后自增；11=Data, 仅写后自增 |
| 13:5 | Reserved | RO | 0x0 | 恒 0 |
| 4:0 | DEVAD | RW | 0x0 | MMD device 地址：00001=MMD1；00011=MMD3；00111=MMD7 |

**Table 2 / MMD Access Data Register（mii_reg 0x0E，p14）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15:0 | Address data | RW | 0x0 | 0x0D[15:14]=00 时作 MMD 地址寄存器；否则作数据寄存器 |

### 2.5 软件访问参考实现（p14~16，按源文档伪代码整理）

```c
uint16_t read_mii (uint8_t phy, uint8_t reg);                 /* Clause22 读 */
void     write_mii(uint8_t phy, uint8_t reg, uint16_t data);  /* Clause22 写 */

uint16_t read_ext(uint8_t phy, uint16_t addr) {
    write_mii(phy, 0x1E, addr);
    return read_mii(phy, 0x1F);
}
void write_ext(uint8_t phy, uint16_t addr, uint16_t data) {
    write_mii(phy, 0x1E, addr);
    write_mii(phy, 0x1F, data);
}

uint16_t read_mmd(uint8_t phy, uint8_t dev, uint16_t reg) {
    write_mii(phy, 0x0D, dev);
    write_mii(phy, 0x0E, reg);
    write_mii(phy, 0x0D, 0x4000 + dev);
    return read_mii(phy, 0x0E);
}
void write_mmd(uint8_t phy, uint8_t dev, uint16_t reg, uint16_t data) {
    write_mii(phy, 0x0D, dev);
    write_mii(phy, 0x0E, reg);
    write_mii(phy, 0x0D, 0x4000 + dev);
    write_mii(phy, 0x0E, data);
}
```

### 2.6 读写表示法与位操作（p17~18）

- `write/read ... mii_reg/ext_reg[x:y] = data`：`[x]` 表示某一位，`[x:y]` 表示某几位；不带位域表示整 16 bit 读写。
- **只改某几位时必须"先读-改-再写"**，不能整寄存器覆盖（源文档 p17 Note）。伪代码：
```c
uint16_t v = read_ext(0x4001);
v = (v & ~(1u<<14)) | (1u<<14);
write_ext(0x4001, v);
```

---

## 3. 初始化配置（p19）——顺序、时序、末尾软复位

**时机要求**：YT8010A 须在**上电 reset 释放后约 10 ms 之后**做初始化配置（p19）。

**完整序列（严格保持顺序，源文档 p19 原样抄录）**：

```
# Optimized the link up time
write ext_reg 0x1023 = 0xfc00;
write ext_reg 0x1000[7] = 1'b0;

# Optimized the threshold for SQI test.
write ext_reg 0x101d = 0x12c0;
write ext_reg 0x101e = 0x1900;
write ext_reg 0x101f = 0x12c0;

# Optimized the threshold for cable diagnostic test.
write ext_reg 0x4083 = 0x4327;
write ext_reg 0x4082 = 0x0c20;

# Optimized training for link
write ext_reg 0x1017 = 0x4;
write ext_reg 0x1027 = 0xffd4;
write ext_reg 0x1026 = 0x1b58;
write ext_reg 0x101e = 0xb40;
write ext_reg 0x1019 = 0xffd4;
write ext_reg 0x1014 = 0x1115;
write ext_reg 0x1038 = 0x1a0;

# Software reset  ← 必须在最后
write mii_reg 0x0000[15] = 1'b1;
```

要点：
1. 0x101e 在两个段落中各写一次（0x1900 → 0xb40），顺序有意义，**不能合并或调换**。
2. 序列末尾的 `mii_reg 0x0[15]=1`（software reset）是所有"需要软复位才生效"的配置统一生效点（p19、p23、p24~25）。
3. 0x1023/0x101d/0x101e/0x101f/0x1017/0x1027/0x1026/0x1019/0x1014/0x1038 的具体位域定义在应用说明中未展开（属初始化专用值），**照写即可**；功能注释见上。

---

## 4. 硬件电路设计要求（p20~22）

### 4.1 电源（p20，Table 3）

| Pin No. | Pin name | 说明 |
|---|---|---|
| 8 | VDD33_MAIN | 电源输入，3.3 V，外部供电 |
| 11 | VDD33_DAC | 电源输入，3.3 V，外部供电 |
| 15 | VDD33_AUX | 电源输入，3.3 V。**休眠唤醒部分电路的电源**：需休眠唤醒 → 必须单独 3.3 V 常电；不做休眠唤醒 → 可与其他 3.3 V 共用 |
| 2 | OVDD | 电源**输出**，3.3 V 或 2.5 V；None-RGMII 数字 IO（RESET_N、MDC、MDIO）电源（配置见 5.2.1） |
| 21 / 25 | OVDD_RGMII / OVDD_RMII | 电源输入，RGMII/RMII/MII 电源，支持 3.3 V / 2.5 V；可用 OVDD 供电，也可外部供电 |
| 10 / 32 | AVDDL / DVDDL | 电源输入，1.2 V；可由内部 LDO（**须外置 PNP 三极管**）产生，也可外部 1.2 V 供电（外部供电接法见 Figure 1，p20） |

补充（DS p11）：`OVDD` 选 2.5 V 时，**RESET、MDIO、LED 引脚不耐 3.3 V**（不能接 3.3 V 电平）。

### 4.2 Strapping Pin（p21，Table 4）

| Pin No | Pin Name | Type | 功能 |
|---|---|---|---|
| 18 | RX_DV / Strapping[4] | IO/PD | PHY 地址：`PHY Address = Strapping[4] + 1'b1` |
| 19 | RXD[3] / Strapping[3] | IO/PD | Master/Slave：1'b1=Master，1'b0=Slave |
| 20 | RXD[2] / Strapping[2] | IO/PD | xMII 模式（Strapping[2:0]）：000=MII(默认)，001=RMII2(REF_CLK 输出)，010=RMII1(REF_CLK 输入)，100=REMII，110=RGMII，111=Scan mode(内部测试用)，其它=Reserved |
| 22 | RXD[1] / Strapping[1] | IO/PD | 同上 |
| 23 | RXD[0] / Strapping[0] | IO/PD | 同上 |

> 注意：strap 引脚内部为下拉（PD），悬空即 0；上拉需外部电阻。

### 4.3 EN Pin（p21）

本地 MAC 通过 EN 控制 PHY 进入 Sleep / 唤醒：
- **EN 下降沿** → PHY 进入 Sleep 模式；
- **EN 上升沿** → 唤醒 PHY。

> **Note（p21、p41）：若不使用 EN pin，务必用 4.7 kΩ 电阻把 EN 上拉到 VDD33_AUX。**

### 4.4 上电时序（p21~22，Figure 2 + Table 5）

| 符号 | 含义 | Min | Typ | Max | 单位 |
|---|---|---|---|---|---|
| a | VDD33 上升时间 | 0.15 | – | 100 | ms |
| b | 外部 VDDL 上升时间 | 0.15 | – | 50 | ms |
| t1 | VDDL 上电延时（相对 VDD33） | 0 | – | – | ms |
| t2 | CLK 稳定后 PHY Reset 延时 | 10 | – | – | ms |
| t3 | PHY Reset 有效（低）时间 | 10 | – | – | ms |

> Note（p22）：用晶振时，时钟在电源稳定后由内部产生；为保证可靠上电复位，建议 reset 保持低电平足够长（10 ms），同时满足 clock→reset 的 10 ms 要求。

### 4.5 Sleep / Wake-up 硬件设计注意（p22，TC10）

1. VDD33_AUX 需单独由**常电**电源供电；
2. OVDD_RGMII 和 OVDD_RMII 接到**受控电源**，不要用 OVDD 供电；
3. PNP 的 E 极所接 3.3 V 电源，接受控电源；
4. LED 的阳极接受控电源；
5. Strapping pin（RXDV、RXD[3:0]）的上拉，上拉到 OVDD_RGMII/OVDD_RMII；
6. INT_N 如要使用，4.7 kΩ 上拉到受控电源；
7. 如需本地 Sleep/Wake-up，EN、WAKE 接到 MAC 端；
8. MDIO、RESET_N（如要上拉）上拉到 OVDD；
9. Sleep 掉电后 MDIO 和 RESET_N 为高电平，**为避免漏电，此时 MAC 端 IO 需拉高或加隔离电路隔离**。

---

## 5. 功能配置（p23~32）

### 5.1 xMII Mode（p21、p23）

两种配置方式，**优先方式 1（strap）**：

**方式 1 — strapping pin RXD[2:0]/Strapping[2:0]**（p23）：000=MII；001=RMII2（REF_CLK 输出）；010=RMII1（REF_CLK 输入）；110=RGMII。（Table 4 另含 100=REMII、111=Scan）

**方式 2 — `ext_reg 0x4000[15:13]`**（p23，Table 6）：

| Bit | Symbol | Access | Default | 取值 |
|---|---|---|---|---|
| 15:13 | MII_mode | RW | 0x0 | 3'b000=MII；3'b010=RMII1(refclk input)；3'b001=RMII2(refclk output)；3'b110=RGMII；3'b100=REMII(Reversed MII) |

**软件修改 xMII 配置后必须软复位**（p23）：

```
write ext_reg 0x4000[15:13] = <mode>;   /* 其它 bit 保持原值：先读-改-写 */
write mii_reg 0x0[15] = 1'b1;           /* software reset，必需 */
```

> 源文档表述差异：正文（p23）只列 000/001/010/110 四种；Table 4 与 Table 6 另列 100=REMII（Table 4 还有 111=Scan）。以 Table 6 位域定义为准，见附录 B。

### 5.2 LDO 电压配置（p23~24）

**5.2.1 OVDD 电压**：OVDD 是电源输出 pin，默认 3.3 V；输出 2.5 V 需配置 `ext_reg 0x71[1:0]`：

| Bit | Symbol | Access | Default | 值 |
|---|---|---|---|---|
| 1:0 | LDO_25_cfg | RW | 0x0 | 2'b00=3.3 V（默认）；2'b01=2.5 V |

```
write ext_reg 0x71[1:0] = 2'b01;   /* OVDD 输出 2.5V */
```

**5.2.2 1.2 V 电压**：内置 LDO（须外置 PNP Power Transistor）产生 1.2 V 供 VDDL，可微调 `ext_reg 0x70[1:0]`：

| Bit | Symbol | Access | Default | 值 |
|---|---|---|---|---|
| 1:0 | LDO_12_cfg | RW | 0x0 | 2'b00=1.2 V；2'b01=1.15 V；2'b10=1.25 V；2'b11=1.15 V（源文档如此，与 2'b01 重复，疑似笔误） |

### 5.3 Master/Slave（p21、p24~25）

两种方式，优先方式 1（strap）：
- 方式 1：strapping pin `RXD[3]/Strapping[3]` 外部上下拉；**Pull up = Master，Pull down = Slave**；
- 方式 2：`ext_reg 0x1000[9]`（Table 9，默认 0x0）：1'b0=Slave，1'b1=Master。

**必须软件复位后生效**（p25 Note）：

```
/* Force master */
write ext_reg 0x1000[9] = 1'b1;
write mii_reg 0x0[15] = 1'b1;        /* software reset，必需 */
/* Force slave */
write ext_reg 0x1000[9] = 1'b0;
write mii_reg 0x0[15] = 1'b1;        /* software reset，必需 */
```

### 5.4 Loopback（p25~26）——三种模式

| 模式 | 寄存器配置（顺序） | 说明 |
|---|---|---|
| Internal Loopback（数字回环） | `write mii_reg 0x0[14] = 1'b1` | UTP analog 电路被 bypass，MAC 发送数据从 UTP PHY 数字电路回环（Figure 3，p25） |
| External Loopback | ① `write ext_reg 0x1000[9] = 1'b1`（force master）<br>② `write ext_reg 0x4000[12] = 1'b1` | AFE 发送信号经开路反射回 AFE 接收端（Figure 4，p26）。**仅 Master 模式支持**，Slave 不支持；**不需要回环线/头** |
| Remote Loopback | `write ext_reg 0x4000[11] = 1'b1` | xMII RX 数据直接注入 xMII TX，由 Link partner 的 MAC 比对（Figure 5，p26） |

> 先 A 后 B 的顺序：External Loopback 必须先强制 Master（0x1000[9]），再开 0x4000[12]（p25 原文顺序）。源文档未给退出序列，实操上是把上述置 1 的位清 0；建议退出后做一次软件复位，但**源文档未要求**，需实测确认。

### 5.5 中断（p26~28）——LED_N/INT_N 完整流程

#### 5.5.1 中断管脚（p26）

- pin5 = **LED_N/INT_N**，与 LED 复用，**默认为 LED 功能**（上电默认 `0x4001[14]=0`，即 LED selected）。
- 中断管脚为 **OD（开漏）输出**，硬件上需**外部 4.7 kΩ 电阻上拉到 VDD33_MAIN**（p26；休眠场景上拉到受控电源见 4.5）。
- 引脚为**低有效**；作为中断使用时必须先把引脚切为 INT_N：
```
write ext_reg 0x4001[14] = 1'b1;
```

**Table 10 / Ext_reg 0x4001（p26）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 14 | Int_led_sel | RW | 0x0 | 1'b0=led selected（默认）；1'b1=interrupt selected |

> DS 补充（DS p11、p34）：LED_N/INT_N 引脚类型 `O, od`、active low；0x4001 还有 bit13:12 `Xmii_dr_rgmii`（默认 2'b11）、bit7:6 `Int_N_Led_Dr`（默认 2'b11，INT_N/LED 驱动强度）、bit5:4 `Xmii_Dr`（默认 2'b10）、bit3:2 `Mdio_Dr`。应用说明未展开这些位，改 0x4001 时务必读-改-写、不要覆盖。

#### 5.5.2 通用中断（p27，Link 相关）

流程：
1. 用 **mii_reg 0x12** 配中断 mask：要触发中断的事件对应 bit 置 1，否则 INT_N 不触发；
2. 事件发生后 INT_N 输出**低电平**；MAC 检测到后读 **mii_reg 0x13** 查具体事件；**读取后 INT_N 自动恢复高电平，状态寄存器自动清零**（p27）。

**Table 11 / Mii_reg 0x12（中断 mask，p27，默认全 0）**

| Bit | Symbol | 说明 |
|---|---|---|
| 11 | Link_failed_int_mask | 0=disable，1=enable |
| 10 | Link_succeed_int_mask | 同 bit11 |
| 9 | IEEE1588_misc_int_mask | 同 bit11 |
| 8 | IEEE1588_rx_PTP_message_int_mask | 同 bit11 |
| 7 | IEEE1588_tx_PTP_message_int_mask | 同 bit11 |
| 0 | Jabber_happened_int_mask | 同 bit11 |

**Table 12 / Mii_reg 0x13（中断状态，RC，p27，默认全 0）**

| Bit | Symbol | 含义 |
|---|---|---|
| 11 | Link_failed_int | 1=发生 link down |
| 10 | Link_succeed_int | 1=发生 link up |
| 9 | IEEE1588_misc_int | 1=1588 模块 MISC 中断 |
| 8 | IEEE1588_rx_PTP_message_int | 1=收到 1588 报文 |
| 7 | IEEE1588_tx_PTP_message_int | 1=发出 1588 报文 |
| 0 | Jabber_int | 1=收到 Jabber 包 |

#### 5.5.3 车载 PHY 专用中断（p28，Sleep/Wake 相关）

流程与通用中断一致：**mii_reg 0x16** 配 mask → INT_N 拉低 → 读 **mii_reg 0x17** 查事件并自动清零。

**Table 13 / Mii_reg 0x16（mask，p28，默认全 0；bit15:8 保留恒 0）**

| Bit | Symbol |
|---|---|
| 7 | Link_status_change_int_mask |
| 6 | Loc_rcvr_status_change_int_mask |
| 5 | Rem_rcvr_status_change_int_mask |
| 4 | Training_failed_int_mask |
| 3 | LPS_recv_int_mask |
| 2 | Wake_recv_int_mask |
| 1 | Sleep_fail_int_mask |

**Table 14 / Mii_reg 0x17（状态，RC，p28，默认全 0；bit15:8 保留）**

| Bit | Symbol | 含义 |
|---|---|---|
| 7 | Link_status_change_int | 1=link 状态变化 |
| 6 | Loc_rcvr_status_change_int | 1=本地接收状态变化 |
| 5 | Rem_rcvr_status_change_int | 1=远端接收状态变化 |
| 4 | Training_failed_int | 1=training 失败 |
| 3 | LPS_recv_int | 1=收到低功耗 sleep 请求 |
| 2 | Wake_recv_int | 1=收到远程唤醒请求 |
| 1 | Sleep_fail_int | 1=sleep 失败 |

#### 5.5.4 中断初始化/处理完整伪代码

```c
/* ---- 初始化（顺序固定）---- */
/* 1) 引脚从 LED 切到 INT_N，并保证外部 4.7k 上拉到 VDD33_MAIN */
reg = read_ext(0x4001);  reg |= (1u<<14);  write_ext(0x4001, reg);

/* 2) 使能事件 mask */
write_mii(phy, 0x12, (1u<<10) | (1u<<11));   /* 例：link up + link down */
write_mii(phy, 0x16, (1u<<7) | (1u<<2));     /* 例：link change + wake recv（按需） */

/* ---- 运行期 ---- */
/* INT_N 被拉低后，读状态寄存器即清中断（RC），INT_N 自动回高 */
uint16_t st_gen  = read_mii(phy, 0x13);
uint16_t st_auto = read_mii(phy, 0x17);
if (st_gen  & (1u<<10)) { /* link up   */ }
if (st_gen  & (1u<<11)) { /* link down */ }
if (st_auto & (1u<<2))  { /* 收到远程唤醒 WUP */ }
```

> 关键点：mask 不置 1 则引脚绝不触发；状态寄存器是 RC（读清零），**不要用"读-改-写"方式去回写状态寄存器**。

### 5.6 Link Fail 统计（p29）

link up 后读 `ext_reg 0x1004` 得 link fail 次数（Table 15）：

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 10:6 | Linkfail_cnt | RO/RC/SWC | 0x0 | Number of link fails |

```
read ext_reg 0x1004[10:6];   /* link up 后读取 */
```

### 5.7 包生成器 / 收发包统计（p29~34，调试用，摘要）

YT8010A 内置包生成器（可从 MDI 侧发报文）与收发包统计，主要用于调试。**与主流程无关**，位域完整定义见 p30~34 Table 16~38。

**包生成器（Packet Generator，p29）原文步骤**：

```
/* 1) 设置报文长度（单位 byte，默认 0x40 = 64 byte） */
write ext_reg 0x40a1 = <len>;
/* 2) 设置发送报文数量（默认 0x0 = 不限制，一直发送） */
write ext_reg 0x40a2 = <cnt>;
/* 3) 打开 Packet generator 并开始发送 */
write ext_reg 0x40a0[15:13] = 3'b100;
write ext_reg 0x40a0[12]    = 1'b1;
/* 4) 停止 */
/*    a) 若步骤 2 设了数量：发完自动停，读 0x40a0[12] 变 0 表示发完 */
read ext_reg 0x40a0[12];
/*    b) 若未设数量：手动停 */
write ext_reg 0x40a0[12] = 1'b0;
/* 5) 关闭 Packet generator */
write ext_reg 0x40a0[15:13] = 3'b011;
```

**收发包统计（Packet Checker，p29~34）**：

```
write ext_reg 0x40a0[15:14] = 2'b10;   /* 打开 Packet Checker */
/* ... MAC/Link Partner 发送报文，随后停止 ... */
read ext_reg 0x40a3(msb), 0x40a4(lsb);   /* MDI good,  64B < len <= 1518B */
read ext_reg 0x40a5(msb), 0x40a6(lsb);   /* MDI good,  len > 1518B */
read ext_reg 0x40a7(msb), 0x40a8(lsb);   /* MDI good,  len <= 64B   */
read ext_reg 0x40a9;                     /* MDI CRC err, 64B < len <= 1518B */
read ext_reg 0x40aa;                     /* MDI CRC err, len > 1518B */
read ext_reg 0x40ab;                     /* MDI CRC err, len <= 64B  */
read ext_reg 0x40ac;                     /* MDI err: 无 SFD */
read ext_reg 0x40ad(msb), 0x40ae(lsb);   /* xMII good, 64B < len <= 1518B */
read ext_reg 0x40af(msb), 0x40b0(lsb);   /* xMII good, len > 1518B */
read ext_reg 0x40b1(msb), 0x40b2(lsb);   /* xMII good, len <= 64B  */
read ext_reg 0x40b3;                     /* xMII CRC err, 64B < len <= 1518B */
read ext_reg 0x40b4;                     /* xMII CRC err, len > 1518B */
read ext_reg 0x40b5;                     /* xMII CRC err, len <= 64B  */
read ext_reg 0x40b6;                     /* xMII err: 无 SFD */
write ext_reg 0x40a0[15:14] = 2'b01;   /* 关闭 Packet Checker */
```

> ⚠ 包生成器步骤 3 的 `0x40a0[15:13]=3'b100` 与 Table 16 的位定义（bit15=Pkg_chk_en、bit14=Pkg_en_gate、bit13=Bp_pkg_gen、bit12=Pkg_gen_en）字面上冲突：按 Table 16，产生报文要求 bit13=0、bit12=1，而 bit15=1 是 enable checker。**按源文档原样抄录，实测时需核对写值**（见附录 B 第 8 条）。

---

## 6. xMII 配置（p35）

### 6.1 RGMII RX Delay / TX Delay（6.1.1 / 6.1.2，p35）

RGMII 建立/保持时间需满足采样要求；实际要结合 MAC 侧 delay 配置调整。YT8010A 用 **ext_reg 0x4002** 调整：

| 字段 | 寄存器 | 默认 | 含义 | 推荐值/说明 |
|---|---|---|---|---|
| RX Delay | `ext_reg 0x4002[7:4]` | **0xa** | `RGMII_rxc_delay_sel`（RXC out delay sel） | 默认 0xa 对应 **RX delay 约 2 ns**；值越大 delay 越大 |
| TX Delay | `ext_reg 0x4002[3:0]` | **0xa** | `RGMII_txc_delay_sel`（TXC in delay sel） | 默认 0xa 对应 **TX delay 约 2 ns**；值越大 delay 越大 |

**Table 39 / Ext_reg 0x4002（p35）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 7:4 | RGMII_rxc_delay_sel | RW | 0xa | RXC out delay sel |
| 3:0 | RGMII_txc_delay_sel | RW | 0xa | TXC in delay sel |

```
write ext_reg 0x4002[7:4] = 4'hx;   /* RX delay，默认 0xa ≈ 2ns */
write ext_reg 0x4002[3:0] = 4'hx;   /* TX delay，默认 0xa ≈ 2ns */
```

> 源文档给出的唯一"推荐值"就是**默认 0xa（≈2 ns）**；具体组合需与 MAC 端 delay 设置配合实测（源文档未给推荐组合表）。改 0x4002 时同样读-改-写，避免动到另一路 delay。

### 6.2 xMII 驱动能力（p35）

驱动能力体现在上升/下降时间：驱动越强能带更大负载，但可能引入 EMI。用 `ext_reg 0x4001` 配置，**值越大驱动越强**：

**Table 40 / Ext_reg 0x4001（p35）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 13:12 | XMII_dr_RGMII | RW | 0x3 | RGMII pad driver strength |
| 5:4 | XMII_dr | RW | 0x2 | xMII interface driver strength control |

（DS p34 还给出 0x4001[7:6] Int_N_Led_Dr 默认 2'b11、[3:2] Mdio_Dr，应用说明未列，改动时保留原值。）

---

## 7. TC8 测试（p36~40）

### 7.1 互操作性测试（p36）

#### 7.1.1 Link-Up Time（p36）
按 OA 相关标准测试 link-up time 时，需先确认 **Tready**（DUT 或 Link Partner 在对应测试场景下 ready 所需时间）。文档未给寄存器/数值判定表。

#### 7.1.2 Signal Quality Level（SQI，p36）
YT8010A **不能直接读 SQI 寄存器**；需读 MSE 换算 SNR，再按 SNR/MSE 范围判 SQI 等级。步骤：

1. 获取 link 状态：`read mii_reg 0x1[2]` —— **该 bit 为 latch low，需读 2 次获取当前状态**；
   - link down → 判 SQI = 0；
   - link up → 读 MSE；
2. 读 MSE：`read ext_reg 0x1005[14:0]`，按下方公式/表换算：

```
SNR = 10 * log10( 32768 / (3 * MSE) )
```

**Table 41 / SQI 与 SNR/MSE 对应关系（p36）**

| SQI | SNR (dB) | MSE |
|---|---|---|
| 0 | SNR < 18 | MSE > 0xad |
| 1 | 18 ≤ SNR < 19 | 0xad ≥ MSE > 0x89 |
| 2 | 19 ≤ SNR < 20 | 0x89 ≥ MSE > 0x6d |
| 3 | 20 ≤ SNR < 21 | 0x6d ≥ MSE > 0x56 |
| 4 | 21 ≤ SNR < 22 | 0x56 ≥ MSE > 0x44 |
| 5 | 22 ≤ SNR < 23 | 0x44 ≥ MSE > 0x36 |
| 6 | 23 ≤ SNR < 24 | 0x36 ≥ MSE > 0x2b |
| 7 | 24 ≤ SNR | 0x2b ≥ MSE |

（自检：MSE=0xad=173 → SNR = 10·log10(32768/(3·173)) ≈ 18.0 dB，与表中 18 dB 边界吻合；0x89=137 → ≈19.0 dB，0x6d=109 → ≈20.0 dB，公式与表自洽。）

**Table 42 / Ext_reg 0x1005（p36）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15 | Reserved | RO | 0x0 | Reserved |
| 14:0 | MSE | RO/SWC | 0x0 | 用于指示链路质量的 MSE 值 |

注意（p36）：
- MSE/SQI 是**瞬时值**，会随噪声波动，**必须在 link up 后读取**；
- 做 SQI 线性度测试建议**多次读取取平均（读 512 次取平均、取整）**；一般维测读 1 次或几次平均即可；
- **SQI < 3 认为链路信号质量较差**，有丢包或 link down 风险。

#### 7.1.3 Cable Diagnostics（CSD，p37~38）——严格按序执行

**步骤（源文档 p37 原序）**：

```
/* 1) 初始化配置 */
write ext_reg 0x4083 = 0x4327;
write ext_reg 0x4082 = 0x0c20;

/* 2) 打开 CSD */
write ext_reg 0x4080 = 0x40cb;

/* 3) Check busy：轮询等待 ext_reg 0x4080[0] 清零（=自清零、测试完成） */
read ext_reg 0x4080[0];

/* 4) 查看结果 */
read ext_reg 0x4084[1:0];       /* 状态判定 */
read ext_reg 0x4085[14:0];      /* 故障点位置，单位 cm */
```

**判定表（0x4084[1:0]，Table 44，p38）**

| 值 | 含义 |
|---|---|
| 2'b00 | normal（正常，差分对阻抗匹配） |
| 2'b01 | 本次 CSD 测试出错（RX 通道忙、未检测到近端回波、或远端回波位置不优于近端且间距不小等）——**不是线缆故障，应重测** |
| 2'b10 | short（短路） |
| 2'b11 | open（开路） |

**Table 43 / Ext_reg 0x4080（p37~38）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15:13 | Small_gap_th | RW | 0x4 | Small_gap_threshold[9:5]。仅当发现远端回波但其补偿后位置不优于近端回波时有效：若两者位置差小于该阈值，则采用远端回波判定的 pair 状态，但 open/short 位置固定按 100 cm 报。实际阈值 = small_gap_th × 96 cm |
| 12:10 | Csd_auto_gain_min | RW | 0x4 | CSD 自动 AGC 增益调整可达到的最小 AGC 增益；实际阈值 = 该值 × 2；仅在 en_csd_manu_gain=0 时有效 |
| 9:4 | Csd_manu_gain | RW | 0xc | CSD 测试期间使用的固定 AGC 增益；仅在 en_csd_manu_gain=1 时有效 |
| 3 | En_csd_manu_gain | RW | 0x1 | 1=CSD 测试用固定 AGC 增益；0=自动调整 AGC 增益 |
| 2 | Csd_tlp_sel | RW | 0x1 | CSD 期间发送 +1 / −1 symbol：1'b1=发 −1 symbol；1'b0=发 +1 symbol |
| 1 | En_inter_pair_chk | RW | 0x0 | 使能 pair 间（inter-pair）状态检查 |
| 0 | En_run_csd | RW | 0x0 | 该 bit **上升沿**启动 CSD；CSD 模块接管 analog 的 ADC/DAC/VGA，检查 pair 内/间状态并写结果；**测试完成后自清零** |

**0x4080 = 0x40cb 的位域拆解（按 Table 43 推导，便于核查）**：0x40cb = 0b0100_0000_1100_1011 →
- bit15:13 = 3'b010 → small_gap_th = 2；
- bit12:10 = 3'b000 → auto_gain_min = 0（本次 bit3=1 走手动增益，此项不生效）；
- bit9:4 = 6'h0c → manu_gain = 0xc（与默认一致，手动增益 12）；
- bit3 = 1 → 使用手动 AGC 增益；
- bit2 = 0 → 发 **+1** symbol（默认是 1=发 −1 symbol，这里被改成 +1）；
- bit1 = 1 → **使能 inter-pair 检查**（默认 0）；
- bit0 = 1 → 启动 CSD。
> 结论：**0x4080 必须整体写 0x40cb，不要自行拼值**；若按位改，会漏掉 inter-pair 检查等关键位。

**Table 44 / Ext_reg 0x4084（p38）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15 | Csd_in_process | RO | 0x0 | 1=CSD 进行中 |
| 14:2 | Reserved | RO | 0x0 | 保留（源文档此处描述误抄了 Csd_auto_gain_min 的文字） |
| 1:0 | Self_st_0 | RO | 0x0 | CSD 状态：00=normal；01=错误；10=short；11=open |

**Table 45 / Ext_reg 0x4085（p38）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15 | Reserved | RO | 0x0 | Reserved |
| 14:0 | Self_dmg_loc | RO | 0x0 | pair 内损坏位置，单位 **cm** |

**测试条件（p37 Note）**：测试时**对端不可发送信号，需要把对端配置为 Slave**（配置方法见 5.3）。

### 7.2 PMA 测试（p38~40）

测试时需把 PHY 配到对应测试模式（两步：先 set、再 enable）：

| Test mode | 设置 | 使能 |
|---|---|---|
| Test mode 1 | `write ext_reg 0x1000 = 0x8428` | `write ext_reg 0x1000 = 0xa428` |
| Test mode 2 | `write ext_reg 0x1000 = 0x8828` | `write ext_reg 0x1000 = 0xa828` |
| Test mode 4 | `write ext_reg 0x1000 = 0x9028` | `write ext_reg 0x1000 = 0xb028` |
| Test mode 5 | `write ext_reg 0x1000 = 0x9428` | `write ext_reg 0x1000 = 0xb428` |

**Table 46 / Ext_reg 0x1000（p39）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 13 | Test_mode_en | RW | 0x0 | 0=disable；1=enable test mode |
| 12:10 | Test_mode | RW | 0x0 | 000=no test mode；001=mode1；010=mode2；100=mode4；101=mode5；其它保留 |

**参数优化（p39~40）**：
- ±Vout 差分输出电压：`ext_reg 0x25[3:0]`（细调，值越大输出幅值越大，Table 47 默认 0x7）+ `ext_reg 0x1033[12:10]`（粗调，值越大越大，Table 48 默认 0x2）；
- PSD 也通过 `ext_reg 0x25` 与 `ext_reg 0x1033` 调整输出幅值；
- **Return loss 和 MDI mode conversion loss 测试需把 PHY 配为 Slave**（p40）。

---

## 8. TC10 休眠/唤醒（p41~42）

### 8.1 EN / WAKE / INH Pin（p41，Table 49）

| Pin | 方向 | 行为 |
|---|---|---|
| EN | 输入 | 本地 MAC 控制：**上升沿 → 唤醒（INH 输出高）**；**下降沿 → 进入 Sleep（INH 输出低）** |
| WAKE | 输入 | 本地 MAC 通过此 pin **上升沿**唤醒 PHY（INH 输出高） |
| INH | 输出 | PHY 进入 sleep → 输出**低**；normal/唤醒 → 输出**高** |

> Note（p41）：不使用 EN 时，用 4.7 kΩ 上拉到 VDD33_AUX。

### 8.2 进入 Sleep Mode（p41）

两种方式：
1. **本地 MAC 控制 EN pin** 使 PHY 进 sleep。此时需上层协议协商保证本地 PHY 与 Link partner **同时**进 sleep；否则 link partner 发的 WUP 会让本地 PHY 的 remote wakeup 电路把 PHY 唤醒，导致进 sleep 失败。协商协议由用户自定义。
2. **通过协商让 link up 双方同时进 sleep**（TC10 握手）：
   - DUT 与 Link partner 都配置 `en_sleep_cap`：`write ext_reg 0x1007[11] = 1'b1`；
   - DUT 或 Link partner 发起 `sleep_request`：`write ext_reg 0x1007[14] = 1'b1`。
   - （另：`ext_reg 0x1007[12] Sleep_mode_en` = 直接进 sleep，p42 Table 51；`[13] Loc_sleep_abort` 中止协商。）

### 8.3 Wake Up（p41~42）

两种唤醒：
- **本地唤醒**：本地 MAC 通过 EN 或 WAKE pin 上升沿唤醒本地 PHY（见 8.1）。
- **远程唤醒**：Link partner 通过 MDI 发 WUP 唤醒 DUT。

本地 PHY 唤醒后，可通过 MDI 发 WUP 唤醒 Link partner：
- 若为 **Master**：本地 PHY 唤醒后，MDI 会发 IDLE 信号唤醒 Link partner（无需配置）；
- 若为 **Slave**：配置 `link_control = 0`、`loc_wake_req = 1`，PHY 将发 WUP 唤醒 Link partner（**顺序固定**）：

```
write ext_reg 0x1000[15] = 1'b0;    /* link_control = 0，先关 link */
write ext_reg 0x1007[11] = 1'b1;    /* en_sleep_cap = 1 */
write ext_reg 0x1007[15] = 1'b1;    /* loc_wake_req = 1，发 WUP 唤醒对端 */
```

**Table 50 / Ext_reg 0x1000（p42）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15 | Link_control | RW | 0x1 | 0=disable；1=enable |

**Table 51 / Ext_reg 0x1007（p42）**

| Bit | Symbol | Access | Default | 说明 |
|---|---|---|---|---|
| 15 | Loc_wake_req | RW SC | 0x0 | 向 link partner 发送 WUP 或 wake up 命令 |
| 14 | Loc_sleep_req | RW SC | 0x0 | 启动 LP 握手流程 |
| 13 | Loc_sleep_abort | RW SC | 0x0 | 中止 LP 握手流程 |
| 12 | Sleep_mode_en | RW | 0x0 | 直接进入 sleep 模式 |
| 11 | En_sleep_cap | RW | 0x0 | 使能 sleep 功能 |
| 10 | Bypass_power_control | RW | 0x0 | Bypass 整个电源控制管理 |
| 9:4 | Lps_recv_th | RW | 0x5 | LPS 命令接收阈值 |
| 3:0 | Wake_recv_th | RW | 0xa | Wake 命令接收阈值 |

---

## 9. IEEE 802.1AS（PTP）配置（p43~55）

YT8010A 支持 IEEE 802.1as，硬件层面支持**两路 PTP GPIO**（SYNC_IO pin33、SYNC_IN pin34）。

### 9.1 初始化配置

#### 9.1.1 时钟配置（p43~44，Table 52）

全部字段在 `ext_reg 0x3000`：

| Bit | Symbol | Access | Default | 配置 |
|---|---|---|---|---|
| 8 | En_gate_1588 | RW | 0x1 | 使能 1588 时钟域 gating。**要打开 PTP 时钟：`write 0x3000[8]=1'b0`**（默认 1 是门控关） |
| 7:5 | GPIO_mode_sel | RW | 0x1 | PTP_GPIO 模式：3'b000=Mode1；3'b011=Mode2；3'b100=Mode3；3'b111=Mode4；其它保留（见表 74） |
| 4 | BP_1588 | RW | 0x0 | 0=PTP 时间戳引擎正常工作；1=Bypass IEEE1588v2 功能。**须写 0** |
| 3:2 | RTC_clk_sel | RW | 0x0 | RTC 时钟源：00=ADC clock（rotator 后）；01=DAC clock；10=ADC clock（rotator 前）；11=SYNC_IN（外部时钟源） |
| 1:0 | PTP_clk_type | RW | 0x0 | 00=Ordinary/boundary two-step；01=Ordinary/boundary one-step；10=Transparent two-step；11=Transparent one-step |
| 15:11 / 10:9 | Reserved | RO / RW | 0x0 | 保留 |

时钟源频率：ADC/DAC clock = **66.66 MHz**（p43）。

**初始化顺序（p43）**：

```
write ext_reg 0x3000[1:0] = 2'bxx;   /* PTP clock 模式 */
write ext_reg 0x3000[3:2] = 2'bxx;   /* RTC 时钟源 */
write ext_reg 0x3000[4]   = 1'b0;    /* BP1588 关闭（正常工作） */
write ext_reg 0x3000[8]   = 1'b0;    /* Enable PTP clock（解除门控） */
```

> Note（p43）：选外部时钟源（`2'b11 = SYNC_IN`）时，**必须把 PTP_GPIO 配为 Mode2**（见 9.3）。

#### 9.1.2 RTC 初始化（p44~45）——顺序：step → 起始时间 → load

1. **设置 RTC step**：RTC step = 1/f_RTC（单位 ns），写入 `ext_reg 0x3040~0x3041`：
   - 整数部分 → `0x3040[15:10]`（6 bit）；
   - 小数部分高位 → `0x3040[9:0]`（10 bit）；小数部分低位 → `0x3041[15:0]`（16 bit）；合计 26 bit。

   **示例（66.66 MHz → step=15 ns）**：
   ```
   write ext_reg 0x3040 = 0x3c00;    /* 整数部分 15 = 0b001111 放到 [15:10] */
   write ext_reg 0x3041 = 0x0000;    /* 小数部分 0 */
   ```
   小数部分换算：小数 × 2^26，取整数部分转 16 进制。例：0.666 → 0.666×2^26 = 44694503.424 → 取 44694503 = 0x02A9FBE7 →
   ```
   write ext_reg 0x3040[9:0] = 0x2a9;
   write ext_reg 0x3041      = 0xfbe7;
   ```
   （源文档此处的"226"为 2 的 26 次方，上标丢失，见附录 B。）

2. **设置 RTC 起始时间**（MAC 把当前系统时间写入 PHY）：
   ```
   write ext_reg 0x3061 = <秒 msb>;   /* 秒域 0x3061(msb)、0x3062(lsb) */
   write ext_reg 0x3062 = <秒 lsb>;
   write ext_reg 0x3064 = <ns msb>;   /* 纳秒域 0x3064(msb)、0x3065(lsb) */
   write ext_reg 0x3065 = <ns lsb>;
   ```
   例（2023-01-01 00:00:00 = 1672531200 s = 0x63B0CD00）：
   ```
   write ext_reg 0x3061 = 0x63b0;
   write ext_reg 0x3062 = 0xcd00;
   ```

3. **Load RTC 开启计时**：
   ```
   write ext_reg 0x3060[0] = 1'b1;    /* Load_RTC，自清零 */
   ```
   起算后可用 `ext_reg 0x3049~0x304a` 读当前 RTC 时间，验证初始化是否成功。

> **Note（p44）**：若使用**内部时钟**，PHY link down 后需要**重新 load RTC 起始时间**，否则时间会从 0 s 重新开始。

**Table 53~59（p45）**

| 寄存器 | 位域 | 说明 |
|---|---|---|
| 0x3040 | 15:10 RTC_step[31:26]；9:0 RTC_step[25:16] | RTC step 整数部分高位 / 小数部分高 10 bit |
| 0x3041 | 15:0 RTC_step[15:0] | RTC step 小数部分低 16 bit |
| 0x3060 | 1 Clear_RTC（RW SC）；0 Load_RTC（RW SC） | 置 1 清 RTC 为 0 / 加载 RTC_Preload_Val 到 RTC；均自清零、读回 0 |
| 0x3061 | 15:0 RTC_preload_val[63:48] | 秒域高 16 bit |
| 0x3062 | 15:0 RTC_preload_val[47:32] | 秒域低 16 bit |
| 0x3064 | 15:0 RTC_preload_val[31:16] | 纳秒域高 16 bit |
| 0x3065 | 15:0 RTC_preload_val[15:0] | 纳秒域低 16 bit（源文档描述写成 MSB，疑似笔误） |

#### 9.1.3 RTC Update（p46）

1. 本地时钟与主时钟相差过大：直接重写起始时间后 **load RTC**（`0x3060[0]=1`）；
2. 或用快速补偿：算出与主时钟的偏差，**按序**写入并应用：

```
write ext_reg 0x3042 = <OFFSET_NANO msb>;   /* 0x3042(msb), 0x3043(lsb) */
write ext_reg 0x3043 = <OFFSET_NANO lsb>;
write ext_reg 0x3045 = <OFFSET_SEC  msb>;   /* 0x3045(msb), 0x3046(lsb) */
write ext_reg 0x3046 = <OFFSET_SEC  lsb>;
write ext_reg 0x3047[0] = 1'b1;             /* 应用 OFFSET_SEC / OFFSET_NANO 调整 RTC */
```

| Table | 寄存器 | 说明 |
|---|---|---|
| 60/61 | 0x3042 / 0x3043 | Offset_nano[31:16] / [15:0]（纳秒偏移） |
| 62/63 | 0x3045 / 0x3046 | Offset_sec[31:16] / [15:0]（秒偏移） |

### 9.2 时间戳和中断（p46~49）

#### 9.2.1 时间戳（p46~47）

gPTP 事件报文收发经过 PHY 产生高精度时间戳，上层读寄存器取时间，用于系统间 delay 计算和 gPTP 报文时间戳嵌入。

| 时间戳 | 寄存器 | 说明 |
|---|---|---|
| **TX egress timestamp** | `ext_reg 0x3026~0x3029` | 秒域 0x3026~0x3027，纳秒域 0x3028~0x3029（0x3026/[47:32]、0x3028/0x3029 见 Table 68~71） |
| **RX ingress timestamp** | `ext_reg 0x3016~0x3019` | 秒域 0x3016~0x3017，纳秒域 0x3018~0x3019（Table 64~67） |

读数顺序建议：先读秒、再读纳秒（与描述一致）；均为 RO。

#### 9.2.2 中断（p48~49）

中断基本配置见 **5.5 中断**；1588 中断还需：

```
/* 1) 1588 中断开启（按序） */
write ext_reg 0x3086 = 0x1ff;   /* TX 侧 9:0 各报文类型中断使能 */
write ext_reg 0x3087 = 0x1ff;   /* RX 侧 9:0 各报文类型中断使能 */
write mii_reg 0x12    = 0x180;  /* 通用中断 mask: bit8=RX PTP, bit7=TX PTP */

/* 2) 中断状态获取 */
read mii_reg 0x13[8:7];
/*  bit8 = 1：PHY 收到 1588 报文；bit7 = 1：PHY 发出 1588 报文 */
```

**Table 72 / Ext_reg 0x3086（TX 侧中断使能，p48，默认全 0）**：bit9 TX_manage_int_en；bit8 TX_signal_int_en；bit7 TX_announce_int_en；bit6 TX_PRSP_FU_int_en（Pdelay_Resp_Follow_Up）；bit5 TX_delay_resp_int_en；bit4 TX_follow_up_int_en；bit3 TX_pdelay_resp_int_en；bit2 TX_pdelay_req_int_en；bit1 TX_delay_req_int_en；bit0 TX_sync_int_en（源文档 bit0 描述误抄为 Pdelay_Resp_Follow_Up，实际为 Sync）。

**Table 73 / Ext_reg 0x3087（RX 侧中断使能，p48~49，默认全 0）**：bit9 RX_manage_int_en；bit8 RX_signal_int_en；bit7 RX_announce_int_en；bit6 RX_PRSP_FU_int_en；bit5 RX_delay_resp_int_en；bit4 RX_follow_up_int_en；bit3 RX_pdelay_resp_int_en；bit2 RX_pdelay_req_int_en；bit1 RX_delay_req_int_en；bit0 RX_sync_int_en。

### 9.3 PTP GPIO 应用（p49~55）

引脚：**SYNC_IO = pin33**、**SYNC_IN = pin34**。支持 PPS in、PPS out、trigger out、event capture、RTC 从外部取时钟。

**Table 74 / PTP_GPIO 配置（p49）**

| Mode | SYNC_IN | SYNC_IO |
|---|---|---|
| 1 | Input：1PPS_in | Output：1PPS_out |
| 2 | Input：1PPS_in | Input：Reference clock input |
| 3 | Input：Event | Output：Trigger |
| 4 | Input：1PPS_in | Input：TOD |

模式选择：`write ext_reg 0x3000[7:5]` → 3'b000=Mode1；3'b011=Mode2；3'b100=Mode3；3'b111=Mode4；其它保留。

#### 9.3.1 PPS Out（p49）

```
write ext_reg 0x3000[7:5] = 3'b000;   /* Mode1 */
```
SYNC_IO 输出 **1 Hz 方波**，**上升沿与内部时钟整秒对齐**。

#### 9.3.2 Trigger Out（p50~52）

```
/* 1) SYNC_IO 配为 trigger out */
write ext_reg 0x3000[7:5] = 3'b100;   /* Mode3 */
/* 2) 设置触发时刻：0x30a4/0x30a5 = 秒域，0x30a6/0x30a7 = 纳秒域 */
write ext_reg 0x30a4 = <sec msb>;
write ext_reg 0x30a5 = <sec lsb>;
write ext_reg 0x30a6 = <ns msb>;
write ext_reg 0x30a7 = <ns lsb>;
/* 3) 配置输出模式（整体写 0x30a0） */
write ext_reg 0x30a0 = 0x109;   /* Rise   */
write ext_reg 0x30a0 = 0x119;   /* Fall   */
write ext_reg 0x30a0 = 0x129;   /* Pulse  */
write ext_reg 0x30a0 = 0x149;   /* Toggle */
/* 4) 查询状态 */
read ext_reg 0x30a1;            /* 0x2=active；0x1=finish；0x9=error */
```

**0x30a0 写值位域拆解（按 Table 75 推导）**：bit8 Trig0_start=1 + bit3 Trig0_int_en=1 + bit0 Trig0_enable=1，bit6:4 = pattern（000=rise、001=fall、010=pulse、011=waveform、100=toggle）。故 0x109=rise、0x119=fall、0x129=pulse、0x149=toggle，与源文档一致。

**Table 75 / Ext_reg 0x30a0（p50）**：bit8 Trig0_start（1=开始触发时间戳）；bit7 Trig0_if_late（1=立即触发）；bit6:4 Trig0_pattern；bit3 Trig0_int_en；bit2 Trig0_force_value（1=强制输出固定值）；bit1 Trig0_force_en（1=强制触发完成）；bit0 Trig0_enable（1=enable）。

**Table 76 / Ext_reg 0x30a1（p50~51）**：bit3:2 Trig0_error；bit1 Trig0_active；bit0 Trig0_finished。

| Table | 寄存器 | 说明 |
|---|---|---|
| 77 | 0x30a4 | Trig0_time[63:48]（秒高 16 bit） |
| 78 | 0x30a5 | Trig0_time[47:32]（秒低 16 bit） |
| 79 | 0x30a6 | Trig0_time[31:16]（纳秒高 16 bit） |
| 80 | 0x30a7 | Trig0_time[15:0]（纳秒低 16 bit） |

时序：Trigger 上升沿输出波形见 Figure 6（p52）：在 Trig_Time 时刻 trigger_active 拉高、trigger_finished 置位、输出翻转。

#### 9.3.3 Event Capture（p52~55）

采集到外部事件时产生精确时间戳（`0x30b4~0x30b7`）与状态（`0x30b1`）；单/多事件、上升/下降沿由 `0x30b0` 配置。**单事件捕获仅捕获第一个事件；多事件捕获仅捕获最后一个事件**（p52）。

```
/* 1) SYNC_IN 配为 event input */
write ext_reg 0x3000[7:5] = 3'b100;   /* Mode3 */
/* 2) 配置单/多事件 + 上升/下降沿（整体写 0x30b0[3:0]） */
write ext_reg 0x30b0[3:0] = 0xa;      /* 单一事件上升沿 */
write ext_reg 0x30b0[3:0] = 0x6;      /* 单一事件下降沿 */
write ext_reg 0x30b0[3:0] = 0x8;      /* 多事件上升沿   */
write ext_reg 0x30b0[3:0] = 0x4;      /* 多事件下降沿   */
/* 3) 读事件状态与时间戳 */
read ext_reg 0x30b1;                  /* bit0=Event detected, bit1=Event edge, bit2=Mult Event */
read ext_reg 0x30b4~0x30b7;           /* 秒域 0x30b4/0x30b5，纳秒域 0x30b6/0x30b7 */
```

0x30b0 写值拆解（Table 81）：0xa=bit3(det_r)+bit1(single_capture)→单事件上升沿；0x6=bit2(det_f)+bit1→单事件下降沿；0x8=bit3（single=0）→多事件上升沿；0x4=bit2（single=0）→多事件下降沿。

**Table 81 / Ext_reg 0x30b0（p53）**：bit4 Event0_int_en；bit3 Event0_en_det_r（检测上升沿）；bit2 Event0_en_det_f（检测下降沿）；bit1 Event0_single_capture（1=单事件捕获）；bit0 Event0_clr_st（1=清事件相关状态）。

**Table 82 / Ext_reg 0x30b1（p53）**：bit6:3 Event0_missed_cnt（丢失事件计数）；bit2 Event0_mult_event；bit1 Event0_edge_is_f_r；bit0 Event0_detected。

**Table 83~86（p53）**：0x30b4=Event0_ts[63:48]（秒高）、0x30b5=[47:32]（秒低）、0x30b6=[31:16]（纳秒高）、0x30b7=[15:0]（纳秒低）。

事件时间戳行为：Figure 7（单事件，只出 TS0）、Figure 8（多事件上升沿，出 TS0/TS1…TSN）、Figure 9（多事件下降沿）、Figure 10（多事件上升+下降沿）（p54~55）。

---

## 附录 A. 配置序列汇总（顺序 + 软复位点）

> 规则：**任何"需软复位生效"的配置（xMII 模式、Master/Slave），必须在其后写 `mii_reg 0x0[15]=1`**；软复位会清掉未落地的依赖项，因此应把"改模式/改主从"集中在初始化早期、复位之后再做依赖它的配置（如 1588、中断、回环）。

| # | 序列 | 顺序要点 | 页码 |
|---|---|---|---|
| A1 | 上电初始化 | reset 释放 ≥10 ms 后 → 0x1023 → 0x1000[7]=0 → 0x101d/1e/1f → 0x4083/0x4082 → 训练组 → **最后 mii 0x0[15]=1** | p19 |
| A2 | xMII 模式 | 读-改-写 0x4000[15:13] → **软复位 mii 0x0[15]=1** | p23 |
| A3 | Master/Slave | 写 0x1000[9] → **软复位 mii 0x0[15]=1** | p24~25 |
| A4 | 中断 | 0x4001[14]=1 → 写 mask 0x12 / 0x16 → 事件后读 0x13 / 0x17（读即清） | p26~28 |
| A5 | Internal Loopback | mii 0x0[14]=1 | p25 |
| A6 | External Loopback | 先 0x1000[9]=1（Master）→ 再 0x4000[12]=1 | p25 |
| A7 | Remote Loopback | 0x4000[11]=1 | p26 |
| A8 | CSD 线缆诊断 | 0x4083、0x4082 → 0x4080=0x40cb → 轮询 0x4080[0]=0 → 0x4084[1:0] / 0x4085[14:0] | p37 |
| A9 | PTP 时钟+RTC | 0x3000[1:0]/[3:2]/[4]=0/[8]=0 → 0x3040/0x3041（step）→ 0x3061/0x3062、0x3064/0x3065（起始）→ **0x3060[0]=1 load** → 读 0x3049/0x304a 验证 | p43~45 |
| A10 | RTC 补偿同步 | 0x3042/0x3043、0x3045/0x3046 → **0x3047[0]=1 应用** | p46 |
| A11 | 1588 中断 | 0x3086=0x1ff → 0x3087=0x1ff → mii 0x12=0x180 → 读 mii 0x13[8:7] | p48 |
| A12 | Trigger Out | 0x3000[7:5]=3'b100 → 0x30a4~0x30a7 → 0x30a0=0x109/0x119/0x129/0x149 → 轮询 0x30a1 | p50 |
| A13 | Event Capture | 0x3000[7:5]=3'b100 → 0x30b0[3:0]=0xa/0x6/0x8/0x4 → 0x30b1 状态 → 0x30b4~0x30b7 时间戳 | p52 |
| A14 | Slave 本地唤醒发 WUP | 0x1000[15]=0 → 0x1007[11]=1 → 0x1007[15]=1 | p41~42 |
| A15 | 进 Sleep | 0x1007[11]=1（en_sleep_cap）→ 0x1007[14]=1（发起协商）或 0x1007[12]=1（直接进） | p41~42 |
| A16 | PMA 测试模式 | 0x1000=0x8428/0x8828/0x9028/0x9428（set） → 0x1000=0xa428/0xa828/0xb028/0xb428（enable） | p38~39 |
| A17 | 包生成器 | 0x40a1 长度 → 0x40a2 数量 → 0x40a0 启动/停止（位域见附录 B 疑点） | p29 |

---

## 附录 B. 源文档疑点 / 待确认（不要照抄成"事实"）

1. **`ext_reg 0x70[1:0]=2'b11`** 描述为 1.15 V，与 2'b01 重复；正常应为无效码或另一档位。写 1.2 V 时用默认 00 即可，勿用 11（p24）。
2. **`ext_reg 0x3065`** 描述为"MSB 16 bits of nanosecond field"，与 0x3064（MSB）矛盾，应为 LSB（p45 Table 59）。
3. **`ext_reg 0x3086` bit0** 描述文字"Pdelay_Resp_Follow_Up"与其符号 `TX_sync_int_en` 不符，应为 Sync（p48）。
4. **`ext_reg 0x4084[14:2]` Reserved** 的描述文字误抄了 Csd_auto_gain_min（p38）。
5. **9.1.2 "小数部分*226"** 应为 2^26（上标丢失）；示例 0.666×2^26=44694503.424 与 0x2A9FBE7 自洽（p44）。
6. **SQI 表引用编号错位**：正文写"对照 Table 40 换算 SQI"，实际 SQI 对应表是 **Table 41**（Table 40 是 0x4001 驱动能力）（p36）。
7. **5.1 正文模式列表不全**：正文只列 000/001/010/110，Table 4 含 100=REMII、111=Scan，Table 6 含 100=REMII；以 Table 6 位域为准（p21、p23）。
8. **包生成器启动步骤与 Table 16 位域存在歧义**：p29 写 `0x40a0[15:13]=3'b100` 再 `[12]=1`；但 Table 16 中 bit15=Pkg_chk_en、bit14=Pkg_en_gate、bit13=Bp_pkg_gen、bit12=Pkg_gen_en，按字面 bit15=1 是打开 checker 而非 generator。需要实测确认正确写值（p29~30）。
9. **LED 默认指示行为未定义**：应用说明只说明 pin5 默认是 LED（`0x4001[14]=0`）、LED 功能与中断复用、OD 低有效；**LED 的闪烁/指示定义（link/activity 等）本手册未给出**，需查其它文档或找 FAE 确认（p26、DS p11）。
10. **RX/TX delay 未给推荐组合**：只给默认 0xa≈2 ns 与"值越大延时越大"；与 MAC 侧 delay 的配合需实测（p35）。
11. **回环退出序列未给**：仅给进入配置；退出按清位处理，未在文档中定义（p25~26）。
12. **应用说明只覆盖 0x4001 的 bit14、13:12、5:4**；bit7:6（Int_N_Led_Dr）、bit3:2（Mdio_Dr）只见于 DS p34，改 0x4001 时务必读-改-写。
13. **`ext_reg 0x3000[7:5]` 复位默认值为 0x1（3'b001）**，但 Table 52 列出的有效编码只有 000/011/100/111，001 属 Reserved；因此 PTP_GPIO 模式必须显式写入，不能依赖默认值（p43、p49）。
14. **链路相关中断存在两套**：通用中断（mii 0x12/0x13，bit11 link_failed / bit10 link_succeed）与专用中断（mii 0x16/0x17，bit7 link_status_change）都能反映 link 变化；上层按需选一套，避免重复处理（p27~28）。

---

## 附录 C. 本文涉及的寄存器索引（按地址）

| 地址 | 类型 | 用途 | 页码 |
|---|---|---|---|
| mii 0x00 | mii | 标准控制寄存器；bit15=soft reset，bit14=internal loopback | p19/p25 |
| mii 0x01 | mii | 标准状态寄存器；bit2=link（latch low，读 2 次） | p36 |
| mii 0x0D / 0x0E | mii | MMD Access Control / Data | p13~16 |
| mii 0x12 / 0x13 | mii | 通用中断 mask / 状态（RC） | p27 |
| mii 0x16 / 0x17 | mii | 专用（Sleep/Wake）中断 mask / 状态（RC） | p28 |
| mii 0x1E / 0x1F | mii | ext_reg 地址 / 数据 | p12 |
| ext 0x25 | ext | Main DAC 输出幅值细调（PMA） | p39 |
| ext 0x70 / 0x71 | ext | 1.2 V LDO / OVDD 电压配置 | p23~24 |
| ext 0x1000 | ext | bit15 link_control、bit13 test_mode_en、bit12:10 test_mode、bit9 master/slave、bit7（初始化序列中写 0） | p24~25, p39, p42 |
| ext 0x1004 | ext | link fail 计数 | p29 |
| ext 0x1005 | ext | MSE（SQI 换算） | p36 |
| ext 0x1007 | ext | Sleep/Wake 控制 | p42 |
| ext 0x1014/0x1017/0x1019/0x101d/0x101e/0x101f/0x1023/0x1026/0x1027/0x1038 | ext | 初始化专用值（见第 3 章） | p19 |
| ext 0x1033 | ext | DAC 幅值粗调（PMA） | p39 |
| ext 0x3000 | ext | PTP 时钟/GPIO 模式 | p43~44, p49 |
| ext 0x3016~0x3019 | ext | RX ingress 时间戳 | p46~47 |
| ext 0x3026~0x3029 | ext | TX egress 时间戳 | p46~47 |
| ext 0x3040~0x3043, 0x3045~0x3047 | ext | RTC step / offset 调整 | p45~46 |
| ext 0x3049~0x304a | ext | 当前 RTC 时间（校验） | p44 |
| ext 0x3060~0x3065 | ext | RTC load/clear、preload 时间 | p45 |
| ext 0x3086 / 0x3087 | ext | 1588 TX/RX 中断使能 | p48~49 |
| ext 0x30a0 / 0x30a1 / 0x30a4~0x30a7 | ext | Trigger out 配置/状态/触发时刻 | p50~51 |
| ext 0x30b0 / 0x30b1 / 0x30b4~0x30b7 | ext | Event capture 配置/状态/时间戳 | p53 |
| ext 0x4000 | ext | bit15:13 MII_mode、bit12 external loopback、bit11 remote loopback | p23, p25~26 |
| ext 0x4001 | ext | bit14 int/led 选择、bit13:12 / bit5:4 驱动能力 | p26, p35 |
| ext 0x4002 | ext | RGMII RX/TX delay | p35 |
| ext 0x4080 / 0x4082 / 0x4083 / 0x4084 / 0x4085 | ext | CSD 控制/初始化/状态/故障位置 | p37~38 |
| ext 0x40a0~0x40b6 | ext | 包生成器 / 收发包统计 | p29~34 |
