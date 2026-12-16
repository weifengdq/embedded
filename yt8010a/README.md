# YT8010A

- [YT8010A](#yt8010a)
  - [简介](#简介)
  - [实物](#实物)
  - [硬件设计与原理图](#硬件设计与原理图)
  - [单板接线](#单板接线)
  - [CubeMX / 时钟 / RMII2](#cubemx--时钟--rmii2)
  - [工程与构建烧录](#工程与构建烧录)
  - [直接烧录验证 (预编译 hex)](#直接烧录验证-预编译-hex)
  - [PHY 初始化序列](#phy-初始化序列)
  - [寄存器访问方式](#寄存器访问方式)
  - [实测: 识别与链路](#实测-识别与链路)
  - [实测: 网络连通性与吞吐](#实测-网络连通性与吞吐)
  - [nINT / LED 专题](#nint--led-专题)
  - [实测: 诊断 SQI / 统计](#实测-诊断-sqi--统计)
  - [实测: 线缆诊断 CSD](#实测-线缆诊断-csd)
  - [实测: 三种 Loopback](#实测-三种-loopback)
  - [实测: 包生成器 / 收发包统计](#实测-包生成器--收发包统计)
  - [实测: 中断](#实测-中断)
  - [实测: 主从角色 / xMII 模式 / 时钟延时](#实测-主从角色--xmii-模式--时钟延时)
  - [实测: Jumbo 与长帧](#实测-jumbo-与长帧)
  - [实测: standby 与 sleep](#实测-standby-与-sleep)
  - [实测: PTP / 802.1AS 寄存器](#实测-ptp--8021as-寄存器)
  - [命令列表](#命令列表)
  - [复跑测试](#复跑测试)
  - [风险 假设 未测试项](#风险-假设-未测试项)
  - [文件结构](#文件结构)
  - [购买与交流](#购买与交流)

## 简介

裕太微电子 (Motorcomm) **YT8010A** 单口 **100BASE-T1** 车载以太网 PHY:

- 符合 IEEE 802.3bw 100BASE-T1, 全双工, 快速建链, AEC-Q100 Grade 1 (-40~125℃)
- 支持 MII / RMII / RGMII / REMII, 3.3V 或 2.5V xMII 电平
- Clause 22 MDIO 管理, 扩展寄存器 (ext_reg) 与 MMD (Clause 45) 访问
- 自适应均衡, 回声消除, 极性检测与自动纠正, cable diagnostics (CSD)
- 内置包生成器 / 收发包统计, 三种环回 (internal/external/remote)
- 支持 TC10 睡眠/唤醒, 远程唤醒, IEEE 802.1AS (PTP), Jumbo (手册 16KB, ext 0x4000[5] 写 18KB)
- QFN36 6x6mm, 单 3.3V 供电 + 内部 LDO (需外部 PNP) 产生 1.2V

本工程: **STM32H723ZG + YT8010A 最小系统板**, RMII2 直连 (PHY 输出 50MHz REF_CLK),
裸机 lwIP, 静态 IP 192.168.0.68, UDP echo 端口 7, TCP iperf2 server 端口 5001,
LPUART1 921600 的 letter-shell 命令行, 覆盖 YT8010A 手册/应用说明中的主要特性测试。

资料 (Motorcomm 官方 PDF 属原厂版权资料, 未随仓库分发; 仓库内只放本板原理图):

| 文件 | 说明 |
| :--- | :--- |
| `yt8010a_sch.pdf` | 本最小系统板真实原理图 (PDF) |
| `docs/yt8010a_board_hardware.md` | 本板硬件说明 (电源/晶振/strap/LED/MDI/排针) |
| `docs/yt8010a_register_map.md` | YT8010A 寄存器/时序参考 (带页码, 69 张表) |
| `docs/yt8010a_app_notes.md` | 应用说明 V1.3 摘要 + 配置序列 |
| `docs/yt8010a_refdesign.md` | Motorcomm 官方参考设计 (V1.5) 原理图解读 |

## 实物

| 单个板子 (白底) | 单个板子 | 6 个板子 |
| :---: | :---: | :---: |
| ![single white](README.assets/yt8010a-1.jpg) | ![single](README.assets/yt8010a-2.jpg) | ![6pcs](README.assets/yt8010a-6pcs.jpg) |

板子 = STM32H723 最小系统板 + YT8010A 100BASE-T1 PHY; 2x7 2.54mm 排针引出
RMII + MDC/MDIO + 复位 + nINT + 3V3/GND, 100BASE-T1 由 2-pin 连接器引出.

## 硬件设计与原理图

### 最小系统板原理图

本板真实原理图见 [yt8010a_sch.pdf](yt8010a_sch.pdf), 逐网络说明见
[docs/yt8010a_board_hardware.md](docs/yt8010a_board_hardware.md)。

![yt8010a schematic](README.assets/yt8010a-sch.png)

PHY + strapping + LED 区:

![phy](README.assets/yt8010a-sch-phy.png)

MDI (隔直/CMC/连接器) 区:

![mdi](README.assets/yt8010a-sch-mdi.png)

### 与 Motorcomm 官方参考设计 (V1.5) 的差异

官方参考设计 (Motorcomm YT8010A Reference Design V1.5) 与手中最小系统板是两个不同设计,
本仓库只附带本板原理图; 官方参考设计的解读见
[docs/yt8010a_refdesign.md](docs/yt8010a_refdesign.md)。

![official refdesign](README.assets/yt8010a-refdesign-official.jpg)

| 项目 | Motorcomm 官方参考设计 V1.5 | 本最小系统板 |
| :--- | :--- | :--- |
| 1.2V 电源 | 内部 LDO + 外置 PNP (FMMT723QTA) | 内部 LDO + 外置 PNP **Q1 SS8550** (可替 FMMT723QTA); 外部 LDO **U2 位 NC** |
| 供电 | 3V3 主 + VDD33_AUX 常电 | 单 3V3, VDD33_AUX 经 FB1 由 3V3 供 (无独立常电, 不适合 TC10 休眠) |
| OVDD/RMII IO | 3V3 | 3V3 经 FB2 供 OVDD_RMII |
| 晶振 | 25MHz 无源 + 负载电容 | 25MHz **X322525MOB4SI** + **C17/C18 20pF** |
| xMII / PHY 地址 | RGMII(110b) / addr=2 / slave | **RMII2(001) / addr=2 / slave** (实测 ext 0x4000=0x2000) |
| LED/nINT | 3V3—R9 1K—D2—pin5, R8 4.7K 上拉 NC, nINT 不接 MAC | 3V3—**R15 5.1K—LED1 KT-0603W**—pin5, **R8 NC**, nINT 引到 2x7 排针 |
| MDI | CMC + 预留 LPF + 隔直 + Mini50 | **C19/C20 100nF/50V 隔直 + L1 ACT1210L-201-2P-TL00 CMC + J1 2-pin**; MOV1/MOV2 NC |
| 对外接口 | 2x7 排针 | **H1 PZ2.54-2X7P** (RMII/MDC/MDIO/nRST/nINT/3V3/GND) |

### 硬件要点

- **电源**: 单 3V3 输入; `VDD33_MAIN`/`VDD33_DAC`/`VDD33_AUX` 由 3V3 供
  (AUX 经 FB1 BLM18PG121SN1D 滤波); `OVDD_RMII` 经 FB2 由 3V3 供;
  1.2V (`AVDDL`/`DVDDL`) 由内部 LDO + 外置 PNP **Q1 SS8550** 产生, 经 FB3 滤波;
  `R2 2.4K` 为 RBIAS; `U2` 是外部 1.2V LDO 备选位 (**NC, 未贴**)
- **晶振**: 25MHz 无源 `X1 X322525MOB4SI`, 负载电容 `C17/C18 20pF`
- **Strapping**: 实测上电为 **PHYAD=2 / Slave / RMII2(REF_CLK 输出)**;
  原理图注释 "PHYAddr=00000+PHYA[0]+1=2"、"RMII2 模式, 输出 50MHz 给 MCU"、
  "[2:0]=3'b001: RMII2 (REF_CLK output)"、"0 Slave, 1 Master";
  相关电阻: R6/R10/R11/R12 4.7K, R7/R13/R3/R5/R8/R14 NC (具体位映射以原理图为准)
- **EN 引脚**: `R4 4.7K` 上拉到 3V3 (不使用休眠功能时的要求)
- **LED/nINT**: `3V3 — R15 5.1K — LED1 — pin5`, 开漏低电平点亮; 4.7K 上拉位
  `R8` **NC**, 所以 nINT 开漏没有硬件上拉 (要用中断需 MCU 内部上拉或补焊 4.7K);
  nINT 同时引到 2x7 排针
- **MDI**: TRP/TRN → `C19/C20 100nF/50V` 隔直 → `L1 ACT1210L-201-2P-TL00` CMC →
  `J1` 2-pin 连接器; 外壳经 `R16/R17 1K` + `R18 100K` + `C21 4.7nF` 接 GND;
  `MOV1/MOV2` (AVRH10C221KT1R5YA8) 位置 **NC**
- **排针 H1 (2x7)**: RMII_TXD0/TXD1/RXD0/RXD1/TXEN/RXDV/TXCK、MDC/MDIO、
  PHY_NRST、nINT、3V3、GND (引脚顺序以原理图为准)

> 注: Motorcomm 官方参考设计、数据手册、应用说明 PDF 均为原厂版权资料, 未放入本仓库;
> 本仓库只附带本最小系统板的原理图 `yt8010a_sch.pdf`。官方资料请向原厂获取。
## 单板接线

实测接线 (STLINK-V3 + STM32H723 + YT8010A 最小系统板 + 100BASE-T1↔RJ45 转换盒):

![wiring](README.assets/yt8010a-wiring.jpg)

| 功能         | STM32H723 引脚 | YT8010A       |
| :----------- | :------------- | :------------ |
| PHY 复位     | PC0            | nRST (RESET_N) |
| RMII REF_CLK | PA1            | REF_CLK (TXC/31pin) |
| RMII MDIO    | PA2            | MDIO          |
| RMII CRS_DV  | PA7            | CRS_DV (RX_DV) |
| RMII TX_EN   | PB11           | TX_EN         |
| RMII TXD0    | PB12           | TXD0          |
| RMII TXD1    | PB13           | TXD1          |
| RMII MDC     | PC1            | MDC           |
| RMII RXD0    | PC4            | RXD0          |
| RMII RXD1    | PC5            | RXD1          |
| PHY 中断     | PA0            | nINT (pin5, 与 LED 复用) |

另外:

- 调试串口 LPUART1: PA9(TX) / PA10(RX), **921600 8N1**, 经 STLINK-V3 的 VCP → `/dev/ttyACM0`
- SWD: PA13(SWDIO) / PA14(SWCLK), STLINK-V3 (`0483:3754`), openocd `interface/stlink.cfg` + `target/stm32h7x.cfg`
- 注意: pin5 的 R8 上拉未贴, 所以 nINT 开漏输出**没有硬件上拉**, 只有 LED 支路;
  若要用中断, 需要使能 MCU 内部上拉 (本工程 PA0 已配 `GPIO_PULLUP`) 或补 4.7K 上拉

## CubeMX / 时钟 / RMII2

CubeMX 只用于生成最小工程 (后续手改, 不再回写); 配置见 `stm32h723_yt8010a.ioc`。

- HSE 25MHz 无源晶振, PLL1: M=2 N=44 P=1 Q=2 R=2 → **SYSCLK 550MHz, HCLK 275MHz**
- ETH: **RMII 模式**, PA1 为 `ETH_RMII_REF_CLK` (AF11 输入), MAC 侧不再需要 PLL 提供 50MHz
- **RMII2 要点**: 50MHz REF_CLK 由 PHY 的 TXC(pin31) 输出; MCU 必须把它当输入;
  PHY 复位释放后 ≥10ms 才能稳定输出 50MHz; PHY 软复位/掉电会掐断 REF_CLK,
  此时 MAC 会停摆, 需要重新初始化 MAC (本工程在 link 变化时走 HAL_ETH_Stop/Start)
- LPUART1 时钟源 D3PCLK1 (137.5MHz), 921600 8N1
- LwIP: 裸机 (NO_SYS), 静态 IP 192.168.0.68/24, GW 192.168.0.1, USER_PHY 由
  `LWIP/Target/yt8010a.c` 实现

## 工程与构建烧录

`stm32h723_yt8010a/` 是 CMake 工程, 产物在 `build/Debug/stm32h723_yt8010a.elf`:

    cd stm32h723_yt8010a
    cmake -S . -B build/Debug -G Ninja -DCMAKE_BUILD_TYPE=Debug \
          -DCMAKE_TOOLCHAIN_FILE=cmake/gcc-arm-none-eabi.cmake
    cmake --build build/Debug

烧录 (Ubuntu 主机需装 openocd; Windows 可用 STM32CubeProgrammer):

    openocd -f interface/stlink.cfg -f target/stm32h7x.cfg \
            -c "program build/Debug/stm32h723_yt8010a.elf verify reset exit"

或使用 `scripts/flash.sh` (封装 probe/verify/烧录/reset), 串口读取用 `scripts/serial.py`,
交互命令用 `scripts/yt_shell.py`。Windows 下可用 `build.ps1`
(需 STM32CubeIDE 工具链与 STM32_Programmer_CLI)。

串口 921600 下, 上电/复位后输出:

    YT8010A PHYAD=2 PHYID=0x0000/0x0309
    YT8010A role=slave link=down

    stm32h723_yt8010a boot

    letter:/$
    === STM32H723 + YT8010A 100BASE-T1 Shell ===
    Type 'help' for command list

    Network ready IP=192.168.0.68 Mask=255.255.255.0 GW=192.168.0.1
    UDP echo server on port 7
    TCP iperf server on port 5001
    ETH link up: 100M/full PHYAD=2 role=slave SQI=7 MSE=0x000D (t=101 ms)

注意: **不要在初始化阶段跑 CSD 线缆诊断**。最初版本在 `low_level_init` 里做 CSD,
会让 PHY 进入 CSD 状态并把建链拖到 6.5s 且数据通道异常; 改为只在 `cable` 命令里按需
执行后, 复位到 link up 只需约 100ms (见上面 `t=101 ms`)。

## 直接烧录验证 (预编译 hex)

不想装工具链/编译的话, 可以直接烧录仓库里的预编译固件
[hex/stm32h723_yt8010a.hex](hex/stm32h723_yt8010a.hex) (与本文源码同版本, Debug 构建,
2026-11-30 12:20; 393420 字节 / 8948 行, 即 Flash 镜像 143068 B):

    sha256: 59b3e208fa8e3687ff0532d3ef2825c21ce9b5b3dac269e8ea3ccccab3e13ca0

**STM32CubeProgrammer** (图形界面: 选 SWD → 连接 → 打开 hex → Download; 命令行):

    STM32_Programmer_CLI -c port=SWD -w yt8010a/hex/stm32h723_yt8010a.hex -v -rst

**openocd** (STLINK-V3):

    openocd -f interface/stlink.cfg -f target/stm32h7x.cfg -c "program yt8010a/hex/stm32h723_yt8010a.hex verify reset exit"

**st-flash**:

    st-flash --format ihex write yt8010a/hex/stm32h723_yt8010a.hex

烧录后的固定配置 (与 hex 一致):

| 项目 | 值 |
| :--- | :--- |
| MAC | `02:00:00:11:03:05` |
| IP / 掩码 / 网关 | `192.168.0.68` / `255.255.255.0` / `192.168.0.1` |
| 串口 (STLINK-V3 VCP) | 921600 8N1, 复位后输出 `YT8010A PHYAD=2 ...` / `ETH link up ...` |
| 服务 | UDP echo 7, TCP iperf2 5001, letter-shell 命令 (见 [命令列表](#命令列表)) |

验证: 主机设同网段地址 (如 `192.168.0.1/24`) → `ping 192.168.0.68` →
`iperf -c 192.168.0.68 -p 5001 -t 10`。

> hex 由 `stm32h723_yt8010a/` 同版本源码的 ELF 用 `arm-none-eabi-objcopy -O ihex` 生成;
> 需要改 IP/MAC 或做特性测试时请用源码重新编译。

## PHY 初始化序列

YT8010A 必须在复位释放约 10ms 之后做初始化配置 (应用说明 3 初始化配置, V1.3),
本工程在 `yt8010a_apply_vendor_init()` 中逐条实现:

    write ext 0x1023 = 0xfc00        # optimized link-up time
    write ext 0x1000[7] = 0          # scrambler sync err 统计关闭
    write ext 0x101d = 0x12c0        # optimized SQI threshold
    write ext 0x101e = 0x1900
    write ext 0x101f = 0x12c0
    write ext 0x4083 = 0x4327        # optimized CSD
    write ext 0x4082 = 0x0c20
    write ext 0x1017 = 0x0004        # optimized training
    write ext 0x1027 = 0xffd4
    write ext 0x1026 = 0x1b58
    write ext 0x101e = 0x0b40
    write ext 0x1019 = 0xffd4
    write ext 0x1014 = 0x1115
    write ext 0x1038 = 0x01a0
    write mii 0x0000[15] = 1         # software reset, 等待自清零

流程: 硬件复位 (PC0 拉低 ≥2ms) → 等 20ms → 轮询读 PHYID 直到应答 → 上述序列 →
软复位 → 再读 ID/状态。整过程 < 300ms。

## 寄存器访问方式

| 类型 | 访问方法 |
| :--- | :--- |
| MII (Clause 22, 0x00~0x1F) | MDIO 直接读写 (`miir`/`miiw`) |
| 扩展寄存器 ext_reg | 先写 `mii 0x1E = addr`, 再读写 `mii 0x1F` (`extr`/`extw`) |
| MMD (Clause 45) | `mii 0x0D=devad; mii 0x0E=reg; mii 0x0D=0x4000|devad; 读写 mii 0x0E` (`mmdr`/`mmdw`) |

常用寄存器 (实测初始化后的值):

| 寄存器 | 值 (本板) | 含义 |
| :--- | :--- | :--- |
| mii 0x02 / 0x03 | 0x0000 / 0x0309 | PHYID (Type 0x30, Rev 0x9) |
| mii 0x01 | 0x794D (link up) | BMSR, bit2=link (latch-low, 需读两次) |
| ext 0x1000 | 0x8028 | link_control=1, polarity_detect=1, slave |
| ext 0x1003 | 0x0000 | symbol error counter |
| ext 0x1004 | 0xE000 (link up) | loc/rem rcvr ok, scrambler locked |
| ext 0x1005 | 0x000C~0x000F | MSE[14:0], 用于算 SNR/SQI |
| ext 0x1006 | 0x0000 | loc/rem rcvr 计数 |
| ext 0x1007 | 0x005A | low power 控制 |
| ext 0x4000 | 0x2000 | xMII=RMII2, 无环回, jumbo=0 |
| ext 0x4001 | 0x30EF | pin5=LED, 驱动强度默认 |
| ext 0x4002 | 0x00AA | RGMII RXC/TXC delay=0xA (≈2ns), MII delay=0 |
| ext 0x4082/0x4083 | 0x0C20 / 0x4327 | CSD 优化配置 (初始化序列写入) |

## 实测: 识别与链路

    letter:/$ phyinfo
    PHYAD=2 PHYID=0x0000/0x0309
    MII mode=RMII2(refclk-out) role=slave link=UP
    BMCR=0x0000 BMSR=0x794D extctrl1=0x8028 status2=0xE000
    loc_rcvr=1 rem_rcvr=1 scr_locked=1 polarity=normal
    SQI=7 SNR=29.5 dB MSE=0x000C sym_err=0 linkfail=0

    letter:/$ link
    link=UP role=slave
    loc_rcvr_status=1 rem_rcvr_status=1 scrambled_locked=1
    polarity=normal interleave=TAn,TBn

    letter:/$ rmii
    ext 0x4000=0x2000 mode=RMII2(refclk-out) ext_loopback=0 remote_loopback=0 jumbo=0

    letter:/$ regdump
    MII 00-03: 0000 794D 0000 0309
    ... (全部 32 个 Clause22 寄存器)

    letter:/$ mmdr 7 0
    MMD7[0x0000] = 0x2000

- 复位 → 串口首行 (PHY 识别完成) ≈ 370ms, **link up ≈ 430ms (t=101ms 相对 boot 完成)**
- 对端是 100BASE-T1↔RJ45 介质转换盒 (master, 不可管理), 本板为 **slave** 正确建链
- 极性 normal, scrambler lock, loc/rem rcvr 一致, 符号错误 0, linkfail 0
- MMD 访问实测可读 (MMD1/3/7), 说明 Clause 45 间接访问正常

## 实测: 网络连通性与吞吐

    # ping (主机 <网口> 192.168.0.1/24 <-> 板 192.168.0.68/24)
    $ ping -c 3 192.168.0.68
    3 packets transmitted, 3 received, 0% packet loss, time 2076ms
    rtt min/avg/max/mdev = 0.152/0.259/0.360/0.085 ms

    # UDP echo (板 lwIP 端口 7)
    udp echo from ('192.168.0.68', 7) : b'hello-yt8010a-0'

    # iperf2 (lwiperf TCP server, 端口 5001; 注意是 iperf2 协议, 不是 iperf3)
    $ iperf -c 192.168.0.68 -p 5001 -t 10
    [  1] 0.0000-10.0205 sec   113 MBytes  94.9 Mbits/sec

- 100BASE-T1 线速 ~95 Mbit/s, 基本跑满
- 板 MAC `02:00:00:11:03:05`, ARP/ICMP 正常; ETH MMC 计数 tx_good/rx_unicast_good 与实际帧数一致
- 长稳: **1000 包 ping (207s) 0% 丢包, RTT avg 0.367ms / max 5.17ms**;
  **iperf2 30s: 340MB, 94.9 Mbit/s 稳定**

30s iperf2 实测截图 (主机 `iperf -c 192.168.0.68 -p 5001 -t 30`):

![iperf 30s](README.assets/yt8010a-iperf30s.jpg)

## nINT / LED 专题

手册里 pin5 = **LED_N/INT_N** 双功能脚 (开漏, 低有效), 默认 `ext 0x4001[14]=0` 为 LED。
参考设计焊了 `3V3 — 1K — LED — pin5`, 即 **低电平点亮**; 4.7K 上拉位 R8 未贴;
参考设计也**没有把 nINT 接到 MCU**。

**实测 (本工程 PA0 读 pin5 电平, 百万次/秒级采样, `ledstat` / `ledmon`)**:

| 状态 | pin5 电平 | 结论 |
| :--- | :--- | :--- |
| link UP (空闲) | 低 (92~94% 低) | LED 常亮, 指示 **link 建立** |
| link UP + ping/iperf 满流量 | 低 (92~94% 低, 偶有 126ms 灭) | **不随流量变化**, 不是 activity 灯 |
| link DOWN (role=master 或 standby) | 100% 高 | LED 灭 |

link up 期间还有约 **每 1.2~1.7s 一次、每次约 126ms 的熄灭脉冲** (与业务流量无关),
更像 PHY 内部链路状态刷新/心跳; 手册与应用说明都没有定义 LED 具体语义, 属实测结论,
需要时可找原厂确认。

**nINT 能不能不接 MCU? 可以, 而且建议不接。** 依据:

1. 链路状态可以完全用 MDIO 轮询: `mii 0x01[2]` (读两次) / `ext 0x1004`;
   本工程 `ethernet_link_check_state()` 就是 100ms 轮询, 全程不依赖 nINT,
   断开 nINT 对建链、ping、iperf、复位流程无影响
2. 只有需要"事件驱动"时才需要 nINT: link change、training fail、LPS/wake 等;
   这些事件的状态位 `mii 0x13/0x17` 也可轮询 (读清), 只是延迟大一点
3. 板上 LED 与 nINT 是**同一个引脚**, 一旦配置成 nINT (`0x4001[14]=1`),
   引脚空闲为高 → 灯灭, **LED 指示就没了**; 反过来用 LED 时, LED 的闪烁/熄灭脉冲
   会在接 MCU 的那一侧产生大量下降沿 (实测 LED 每次灭都触发 EXTI)
4. 若确实要接 MCU 用中断: 板上 R8 未贴 → **开漏没有上拉**, 必须使能 MCU 内部上拉
   (本工程 PA0 配了 `GPIO_PULLUP`) 或补 4.7K 到 3.3V; LED 支路 (1K+LED) 不能当上拉

**中断模式实测** (`intcfg on` = `ext 0x4001[14]=1`, `mii 0x12=0x0C00`, `mii 0x16=0x009C`):

    letter:/$ intcfg on
    mask0(0x12)=0x0C00 mask1(0x16)=0x009C pin5=nINT
    # 之后强制 link down (role master) 再 link up:
    irq_count=8     latched0=0x00000800 (link failed)  latched1=0x00000030 (training failed/rem rcvr change)
    irq_count=11    latched0=0x00000C00 (link up+failed) latched1=0x000000F0

即 nINT 开漏在事件时拉低, MCU 读 `0x13/0x17` 后自动回高; 每次链路变化产生数个下降沿
(重训练会多次触发), 与手册一致。

## 实测: 诊断 SQI / 统计

YT8010A 不直接给 SQI, 用 `ext 0x1005[14:0]` 的 MSE 按 SNR = 10*log10(32768/(3*MSE))
换算再查表 (应用说明 Table 41)。本工程 `sqi [samples]` 自动多次平均并分级:

    letter:/$ sqi 64
    SQI=7 SNR=29.5 dB MSE_avg=0x000C (64 samples)

    letter:/$ stat
    status2=0xE000 loc_rcvr=1 rem_rcvr=1 scr_locked=1 polarity=normal interleave=TAn,TBn
    errors: sym=0 ssd=0 esd=0 rx=0 tx=0 scr_lock=0
    counters: sym_err=0x0000 linkfail=0 loc_rcvr_cnt=0 rem_rcvr_cnt=0 mse=0x000F

- 空闲与 iperf 满流量下 SQI 均为 7 (MSE 0x0C~0x0F, SNR ≈ 29 dB), 短线束余量很大
- `stat` 解码 ext 0x1004 (loc/rem rcvr / scrambler / 极性 / interleave / 各类 error 状态位)、
  ext 0x1003 符号错误、ext 0x1004 linkfail 计数、ext 0x1006 loc/rem rcvr 计数
- 拔插链路/强制重训练后 linkfail/sym_err 会累加, 可用于链路质量观测

## 实测: 线缆诊断 CSD

按应用说明 7.1.3 序列: `ext 0x4083=0x4327 → 0x4082=0x0c20 → 0x4080=0x40cb`,
轮询 `0x4080[0]` 清零, 读 `0x4084[1:0]` (00 normal / 10 short / 11 open) 和
`0x4085[14:0]` 故障距离 (cm)。**前提: 对端必须静默 (配置为 slave 且不发信号)**。

本测试台不满足该前提 (对端是始终在发的主模式介质转换盒), 实测:

    letter:/$ cable
    CSD failed status=-2 ctrl=0x40CB      # busy 位一直不清, 1s 超时

且发现: **CSD 未完成会让 PHY 停在 CSD 状态, 数据通道(TX)失效** (ping 100% 丢包,
但 link 仍显示 UP)。为此驱动在 CSD 结束/超时后自动 `ext 0x4080=0` + 软复位,
现在执行 `cable` 失败后链路能自动恢复:

    letter:/$ cable
    CSD failed status=-2 ctrl=0x40CB
    $ ping -c 3 192.168.0.68
    3 packets transmitted, 3 received, 0% packet loss   # 已自动恢复

**未测试**: normal / open / short 三种结果与故障距离, 需要**拔掉 T1 线束**(open)
或短接 TRP/TRN (short) 才能测; 当前台架无法完成, 有物理条件时直接跑 `cable` 即可。

## 实测: 三种 Loopback

`loopback off|internal|external|remote`。三种模式都实测了寄存器生效与数据路径行为:

**Internal loopback** (`mii 0x00[14]=1`, 数字 PCS 回环, 不经过 AFE):

    # 正常: 板自己发 5 帧自寻址帧 (txframe), MAC 只发不收
    ETH MMC: tx_good=5 rx_unicast_good=0
    # internal loopback: 同样发 5 帧, 全部回环到 MAC RX
    ETH MMC: tx_good=5 rx_unicast_good=5
    # 期间业务 ping 100% 丢包 (TX/RX 通路被环回占用), link 仍 UP; loopback off 后恢复

**Remote loopback** (`ext 0x4000[11]=1`, PHY 把线路收到的数据原样从 TX 发回):

    $ ping -c 3 192.168.0.68      # 100% 丢包 (MAC 收不到)
    $ tcpdump -i <网口> -e -n icmp    # 主机抓到 6 个 echo request:
    11:48:50.614642 aa:bb:cc:dd:ee:ff > 02:00:00:11:03:05 ... ICMP echo request ... seq 1
    11:48:50.614748 aa:bb:cc:dd:ee:ff > 02:00:00:11:03:05 ... ICMP echo request ... seq 1
    ... (每个 ping 请求都被 PHY 回环成两份)

**External loopback** (`ext 0x1000[9]=1`(master) + `ext 0x4000[12]=1`, AFE 开路反射):

    letter:/$ loopback external
    BMCR=0x0000 combo(0x4000)=0x3000 internal_lb=0 external_lb=1 remote_lb=0
    link=DOWN role=master        # 双方都是 master, 建链失败 (符合预期)
    txframe: sent 0/3 frames     # link down 后 MAC 已 Stop, lwIP 不发帧

外部环回要求 master 模式且无对端, 数据路径验证受限于"link down 时 MAC 停止";
寄存器写入与模式切换已验证, 要验证 AFE 数据回环需在强制 link up 的测试固件里直接操作
MAC (未做)。

## 实测: 包生成器 / 收发包统计

**包生成器** (`ext 0x40a1` 长度, `0x40a2` 数量, `0x40a0[12]=1` 启动, 发完自动停):

    letter:/$ pktgen start 64 100
    pktgen started len=64 count=100 (0=endless)
    letter:/$ pktgen status
    ext 0x40A0=0x08C0 gen_busy=0 len=64 count=100

主机 tcpdump 抓到的 PHY 自发帧 (DA/SA/类型/载荷都是自增图案):

    11:46:17.526163 06:07:08:09:0a:0b > 00:01:02:03:04:05, ethertype Unknown (0x0c0d), length 60:
        0x0000:  0e0f 1011 1213 1415 1617 1819 1a1b 1c1d
    11:46:17.526166 42:43:44:45:46:47 > 3c:3d:3e:3f:40:41, ethertype Unknown (0x4849), ...

`pktgen start 9000 10` 时主机也能抓到 8996 字节巨帧 (见下节)。

注: 应用说明 5.7.1 第 3 步写 `0x40a0[15:13]=3'b100` 与 Table 16 位域
(bit15=Pkg_chk_en, bit14=Pkg_en_gate, bit13=Bp_pkg_gen, bit12=Pkg_gen_en) 冲突;
**实测正确写法是 bit13=0、bit14=0、bit12=1**, 即本工程 `pktgen` 的实现;
按文档原样写 bit15 会把 checker 打开。停止时要按应用说明第 5 步把
`0x40a0[15:13]=3'b011` (bypass) 恢复, **否则 MAC↔MDI 数据通路会一直挂在生成器上**
(ping 不通), 本工程 `pktgen stop` 已自动恢复 (0x40A0 回到默认 0x68C0)。

**收发包统计 (packet checker)**: `pktcnt on` 打开 (`0x40a0[15]=1`),
计数器 `0x40a3~0x40b6` 分 MDI/xMII 两侧、按长度与 CRC 分类。实测:

- 在 **internal loopback + pktgen 20 帧** 时, `MDI good=20`, 与生成帧数完全一致 (可做自检)
- 普通业务流量 (ping flood) 下打开 checker, 计数器读数为 0 且业务不受影响;
  与 5.7.2 描述 "统计 MDI/xMII 收到的报文" 不完全一致, 建议以内部环回/生成器场景做自检
- `pktcnt off` 会恢复默认 (0x40a0[15:14]=2'b01, 0x40A0 回 0x68C0), 之后业务正常

## 实测: 中断

见 [nINT / LED 专题](#nint--led-专题)。补充: 本工程把 nINT 接 PA0 (EXTI 下降沿),
中断里读 `mii 0x13/0x17` 清状态并累加计数, `intstat` 显示:

    letter:/$ intcfg on
    letter:/$ intstat
    irq_count=11
    status0(0x13)=0x0000 status1(0x17)=0x0020 latched0=0x00000C00 latched1=0x000000F0
    events: link_up=0 link_down=0 link_change=0 training_fail=0 lps=0 wake=0
    # 说明: 状态已被 ISR 读清, 所以直接读 0x13/0x17 为 0; latched 是 ISR 累计值

## 实测: 主从角色 / xMII 模式 / 时钟延时

**主从** (`ext 0x1000[9]`, 0=slave, 1=master; 也可由 strap RXD3 决定):

    letter:/$ role master
    role=master link=DOWN loc_rcvr=0 rem_rcvr=0    # 对端也是 master → 建链失败
    $ ping -c 3 192.168.0.68
    100% packet loss
    letter:/$ role slave
    role=slave link=UP loc_rcvr=1 rem_rcvr=1       # 几秒后恢复
    $ ping -c 3 192.168.0.68
    0% packet loss

**xMII 模式** (`ext 0x4000[15:13]`, 改后必须软复位):

    letter:/$ rmii rmii1
    MII mode set to RMII1(refclk-in) (soft reset done)
    ext 0x4000=0x4000 mode=RMII1(refclk-in)
    $ ping ... 100% packet loss     # MCU 侧没有 50MHz 输入, MAC 停摆
    letter:/$ rmii rmii2
    ext 0x4000=0x2000 mode=RMII2(refclk-out)
    $ ping ... 0% packet loss       # 恢复正常

即寄存器改 xMII 模式确实生效 (strap 只决定上电默认值), 但本板硬件是 RMII2 接线,
RMII1 无法真正通信。

**MII/RGMII 时钟延时** (`ext 0x4002`, 本板 0x00AA: RGMII RXC/TXC delay=0xA≈2ns,
MII RXC/TXC delay=0): `delay [rxc] [txc]` 可读写, 实测写入 0x00AB 回读一致;
RMII2 模式下该延时不影响 50MHz REF_CLK 输出。

## 实测: Jumbo 与长帧

- `ext 0x4000[5]` jumbo 位: `jumbo on` → 0x4000 从 0x2000 变 0x2020; off 恢复
- **PHY 发送侧**: `pktgen start 9000 10` 时, jumbo 开/关都能从 PHY 发出 8996 字节帧,
  主机 (MTU 9000) tcpdump 抓到; 说明包生成器与 PHY TX 通道支持长帧
- **MCU 接收侧**: STM32H7 ETH MAC 单帧上限 1528B (`ETH_MAX_PACKET_SIZE`),
  实测单帧边界: ping payload 1472 (帧 1500) 正常, 1480 以上失败;
  UDP echo 帧 1514 OK / 1522 失败 → **Jumbo(>4.5KB) 无法用本 MCU 的 MAC 收**
- 结论: YT8010A 的 jumbo 能力只在 PHY 级 (self-test/包生成/对端) 可验证,
  MCU 侧要支持需要换 MAC 或特殊配置; 默认 (jumbo off) 支持到 4.5KB, 1500 帧无问题
- 经验: 主机上改 <网口> MTU 会引起链路短暂断开 (igb 复位), 需等 3~5s 再测

## 实测: standby 与 sleep

- **standby / power down**: `mii 0x00[11]=1` → PHY 进 standby (link DOWN, MDIO 仍可访问),
  清 0 → link 恢复 UP, 业务恢复。已实测通过。
- **sleep (TC10)**: 需要 `EN`/`WAKE`/`INH` 接 MCU 或外部电路 (本最小系统板只引出了
  MDIO/RMII, EN 固定上拉, INH/WAKE 未接), 一旦进 sleep 无法在软件里唤醒 (只能断电重启),
  因此**未触发**, 只实现 `wake` 寄存器查看命令 (ext 0x1007 / 0x1000 位域解码)。
  需要做 TC10 测试时, 按 `docs/yt8010a_app_notes.md` 第 8 章接好 EN/WAKE/INH 再做。

## 实测: PTP / 802.1AS 寄存器

`ptp` 命令读取 PTP 时钟/时间戳相关寄存器 (ext 0x3000/0x3010/0x3016~19/0x3040/
0x3060~64), 实测可读:

    letter:/$ ptp
    EXT[0x3000] = 0x0110     # PTP 时钟/GPIO 配置
    EXT[0x3010] = 0x0000
    EXT[0x3016] = 0x0000
    EXT[0x3017] = 0x0000
    EXT[0x3040] = 0x0000     # RTC 整数/小数部分
    EXT[0x3060] = 0x0000
    EXT[0x3062] = 0x0000
    EXT[0x3064] = 0x0000

最小系统板的 `SYNC_IN`/`SYNC_IO` 未引出, 无法做 PPS/Trigger/Event capture 的物理验证;
RTC 初始化、时间戳抓取、PTP 中断等按应用说明 9 章的序列实现, 属**未测试**项。
`docs/yt8010a_app_notes.md` 里有可直接照抄的寄存器序列 (0x3040/0x3041 RTC 步进、
0x3060 load、0x3042~0x3047 offset、0x3016~19/0x3026~29 时间戳、0x3086/0x3087 中断)。

## 命令列表

`help` 输出 (letter-shell, 921600 8N1):

    mcu        show MCU info                 phyinfo   show YT8010A summary
    uptime     show MCU uptime               phyreset  hardware reset + vendor init
    reset      reset MCU                     ledstat   show pin5 LED/nINT level
    ledmon     monitor pin5 activity         led       select pin5 LED or nINT function
    link       show PHY link detail          role      show or set master slave role
    rmii       show or set xMII mode         delay     show or set MII clock delay
    miir/miiw  Clause22 register read/write  regdump   dump all Clause22 registers
    extr/extw  extended register r/w         mmdr/mmdw MMD (Clause45) register r/w
    sqi        signal quality index          stat      PHY status and counters
    cable      cable diagnostics (CSD)       loopback  off|internal|external|remote
    intcfg     configure PHY interrupt       intstat   show PHY interrupt status
    pktgen     packet generator control      pktcnt    packet checker counters
    jumbo      enable/disable jumbo          wake      show sleep wake registers
    ptp        show PTP registers            ethdiag   ETH DMA state
    macstat    ETH MAC MMC counters          txframe   transmit self-addressed frames

## 复跑测试

一键复跑主要特性 (每步带 link 恢复与 ping 校验, 结束 phyreset 恢复干净状态):

    cd yt8010a
    bash scripts/test_matrix.sh        # 日志默认写到 /tmp/yt8010a-testlog
    # 单条命令:
    python3 scripts/yt_shell.py "phyinfo" "link" "sqi 64"
    python3 scripts/yt_shell.py --reset "phyinfo"
    python3 scripts/yt_shell.py --poll "link" "link=UP" --timeout 20

网络侧 (主机网口需与板同网段, 板默认 192.168.0.68/24):

    ping -c 5 192.168.0.68
    iperf -c 192.168.0.68 -p 5001 -t 10     # iperf2 协议
    sudo tcpdump -i <网口> -e -n icmp

串口: 板 LPUART1 (PA9/PA10) 921600 8N1, 经 STLINK-V3 的 VCP (/dev/ttyACM0);
也可直接用 `scripts/serial.py` 读取。
## 风险 假设 未测试项

**风险 / 注意事项**

1. **nINT 硬件上没有上拉** (R8 未贴): 用中断必须使能 MCU 内部上拉或补 4.7K;
   LED 支路不能当上拉; nINT 与 LED 复用, 二选一
2. **CSD 线缆诊断会破坏数据通道**: 对端不静默时 CSD 不完成并让 TX 失效,
   驱动已加"超时清 CSD + 软复位"自恢复; 生产固件建议只在链路 down 且对端静默时调用
3. **包生成器/统计用完要正确收尾**: `pktgen stop` 需恢复 bypass (0x40a0[15:13]=011),
   否则数据通路挂在生成器上 (ping 不通, 只能 phyreset 救回); 本工程已处理, 手写脚本要注意
4. **不要在初始化阶段跑 CSD / 大延时测试**: 会把 link up 从 100ms 拖到数秒
5. PHY 软复位/掉电会让 50MHz REF_CLK 消失, MAC 必须同步 stop/start, 否则收发出错
6. 主机侧改 MTU/驱动复位会导致 100BASE-T1 链路短暂断开 (3~5s), 测试脚本要容忍
7. 手册/应用说明存在少量矛盾 (见 `docs/yt8010a_register_map.md` `13、
   `docs/yt8010a_app_notes.md` 附录 B): MDC 上限 (25MHz vs t1≥80ns⇒12.5MHz)、
   0x40a0 bit 定义、jumbo 16KB vs 18KB、0x70 LDO 档位描述等, 以实测为准
8. 板子与转换盒之间是无屏蔽短线, SQI=7 不代表长线束表现; 车载线束/EMC 需另评估
9. PHY ID 与 YT8011A 千兆 PHY 相近 (ID2 的 Type 字段同为 0x30), 驱动不要只靠 ID 判型号

**未测试 / 受限**

- CSD 的 normal/open/short 结果与故障距离 (需拔线/短接)
- TC10 sleep/wake 全流程 (EN/WAKE/INH 未接 MCU)
- 802.1AS PTP 的 PPS/Trigger/Capture (SYNC 引脚未引出), 仅寄存器读写
- Jumbo (>4.5KB) 的 MCU 接收 (STM32H7 MAC 限 1528B)
- External loopback 的 AFE 数据路径 (link down 时 MAC 停止, 未做强制 MAC 运行)
- 长线束/EMC/温度/功耗、极性反接 (polarity swap) 的物理验证


## 文件结构

    yt8010a/
    ├── README.md                     本文件
    ├── README.assets/                实物照片 / 原理图渲染图
    ├── yt8010a_sch.pdf               本最小系统板原理图 (唯一随仓库的 PDF)
    ├── hex/                          预编译固件 (stm32h723_yt8010a.hex, 可直接烧录)
    ├── docs/
    │   ├── yt8010a_board_hardware.md 本板硬件说明 (电源/晶振/strap/LED/MDI/排针)
    │   ├── yt8010a_register_map.md   寄存器/时序参考 (带页码, 69 表)
    │   ├── yt8010a_app_notes.md      应用说明摘要 + 配置序列
    │   └── yt8010a_refdesign.md      Motorcomm 官方参考设计 (V1.5) 解读
    ├── scripts/
    │   ├── flash.sh                  烧录/校验封装 (openocd)
    │   ├── serial.py                 VCP 非交互串口读取
    │   ├── yt_shell.py               串口命令/轮询 helper
    │   └── test_matrix.sh            特性测试矩阵
    └── stm32h723_yt8010a/            STM32H723 + YT8010A 固件 (CMake)
        ├── Core/                     时钟/GPIO/UART/中断
        ├── LWIP/Target/yt8010a.[ch]  YT8010A 驱动 (寄存器/初始化/诊断/环回/包生成)
        ├── LWIP/Target/ethernetif.c  lwIP 网卡接口与 link 管理
        └── Shell/shell_port.c        letter-shell 命令 (YT8010A 诊断)

## 购买与交流

所有板子都可到闲鱼搜索用户 `weifengdq`, 在主页中找到购买链接。

QQ 群 (`嵌入式_机器人_自动驾驶交流群`): 1040239879