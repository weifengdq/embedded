# tc397_selftest — TC397 综合外设自检工程

把之前 8 个独立验证过的工程合并成**一个固件**，提供：

- **出厂自检**（`selftest`）：一次跑完 9 个外设，逐项 PASS/FAIL，最后给出汇总和**失败外设清单**；
- **接口/性能测试**（`bench`）：UART / CAN / FlexRay / SD 的吞吐实测数据；
- **外设状态汇总**（`stat`）：不跑测试，只打印各外设当前实时状态；
- 原有的所有调试命令（CAN 12 路、FlexRay、SD、TLF35584、LAN8651、GETH/PHY、ADC、网络 ping 等）全部保留。

> 合并来源：`tc397_adc`、`tc397_can_x12`、`tc397_flexray`、`tc397_lan8651_t1s`、
> `tc397_lwip_iperf`、`tc397_sdmmc`、`tc397_tlf35584`、`tc397_uart_lettershell`。
> 每个子工程的 README 仍是该外设的详细文档，本 README 只讲合并后的工程。
> **8 个原工程未被修改**，所有改动都在 `tc397_selftest/` 内（见第 8 节）。
>
> **rev B 新板说明（2026-12-16）**：第 1~14 节记录的是旧板 **rev A**
> （SAK-TC397XX-256F300S BD，ChipID 0xAF239793，32GB TF 卡）的数据，保留作历史参考；
> 新板 **rev B**（SAL-TC397XXP-256F300S BD，ChipID 0x8F239793，64GB FAT32 TF 卡，
> AN23 分压 R36 1K→2K）的适配、实测与 SD 诊断见 **第 15 节**；Release 固件/双版本见 **第 16 节**；
> 2026-12-17 TF 卡写超时/卡死/容量 49152 MiB 根因修复见 **第 17 节**。

---

## 1. 硬件与 bench

| 项 | 内容 |
| --- | --- |
| 板子 | TC397XX AppKit（LFBGA292，3V3） |
| 调试串口 | **COM162**（USB-Enhanced-SERIAL CH343，`VID_1A86&PID_55D3`），921600-8N1 |
| 调试器 | DAP MiniWiggler（`VID_058B&PID_0043`）+ TAS Server |
| 烧录 | `C:\Infineon\AURIX-Studio-1.10.36\tools\AurixFlasherSoftwareTool_v3.0.18\AURIXFlasher.exe` |
| TF 卡 | 32GB microSD，FAT32（≈29818 MiB，cluster 64 扇区 = 32 KB） |
| CAN | 12 路，两两相连 CAN0-CAN1 … CAN10-CAN11，终端电阻已接 |
| FlexRay | FR0A(ERAY0) 与 FR1A(ERAY1) 的 A 通道相连，终端电阻已接 |
| 10BASE-T1S | LAN8651，接 USB-10BASE-T1S 转换器到 PC（PC `以太网 16` = 192.168.1.1） |
| 1000BASE-T1 | YT8011AN（RGMII），接千兆车载以太网转换器（1000M Master）到 PC（PC `以太网 2` = 192.168.0.2） |
| TLF35584 | MPS 已拉高 = TestMode（INIT 看门狗停止，可直接跑初始化序列） |

### 引脚分配（合并后）

| 外设 | 引脚 |
| --- | --- |
| ASCLIN0 控制台 | TX P14.0 / RX P14.1 |
| EVADC | AN0..AN47（模拟输入，无数字冲突） |
| MCMCAN ×12 | CAN0 P34.1/P33.12，CAN1 P15.2/P33.10，CAN2 P32.5/P32.6，CAN3 P32.3/P32.2，CAN4 P00.0/P00.1，CAN5 P23.6/P23.7，CAN6 P23.2/P23.3，CAN7 P33.4/P33.5，CAN8 P10.6/P34.2，CAN9 P00.2/P00.3，CAN10 P22.8/P32.7，CAN11 P22.10/P22.11 |
| ERAY0 (FR0A) | TX P02.0 / TXEN P02.4 / RX P02.1 |
| ERAY1 (FR1A) | TX P14.10 / TXEN P14.9 / RX P14.8 |
| QSPI2 → TLF35584 | SCLK P15.8 / MOSI P15.6 / MISO P15.7 / nCS(SLSO1) P14.2；WDI P14.3，SS1 P33.9，ERR P33.8 |
| SDMMC0 | CLK P15.1 / CMD P15.3 / DAT0-3 P20.7/8/10/11；CD P10.7 |
| QSPI4 → LAN8651 | SCLK P22.3 / MOSI P22.0 / MISO P33.13 / nCS(SLSO3) P22.2；nRST P23.4，nINT P33.7 |
| GETH (RGMII) | P11.x + P12.x（详见 `Configurations/Configuration.h`）；YT8011 nRST P20.1，nINT P10.8 |
| LED | P13.0（低有效） |

引脚之间无冲突（唯一需要留意的：CAN1 用 P15.2，而 QSPI2 的 TLF35584 用 P15.6/15.7/15.8、
SDMMC 用 P15.1/15.3，互不重叠）。

### 网络地址

| 网口 | lwIP netif | MAC | IP |
| --- | --- | --- | --- |
| LAN8651 10BASE-T1S | `t11`（netif 0，第二个加入） | 02:00:00:10:BA:5E | 192.168.1.100/24，GW 192.168.1.1 |
| GETH 1000BASE-T1 | `en0`（netif 1，default route） | DE:AD:BE:EF:FE:ED | 192.168.0.100/24，GW 192.168.0.1 |

**一个 lwIP 栈、两个 netif**。服务：iperf2 server TCP 5001、UDP echo 9、GETH 统计 UDP 5002 / sink 5003。

---

## 2. 构建

```powershell
cd C:\github\embedded\tc397\tc397_selftest

.\build.ps1 -Compiler tasking                      # TASKING TriCore v6.3r1（本工程主用）
.\build.ps1 -Compiler tasking -Action rebuild      # 清理重编（推荐）
.\build.ps1 -Compiler tasking -Action download     # 编译+烧录+复位运行
.\build.ps1 -Compiler tasking -BuildType Release
.\build.ps1 -Action download                       # GCC 版编译+烧录
```

- Ubuntu/GCC 侧仍可用 `./build.sh`（原样保留，双工具链共存）。
- 路径可用 `-AurixStudioPath` / `-TaskingPath` 覆盖，默认
  `C:\Infineon\AURIX-Studio-1.10.36` 与 `C:\z\app\TASKING\TriCore_v6.3r1`。
- **两种工具链均已编译通过**：TASKING Debug/Release、ADS tricore-gcc11 Debug。

### 内存占用（TASKING Debug）

```
| Memory     | Code     | Data     | Reserved | Free     | Total    |
| mpe:dsram0 | 0x0      | 0x002a304| 0x0003c00| 0x000e0fc| 0x003c000|   <- DSPR0 240 KB，用 169 KB
| mpe:lmuram | 0x0      | 0x0045b38| 0x0      | 0x007a4c8| 0x00c0000|   <- LMU 768 KB，用 279 KB
| mpe:pfls0  | 0x0025c38| 0x000d4bc| 0x0      | 0x02ccf0c| 0x0300000|   <- Flash 3 MB
```

`tc397_selftest.hex` 约 **517 KB**。

**DSPR0 只有 240 KB，而 8 个工程合起来需要约 390 KB**，所以大块缓冲区被显式搬到 LMU：

| 数据 | 位置 | 说明 |
| --- | --- | --- |
| GETH DMA 描述符/缓冲、TSO scratch | LMU `lmuram`（`.lmubss`/`.lmudata`） | 原 `tc397_lwip_iperf` 就这样 |
| lwIP 堆 84 KB | DSPR0 `bss_cpu0` | CPU-only，保持零等待 |
| `g_can[12]` ≈ 84 KB | LMU | 见 `App/can12.c`；CAN Message RAM 本身在 0xF0200000，与这里无关 |
| SD 大缓冲（`s_ioBuf` 8 KB / `s_mkfsWork` 8 KB / `s_bigBuf` 48 KB） | LMU | 见 `Shell/shell_sd.c` |
| 自检 SD 缓冲 32 KB | LMU | 见 `App/selftest.c` |

`s_bigBuf` 从原工程的 320 块（160 KB）降到 **96 块（48 KB）**：仍大于 ADMA2 每页 64 条描述符，
链式描述符路径照样被覆盖，但省下 112 KB。

---

## 3. 命令总览

```
# 综合
selftest [core|uart|adc|can|fr|tlf|sd|t1s|geth|net|all|stat]  出厂自检 / 单项 / 详细
stat                                                          外设状态汇总（不跑测试）
bench [uart|can|fr|sd [MB]]                                   接口性能测试

# 通用
help version ver mcu uid uptime temp sysinfo mem led reset reboot

# ADC
adc [0..47]        adcdbg

# CAN
cansend candump canlive canstat canpair canflood canrst xcvr

# FlexRay
fr init | fr status | fr send <0|1> [hex] | fr recv <0|1> | fr test [n] | fr regs
（flexray / eray 是同一处理器的别名）

# TLF35584
tlf / tlf help

# SD 卡
sd init|info|cd|ls|cat|stat|write|read|rm|mkdir|bench|mkfs|erase|raw|label|free
sd csd|cap|dbg|lim|big|clk|peek|poke|regs|recover|tx

# 网络
ifconfig ping ethstat geth phy phyr phyw ext mmd link ytinit clks

# LAN8651 10BASE-T1S
t1stat t1r t1w plca t1link sqi plcadiag pcsdiag evcnt cable
```

> 与独立工程的两处改名：LAN8651 的 `link` 改名 **`t1link`**（GETH 的 YT8011 PHY 已占用 `link`）；
> LAN8651 的 `ifconfig`/`ping` 不再单独提供，统一由 GETH 版本实现（遍历 `netif_list`，两个网口都能用）。

---

## 4. `selftest` —— 出厂自检

### 4.1 用法

```
selftest            自动跑全部 10 项，只打印结果表（适合产线）
selftest all        同上，但每个外设额外打印证据明细（适合调试）
selftest <key>      只跑一项：core|uart|adc|can|fr|tlf|sd|t1s|geth|net
stat                不跑测试，直接打印各外设当前状态
```

判定标准（都是板上可客观判定的，不需要 PC）：

| # | 项 | 判定 |
| --- | --- | --- |
| 1 | CORE/CLOCK | ChipID ≠ 0，CPU ≥ 100 MHz，STM = 100 MHz；打印识别出的 board rev（rev A/B，未知值兜底） |
| 2 | UART0 | 从 `BITCON/BRG` 反算的波特率 = 921600 ±3%（实测 921659），发 64 字节突发成功，RX 无溢出 |
| 3 | ADC | 33 个采样通道全部读成功；VUC/3V3/1V25/0V9 四条电源轨在容差内；已知板版本时另核对 AN23 HW_VERSION 换算 VUC 与 AN16 的偏差 ≤ 0.40V |
| 4 | CAN x12 | 6 对线、双向各 1 帧 FD+BRS(1M/5M) 收发一致（每方向允许重试 1 次） |
| 5 | FLEXRAY | FR0A/FR1A 都进 NORMAL_ACTIVE，双向 3 轮 × 2 方向 = 6/6 帧内容一致 |
| 6 | TLF35584 | SPI 链路 OK（DEVSTAT 读回 MISO 有效），DEVSTAT.STATE = NORMAL |
| 7 | SD CARD | `disk_initialize` 无 STA_NOINIT、`f_mount` OK、32 KB 写入→读回逐字节校验一致 |
| 8 | LAN8651 T1S | DEVID 可读，PLCA 使能且 id=1/cnt=8，MAC TXEN=1，PHY 链路或 netif 链路 UP |
| 9 | GETH 1000T1 | `MAC_PHYIF_CONTROL_STATUS`：LNKSTS=1、LNKSPEED=1000M、LNKMOD=full |
| 10 | NET (PC) | 需要 PC 对端，自动运行时恒为 **SKIP**（见第 6 节） |

### 4.2 实测日志（TASKING Debug，2026-09-21）

```
>>> selftest all

==================== TC397 FACTORY SELF TEST ====================
 FW Sep 21 2026 16:13:20  ChipID 0xAF239793  uptime 44959 ms
 #  PERIPHERAL   RESULT  EVIDENCE
-----------------------------------------------------------------
 1 CORE/CLOCK   PASS  ChipID 0xAF239793 CPU 300 MHz STM 100 MHz tick 44959 ms
01234567890123456789012345678901234567890123456789012345678901
  uart: BITCON=0x8C0F0000 BRG=0x001000D9 FRAMECON=0x00010200 -> 921659 baud
  uart: 64 B burst in 10 us (line rate 921600 would need 694 us), overrun 0
 2 UART0        PASS  921659 baud 8N1 (BITCON 0x8C0F0000 FRAMECON 0x00010200), 64 B tx 10 us, overrun 0
  adc : 33 channels sampled, 0 read errors, 0 rails out of range
  adc : VUC=3.31(3.31) 3V3=3.31(3.25) 1V25=1.25(1.24) 0V9=0.92(0.92)
 3 ADC          PASS  33/48 ch ok, 0 err, 0 rail bad [VUC=3.31(3.31) 3V3=3.31(3.25) 1V25=1.25(1.24) 0V9=0.92(0.92) ]
    can0->can1 PASS (id=0x100 len=8 FD+BRS)
    can1->can0 PASS (id=0x140 len=8 FD+BRS)
    can2->can3 PASS (id=0x102 len=8 FD+BRS)
    can3->can2 PASS (id=0x142 len=8 FD+BRS)
    can4->can5 PASS (id=0x104 len=8 FD+BRS)
    can5->can4 PASS (id=0x144 len=8 FD+BRS)
    can6->can7 PASS (id=0x106 len=8 FD+BRS)
    can7->can6 PASS (id=0x146 len=8 FD+BRS)
    can8->can9 PASS (id=0x108 len=8 FD+BRS)
    can9->can8 PASS (id=0x148 len=8 FD+BRS)
    can10->can11 PASS (id=0x10A len=8 FD+BRS)
    can11->can10 PASS (id=0x14A len=8 FD+BRS)
  can : 12/12 links ok (0 fail, 0 retried), FD+BRS 1M/5M, rx overflow 0
 4 CAN x12      PASS  12/12 links ok (0 fail, 0 retried), FD+BRS 1M/5M, rx overflow 0
    fr  : FR0->FR1 slot11 OK (round 0)
    fr  : FR1->FR0 slot12 OK (round 0)
    fr  : FR0->FR1 slot11 OK (round 1)
    fr  : FR1->FR0 slot12 OK (round 1)
    fr  : FR0->FR1 slot11 OK (round 2)
    fr  : FR1->FR0 slot12 OK (round 2)
 5 FLEXRAY      PASS  FR0A=NORMAL_ACTIVE FR1A=NORMAL_ACTIVE, 6/6 frames bidirectional (10Mbit, 5ms cycle)
  tlf : SPI link ok, DEVSTAT 0xFA (NORMAL) SS1=1 IF=0x84 PROTSTAT=0xF1
 6 TLF35584     PASS  SPI link ok, DEVSTAT 0xFA (NORMAL) SS1=1 IF=0x84 PROTSTAT=0xF1
  sd  : init=0x00 mount=OK capacity=29818 MiB (LBA probe)
  sd  : 32 KB write 5825 KB/s read 18801 KB/s verify=OK
 7 SD CARD      PASS  SDHC 29818 MiB FAT32, 32KB w 5825/ r 18801 KB/s, verify OK
  t1s : DEVID 0x00086512 PLCA on id=1 cnt=8 sync=0 phy_link=1 mac_tx=1 sts1=0x0000
 8 LAN8651 T1S  PASS  DEVID 0x00086512 PLCA on id=1 cnt=8 sync=0 phy_link=1 mac_tx=1 sts1=0x0000
  geth: MAC.PHYIF 0x000D0000 link=1 speed=1000M duplex=full netif en0 link-up
 9 GETH 1000T1  PASS  MAC.PHYIF 0x000D0000 link=1 speed=1000M duplex=full netif en0 link-up
10 NET (PC)     SKIP  needs PC: ping 192.168.0.100 (1000T1) / 192.168.1.100 (T1S); iperf TCP 5001 (see README)
-----------------------------------------------------------------
SUMMARY: 9 PASS  0 FAIL  1 SKIP   -> OVERALL PASS
FAILED PERIPHERALS: none
Network throughput needs a PC: see 'bench' and README section 'iperf'.
=================================================================
Return: 0, 0x00000000
```

失败时的输出形状（示例：拔掉 SD 卡跑 `selftest sd`）：

```
 7 SD CARD      FAIL  disk_initialize=0x01 STA_NOINIT (card missing/not responding)
-----------------------------------------------------------------
SUMMARY: 8 PASS  1 FAIL  1 SKIP   -> OVERALL FAIL
FAILED PERIPHERALS: SD CARD
  * SD CARD      disk_initialize=0x01 STA_NOINIT (card missing/not responding)
```

### 4.3 `stat` 外设状态汇总

```
>>> stat

===== PERIPHERAL STATUS SUMMARY (live, no test) =====
 MCU      : ChipID 0xAF239793  CPU 300 MHz  STM 100 MHz  temp 24 C  uptime 226840 ms
 UART0    : ASCLIN0 921600 8N1, rx overrun 0, shell rx pending
 ADC      : EVADC AN0..AN47, VREF 5.0V, 12 bit
 CAN      : 12 nodes MCMCAN, 1M arb / 5M data FD+BRS, xcvr ok
 FLEXRAY  : FR0A NORMAL_ACTIVE / FR1A NORMAL_ACTIVE
 TLF35584 : DEVSTAT 0xFA (NORMAL) SS1=1
 SD       : initialised, capacity 29818 MiB (LBA probe)
 LAN8651  : PLCA on id=1 cnt=8, link UP, irq idle
 GETH     : link 1 speed 1000M duplex full, netif en0 up
 TRAFFIC  : geth rx_ok 91 rx_err 0 tx 1 | t1s netif up
=====================================================
```

FlexRay 未启动时显示 `FR0A not prepared / FR1A not prepared`（正常：跑 `fr init` 或 `selftest fr` 之后才进 NORMAL）。

---

## 5. `bench` —— 接口性能实测

```
>>> bench

=================== ON-BOARD PERFORMANCE ===================
 UART0  : 4096 B in 33725 us (1214 kbps effective); 3072 B are paced by the
         921600 baud line rate -> 33333 us expected (full 4096 B would be 44444 us)
 CAN0->1 : 3450 frames x64B FD+BRS in 500 ms = 6900 frame/s (~3532 kbit/s payload),
           TX-queue busy retries 703286, RX overflow 0 (1 Mbit arb / 5 Mbit data)
 FLEXRAY: 200 frames x16B in 1000 ms = 200 frame/s sustained
          (static slot 11 occurs once per 5 ms cycle -> 200 frame/s per slot;
           the 91 static slots of the 10 Mbit/s cluster carry up to ~18 kframe/s)
 SD     : 2 MB write 190 ms = 10778 KB/s | read 118 ms = 17355 KB/s | verify OK
 ETH    : end-to-end needs the PC side, use the iperf commands in README:
          10BASE-T1S : tools\iperf.exe -c 192.168.1.100 -p 5001 -t 15 -w 32K -M 1024
          1000BASE-T1: tools\iperf.exe -c 192.168.0.100 -p 5001 -t 15 -w 16K
          reference measured values: 8.66 Mbps (T1S) / 359 Mbps (1000T1)
===========================================================
```

### 5.1 性能数据汇总（TASKING Debug，2026-09-21/22）

| 接口 | 指标 | 实测 |
| --- | --- | --- |
| UART0 (921600 8N1) | 4 KB 连续发送 | 33725 µs（理论 33333 µs，误差 +1.2%，见下面第 2 条） |
| CAN0→CAN1 | 64 B FD+BRS 帧，500 ms 窗口 | **6900 frame/s**，≈ 3532 kbit/s 净荷，RX 无溢出 |
| FlexRay FR0A→FR1A | 静态槽 11，5 ms 周期 | **200 frame/s**（= 1 帧/周期，单槽上限；91 槽理论 ≈18 kframe/s） |
| SD 卡（32 KB 块） | 2 MB 写 / 读 | 写 **11130 KB/s**，读 **17210 KB/s**，校验 OK |
| SD 卡（32 KB 块） | 8 MB 写 / 读 | 写 **11250 KB/s**，读 **17319 KB/s**，校验 OK |
| SD 卡（8 KB 块，`sd bench 8`） | 8 MB 写 / 读 | 写 2273 KB/s，读 12100 KB/s |
| 10BASE-T1S | iperf2 TCP，PC 侧 | **9.05 Mbits/sec**（21.6 MB / 20 s，首秒即满速） |
| 10BASE-T1S | 板端自报（`IPERF report`） | 22700056 B / 20066 ms = **9050 kbit/s** |
| 1000BASE-T1 | iperf2 TCP，PC 侧 | **345~500 Mbits/sec**（受 PC 侧网卡中断裁决/后台负载影响，同一固件多次测量会在这个区间波动） |
| 1000BASE-T1 | 板端自报（`IPERF report`） | 518127640 B / 12006 ms = **345245 kbit/s** |
| 10BASE-T1S / 1000BASE-T1 | PC↔板 ping | 4/4，<1 ms |
| 1000BASE-T1 | 板→PC ping | 4/4，0~1 ms |

> SD 写速度有个别时候会掉到 ~4000 KB/s（卡的内部 GC），多数测量在 11000~11300 KB/s；
> 读一直稳定在 17.2~18.9 MB/s。
>
> **rev B 复测更正（2026-12-16）**：8 KB 缓冲并不触发"读-改-写"（`f_write()` 在扇区对齐时
> 直接 `disk_write()` 16 扇区），只是拆成更多、更小的多块写命令；rev B 64GB 卡上的
> 缓冲/卡实测对比见 §15.3。

**两个值得注意的实测结论**

1. **SD 写速度对缓冲区大小极其敏感**：FAT32 的 cluster 是 32 KB，用 8 KB 缓冲写会退化成
   "读-改-写"（2273 KB/s），换成 32 KB（= 一个 cluster）就变成 8402~10778 KB/s，**快约 4.5 倍**。
   自检和 `bench sd` 因此都用 32 KB 缓冲；`sd bench`（原 sdmmc 工程命令，8 KB 缓冲）保留原行为以便对照。
2. **UART 的 4 KB 突发不能按 4096 B 算线速**：`IfxAsclin_Asc_write` 只要把数据放进 1 KB 软件 TX 环就返回，
   所以真正被线速"节流"的只有 3072 B → 理论 33333 µs。实测 33725 µs（+1.2%），说明 921600 波特率是对的。
   `selftest` 里的 UART 检查不靠这个时间，而是直接从 `BITCON/BRG` 反算波特率（921659，误差 0.006%）。

### 5.2 修复记录：串口被阻塞 + T1S 首秒掉速（**同一个根因**，2026-09-21）

用户报告两个现象：

1. 串口第一次回车很久才出来，输入偶尔"失灵"；
2. 10BASE-T1S 跑 iperf 时先打印 `tx_error`，且 0~2 s 速率明显偏低：

```
letter:/$ tx_error len=60IPERF report: type=0, remote: 192.168.1.1:7621, total bytes: 38, duration in ms: 22216728, kbits/s: 0
[376]  0.0- 1.0 sec   704 KBytes  5.77 Mbits/sec      <- 首秒只有 2/3 速率
[376]  1.0- 2.0 sec  1.08 MBytes  9.04 Mbits/sec
[376]  2.0- 3.0 sec  1.08 MBytes  9.04 Mbits/sec
```

#### 测量（修复前）

`C:\github\embedded\tc397\temp\st_uart_probe.py`（发送 `\r` 后测"首字节返回延迟"）：

```
== CR -> first echo byte latency (10x) ==        # 空闲时
  #0  1.0 ms   #1  1.0 ms   #2  0.9 ms   #3  1.0 ms   #4  2.0 ms
  #5  2.2 ms   #6  1.0 ms   #7  1.9 ms   #8  2.1 ms   #9  0.9 ms

== 同一次测量，T1S 侧同时跑 iperf（temp\st_netload.ps1）==
  #0  nan ms      <- 3 s 内一个字节都没回
  #1  2.4 ms
  #2  nan ms
  #3  2.1 ms
  #4  nan ms
  #5  2.2 ms
  #6  nan ms
  #7  0.8 ms
  #8  276.6 ms
  #9  1.1 ms
```

即：**空闲时串口正常（~1 ms），一旦 T1S 有流量，串口会成片地"失聪"**（`nan` = 3 s 无响应）。
另外 `300 字符粘贴` 在空闲时无丢字符（`missing chars: 0`），说明不是波特率/驱动问题。

#### 根因

`Ifx_Lwip_pollTimerFlags()` 把**整个 lwIP 定时器处理放在关中断区里**：

```c
boolean interruptState = IfxCpu_disableInterrupts();
timerFlags = lwip->timerFlags; lwip->timerFlags = 0;
if (timerFlags & IFX_LWIP_FLAG_TCP_FAST) tcp_fasttmr();   /* 会发延迟 ACK！ */
if (timerFlags & IFX_LWIP_FLAG_TCP_SLOW) tcp_slowtmr();   /* 会重传！       */
...
IfxCpu_restoreInterrupts(interruptState);
```

这段代码在 `tc397_lwip_iperf`（只有 GETH 一个网口）里是**无害**的：GETH 的
`low_level_output()` 只是填 DMA 描述符，不等中断。但本工程加了第二个网口，
**LAN8651 走 SPI，`low_level_output()` 必须等 QSPI4 中断**才能完成一笔传输：

```
tcp_fasttmr()/tcp_slowtmr()          <- 关中断
  -> tcp_output() -> ip4_output_if()
     -> netif->linkoutput = low_level_output()
        -> lan8651_transmit() -> lan8651_spi_transfer()
           -> IfxQspi_SpiMaster_exchange() 启动传输
           -> 等 QSPI4 TX/RX 中断把 sending/onTransfer 清零
              *** 中断被屏蔽 => 永远等不到 ***
           -> 原来的超时是 2,000,000 次循环 ≈ 300 ms，于是白等 300 ms
           -> 返回 Timeout => 这一帧被丢掉
```

于是：

| 现象 | 机制 |
| --- | --- |
| `tx_error len=60` | 60 字节 = 被填充到最小帧长的 **TCP 延迟 ACK**（14+20+20=54 → pad 60）。它在 `tcp_fasttmr()` 里发出，因关中断必然超时被丢 → 对端 RTO（≥1 s）→ 首 1~2 s 掉速 |
| 串口"失灵" | 那 300 ms 里中断全屏蔽，ASCLIN 的 8 字节硬件 RX FIFO 溢出 → **字节真的丢了**；同时主循环被卡住，回显得等 300 ms 甚至更久（多个 ACK 连续超时就叠成数秒） |
| `IPERF report ... duration in ms: 22216728` | 会话被上面这种丢帧/复位折腾出来的异常结束报告，属同一现象的副产物 |

#### 修复

**主修（`Libraries/Ethernet/lwip/port/src/Ifx_Lwip.c`）**：lwIP 定时器**不再关中断**运行。
只在"取走并清空 timerFlags"这一小段关中断，随后开着中断跑定时器：

```c
interruptState = IfxCpu_disableInterrupts();
timerFlags       = lwip->timerFlags;
lwip->timerFlags = 0;
IfxCpu_restoreInterrupts(interruptState);
/* 下面 tcp_fasttmr/tcp_slowtmr/etharp_tmr 开着中断跑 */
```

**为什么安全**：关中断的理由是"RX ISR 会调用不可重入的 lwIP 核"。但本工程的 GETH RX ISR
**明确不碰 lwIP**（`Ifx_Lwip.c` 里 `ISR_Geth_Rx` 注释：*no lwIP calls here*，收包只清
DMA 状态位，真正的排空在主循环 `Ifx_Lwip_pollReceiveFlags()`）。全工程所有 ISR 都不调用
lwIP 核（QSPI4/QSPI2/ASCLIN/STM 都只是置标志或推环形缓冲），所以不存在重入风险。

**辅修 1（`Libraries/LAN8651/lan8651.c`）**：`lan8651_spi_transfer()` 的超时从
"2,000,000 次循环"（≈300 ms）改成**基于 STM 的 1 ms**（68 字节 @20 MHz 只需 27 µs，
1 ms 已是 35 倍余量），并加了 3 次重试 + 状态复位（清 iLLD 的 `onTransfer`/`sending`、
清 QSPI 事件标志、释放 CS），避免一帧丢失就换来一次 TCP 重传。
同时把失败计数暴露出来（`t1stat` 新增一行）：

```
SPI timeouts=0 busy=0 recovered=0 | TX hdrb=0 fail=0
```

**辅修 2（`ethernetif_lan8651.c`）**：`tx_error` 只在前 8 次打印（并且带上累计次数），
避免在 TX 路径里刷串口把问题放大。

#### 修复后实测

```
== 空闲 ==                          == T1S iperf 同时进行 ==
  #0  2.3 ms                          #0  2.0 ms
  #1  2.1 ms                          #1  2.5 ms
  #2  2.1 ms                          #2  1.0 ms
  ...                                 ...
  avg 2.1 ms                          avg 1.9 ms      <- 不再有 nan/276 ms

>>> t1stat
SPI timeouts=0 busy=0 recovered=0 | TX hdrb=0 fail=0

PS> .\tools\iperf.exe -c 192.168.1.100 -p 5001 -t 20 -w 64K -i 2
[376]  0.0- 2.0 sec  2.16 MBytes  9.04 Mbits/sec     <- 首段即满速，无 tx_error
[376]  2.0- 4.0 sec  2.16 MBytes  9.04 Mbits/sec
...
[376]  0.0-20.1 sec  21.6 MBytes  9.05 Mbits/sec     <- 修复前 8.85~8.90
```

千兆侧同样受益（同一段代码）：`1000BASE-T1` 从 342 Mbps → **386~500 Mbps**（波动见 §5.1）。

### 5.3 修复记录：板端 `IPERF report` 的 `kbits/s` 一直是 0（2026-09-22）

用户报告：两个网口测速都正常，但板子打出来的报告里 `kbits/s` 恒为 0，`duration in ms` 大得离谱：

```
letter:/$ IPERF report: type=0, remote: 192.168.1.1:2357, total bytes: 20068, duration in ms: 22700056, kbits/s: 0
letter:/$ IPERF report: type=0, remote: 192.168.0.2:2539, total bytes: 20000, duration in ms: 1242849304, kbits/s: 0
```

#### 根因：回调函数的参数类型和 `lwiperf.h` 不一致

本仓库的 lwIP 把 `lwiperf` 的字节计数器**改成过 64 位**（`lwiperf.h` 里是 `u64_t bytes_transferred`，
`lwiperf.c` 里注释写着 "at 945 Mbit/s the byte count exceeds 4 GiB well before a long iperf run
finishes"），但本工程重写 `Cpu0_Main.c` 时把回调写成了旧的 32 位版本：

```c
/* 错 */
static void lwiperf_report(..., u32_t bytes_transferred, u32_t ms_duration, u32_t bandwidth_kbitpsec);
```

**这不只是"高 32 位被截掉"**：TriCore 上 64 位实参用的是另一套寄存器/栈布局，
声明成 `u32_t` 会让**后面的实参整体读错位置**——实测正好是"duration 打印出字节数、
kbits/s 打印出 0"。反推可以看出来：真值就是
`bytes=22700056 / ms=20068`（T1S）和 `bytes=1242849304 / ms=20000`（千兆），
分别对应客户端的 21.6 MB/20.1 s 和 1.16 GiB/20.0 s。

#### 修复（`Cpu0_Main.c`）

把回调签名**逐字照抄 `lwiperf.h`**，并改用 `%llu` + `(unsigned long long)` 打印：

```c
static void lwiperf_report(void *arg, enum lwiperf_report_type report_type,
  const ip_addr_t* local_addr, u16_t local_port, const ip_addr_t* remote_addr, u16_t remote_port,
  u64_t bytes_transferred, u32_t ms_duration, u32_t bandwidth_kbitpsec)
{
  ...
  Ifx_Lwip_printf("IPERF report: type=%d, remote: %s:%d, total bytes: %llu, duration in ms: %"U32_F", kbits/s: %"U32_F"",
    (int)report_type, ipaddr_ntoa(remote_addr), (int)remote_port,
    (unsigned long long)bytes_transferred, ms_duration, bandwidth_kbitpsec);
}
```

（这一版与基座工程 `tc397_lwip_iperf/Cpu0_Main.c` 完全一致——那个工程本来是对的，
是本工程重写时抄旧版抄错的。）

#### 修复后实测（板端自报）

```
# 10BASE-T1S，PC 侧 iperf -t 20 -w 64K 得到 9.05 Mbits/sec
IPERF report: type=0, remote: 192.168.1.1:12955, total bytes: 22700056,
              duration in ms: 20066, kbits/s: 9050          <- 与 PC 侧一致

# 1000BASE-T1，PC 侧 345 Mbits/sec
IPERF report: type=0, remote: 192.168.0.2:6405, total bytes: 518127640,
              duration in ms: 12006, kbits/s: 345245         <- 与 PC 侧一致
```

---


## 6. 网络端到端测试（需要 PC）

PC 侧网卡已设好：`以太网 16` = 192.168.1.1（10BASE-T1S USB 适配器），
`以太网 2` = 192.168.0.2（Intel I350-T4 #2，接 1000BASE-T1 转换器，转换器设为 1000M Master）。

```powershell
cd C:\github\embedded\tc397

# ping
ping -n 4 192.168.1.100      # 10BASE-T1S
ping -n 4 192.168.0.100      # 1000BASE-T1

# iperf2（板端 lwiperf 是 iperf2 server，TCP 5001，随固件自启动）
.\tools\iperf.exe             -c 192.168.1.100 -p 5001 -t 15 -w 32K -M 1024   # T1S
.\tools\iperf-2.2.1-win64.exe -c 192.168.0.100 -p 5001 -t 15 -w 16K            # 1000T1
```

实测：

```
PS> ping -n 4 192.168.1.100
来自 192.168.1.100 的回复: 字节=32 时间=1ms TTL=255
来自 192.168.1.100 的回复: 字节=32 时间<1ms TTL=255
来自 192.168.1.100 的回复: 字节=32 时间<1ms TTL=255
来自 192.168.1.100 的回复: 字节=32 时间<1ms TTL=255
    数据包: 已发送 = 4，已接收 = 4，丢失 = 0 (0% 丢失)

PS> ping -n 4 192.168.0.100
来自 192.168.0.100 的回复: 字节=32 时间<1ms TTL=255   （4/4，0% 丢失）

PS> .\tools\iperf.exe -c 192.168.1.100 -p 5001 -t 20 -w 64K
[ ID] Interval       Transfer     Bandwidth
[376]  0.0-20.1 sec  21.6 MBytes  9.05 Mbits/sec      （修复前 8.85~8.90）

PS> .\tools\iperf-2.2.1-win64.exe -c 192.168.0.100 -p 5001 -t 20 -w 64K
[ ID] Interval       Transfer     Bandwidth
[  1] 0.00-20.01 sec   921 MBytes   497 Mbits/sec
```

会话结束后串口会打出板端自己的统计（应与 PC 侧一致，见 §5.3）：

```
letter:/$ IPERF report: type=0, remote: 192.168.1.1:12955, total bytes: 22700056, duration in ms: 20066, kbits/s: 9050
letter:/$ IPERF report: type=0, remote: 192.168.0.2:6405, total bytes: 518127640, duration in ms: 12006, kbits/s: 345245
```

板端反向 ping（板 → PC）：

```
>>> ping 192.168.1.1
Reply from 192.168.1.1: bytes=32 seq=0 time=2 ms
Reply from 192.168.1.1: bytes=32 seq=1 time=0 ms
Reply from 192.168.1.1: bytes=32 seq=2 time=0 ms
Reply from 192.168.1.1: bytes=32 seq=3 time=0 ms
PING statistics: 4 sent, 4 received, 0% loss

>>> ping 192.168.0.2
PING statistics: 4 sent, 4 received, 0% loss
```

### 与独立工程的对照

| 指标 | 独立工程 | 本工程 | 说明 |
| --- | --- | --- | --- |
| 10BASE-T1S iperf | 8.66 Mbps（`tc397_lan8651_t1s`） | **9.05 Mbps** | 瓶颈是 10 Mbit/s 线速，一致 |
| 1000BASE-T1 iperf | 359 Mbps（`tc397_lwip_iperf`） | **386 Mbps** | 同一 PC，受 PC 侧中断裁决限制；修复 lwIP 定时器关中断问题后从 342 → 386 |
| SD 写 / 读 | 4855 / 11505 KB/s（`tc397_sdmmc`，8 KB 缓冲） | **10778 / 17355 KB/s**（32 KB 缓冲） | 缓冲放到 LMU 后 DMA 不再和 CPU 抢 DSPR0，且 32 KB = 1 cluster |

> 千兆 342 Mbps 与 GCC/Ubuntu 基线 592 Mbps 的差距在 **PC 侧**（网卡中断裁决），不是板子：
> 详见 `../tc397_lwip_iperf/README.md` §7.8 与 `../handover/2026-09-20_tc397_iperf_window_fix.md`。

---

## 7. 各外设单独验证命令与日志

### 7.1 ADC

```
>>> adc
AN   Signal    Pin      Ext      Raw   Src
AN16 VUC       3.309V   ...
AN20 3V3       3.248V
AN21 1V25      1.235V
AN22 0V9       0.916V
...
VREF=5.0V(12bit); ext=pin*50/3 (47K+3K); HW_VERSION vuc~=pin*11
```

自检容差：VUC 3.31±0.35、3V3 3.25±0.35、1V25 1.24±0.15、0V9 0.92±0.12。
AN17/18/19/24..29/32/33/36..39 是 P40.x 复用的 GPIO，不采样（表中标 `Reserved`），所以是 33/48。

### 7.2 CAN

```
>>> canpair
canpair: 1 round(s), len=8 FD+BRS, pairs 0-1..10-11
  can0->can1: PASS (id=100 len=8 FD+BRS)
  can1->can0: PASS (id=140 len=8 FD+BRS)
  ...
canpair done: ALL PASS (0 fail(s))

>>> canstat
fMCAN=80.00 MHz nFAULT=0 live=off
ch | rx/tx/ovf/bo/rst | pend/drop | TEC REC BO | NBTP DBTP
 0 | 0/3453/0/0/0 | 0/0 | 0 0 0 | 0x06030E03 0x00800B22
 1 | 3453/0/0/0/0 | 16/0 | 0 0 0 | 0x06030E03 0x00800B22
 ...
```

### 7.3 FlexRay

```
>>> fr init
FR bring-up start ...
FR bring-up OK (rc=0)
FR0A(ERAY0) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x04004304 CCSV=0x00360302 EIR=0x00000016
FR1A(ERAY1) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x04004304 CCSV=0x00410302 EIR=0x00000016

>>> fr test 5
... 5 轮双向 10/10 PASS

>>> bench fr
 FLEXRAY: 200 frames x16B in 1000 ms = 200 frame/s sustained
```

### 7.4 TLF35584

```
>>> tlf
DEVSTAT=0xFA STATE=NORMAL TRK2=1 TRK1=1 COM=1 STBY=1 VREF=1
VMONSTAT=0xFC (TRK2/1/VREF/COM/VCORE/STBY ready)
SS1(P33.9)=1(high/normal) WDI(P14.3)=0 ERR(P33.8)=1 lock=locked baud=2000000 xfer=7 tout=0
```

上电时 `Tlf_Init()` + `Tlf_AutoInit()` 自动跑 INIT→NORMAL 序列并打印：
`TLF35584: auto-init OK (DEVSTAT 0x?? -> 0xFA NORMAL, SS1=1)`。

> `IF=0x84` 是 WWD/FWD 相关的历史中断标志，`DEVSTAT` 仍是 NORMAL、`SS1=1`，
> 与独立 `tc397_tlf35584` 工程的现象一致；要清零可跑 `tlf help` 里的命令。

### 7.5 SD 卡

```
>>> sd init
disk_initialize(0) -> 0x00
f_mount -> OK (0)
SDMMC: RCA=0x0001 state=0x00 type=SDmem cap=SDHC/SDXC(block)(0x0C)
Clk: SDCLK=50000 kHz (CLKCTL=0x000F FREQ_SEL=0 PRESET_VAL_ENABLE=1)
Capacity: 61067264 sectors x 512B = 29818 MiB (~29.1 GiB)
  source: read probe (32 CMD17 attempts) - this IP does not latch R2, see 'sd csd'
FS: FAT32, cluster=64 sectors, free=953801 clusters (~29806 MiB)

>>> bench sd 8
 SD     : 8 MB write 975 ms = 8402 KB/s | read 473 ms = 17319 KB/s | verify OK
```

### 7.6 LAN8651 10BASE-T1S

```
>>> t1stat
DEVID=0x00086512 SYNC=0 RESETC=0 oa_cfg=0x9006
PLCA en=1 id=1 ncnt=8 pst=1 tot=0x0020 burst=0x0080
PHY bmcr=0x0000 bmsr=0x0805(link=1) id=0x0007/0xC1B3
MAC ncr=0x0C(TXEN=1 RXEN=1) ncfgr=0x02020040 nsr=0x04
BUF rba=0 txc=48 irq=idle(1)
```

### 7.7 GETH 1000BASE-T1

```
>>> ifconfig
netif 0: t11 IP 192.168.1.100 NM 255.255.255.0 GW 192.168.1.1
  HWaddr 02:00:00:10:BA:5E MTU 1500 flags 0x1F
  link UP
netif 1: en0 IP 192.168.0.100 NM 255.255.255.0 GW 192.168.0.1
  HWaddr DE:AD:BE:EF:FE:ED MTU 1500 flags 0x0F
  link UP

>>> ethstat
ETH rx_ok=91 rx_err=0 rx_nobuf=0 tx=1 rbu=0 isrRx=... isrTx=...
sysbus=0x00005000 rxctl=0x00200c01 txctl=0x00200011
```

### 7.8 上电启动日志

```
TC397 Letter-Shell v1.1.0 (no shell)

TC397 COMBINED PERIPHERAL SELF-TEST
ADC | CAN x12 | FlexRay | TLF35584 | SD | 10BASE-T1S | 1000BASE-T1 | UART shell
Console: ASCLIN0 P14.0/P14.1 921600 8N1.  Try 'selftest' or 'help'
ChipID: 0xAF239793 CHREV=0x..  SCU_ID: 0x........ RSTSTAT: 0x........
STM: 100000000 Hz  CPU: 300000000 Hz  uptime: 0 ms
DTS raw=0x.... -> 24.00 C
TLF35584: auto-init OK (DEVSTAT 0x.. -> 0xFA NORMAL, SS1=1)
YT8011AN: link UP after 1953 polls
LWIP   : MAC DE:AD:BE:EF:FE:ED
LWIP   : IP  192.168.0.100
LWIP   : NM  255.255.255.0
LWIP   : GW  192.168.0.1
LAN8651 DEVID=0x00086512 model=0x8651 rev=2
LAN8651: TC6 over QSPI4 20000000 Hz, PLCA id=1 cnt=8, MAC 02:00:00:10:BA:5E
LAN8651: netif t1 max up, IP 192.168.1.100
LAN8651: IP=192.168.1.100 MASK=255.255.255.0 GW=192.168.1.1
lwIP iperf server ready (TCP 5001)
UDP echo listening on port 9
LINK   : UP   1000M full-duplex
```

---

## 8. 与独立工程相比改了什么

合并本身必须动的地方，以及顺手修掉的问题：

| # | 文件 | 改动 | 为什么 |
| --- | --- | --- | --- |
| 1 | `Configurations/lwipopts.h` | 新增 `LWIP_CHECKSUM_CTRL_PER_NETIF=1`，`CHECKSUM_GEN_*/CHECKSUM_CHECK_*` 改回 1 | GETH 有硬件校验和（TDES3.CIC=3），LAN8651 没有。改成"按 netif 运行期开关"：GETH netif 保持 `DISABLE_ALL`（硬件做），LAN8651 netif 设 `ENABLE_ALL`（软件做） |
| 2 | `Libraries/.../netif_lan8651.c` | **新增**：LAN8651 的 netif 注册 + 链路轮询 + RX 抽取 | 一个 lwIP 两个 netif；GETH 仍是 default route |
| 3 | `Libraries/.../Ifx_Lwip.c` | `Ifx_Lwip_pollReceiveFlags()` 里追加 `IfxLan8651_poll()`；删掉两处 `initUART()` | 前者是唯一"开中断"的主循环轮询点（QSPI4 是中断驱动，不能在关中断区里跑）；后者会打断启动日志（踩坑 6） |
| 4 | `App/can12.c` | `g_can` 移到 LMU | DSPR0 装不下 |
| 5 | `Shell/shell_sd.c` | `s_ioBuf/s_mkfsWork/s_bigBuf` 移到 LMU；`s_bigBuf` 320→96 块 | 同上；96 块仍覆盖链式 ADMA2 |
| 6 | `Libraries/FatFS/mmc_sdmmc.c` | `disk_write_sdmmc()` 增加 `sdmmc_cache_clean(buff, count*512)` | 原工程靠"DSPR 不是 cache"隐式正确；缓冲搬到 cache 的 LMU 后必须显式写回，否则卡上写的是旧数据（表现为 `sd bench` VERIFY-FAIL at word 0）。对 DSPR 地址是 no-op，两种放置都安全 |
| 7 | `Libraries/FlexRay/flexray_dual.c` | `frd_is_ready()` 增加 `prepared` 判断 | 原函数在 `frd_prepare()` 之前调用会解引用空指针 → 数据访问 Trap → **整机静默**（本工程 `bench` 触发过）。独立工程没触发是因为 `fr` 命令总是先 `fr init` |
| 8 | `Shell/shell_flexray.c` | `Shell_Get()` → `shellGetCurrent()` | 本工程用的 letter-shell 版本 API 名不同 |
| 9 | `Shell/shell_t1s.c` | **新增**：从 `tc397_lan8651_t1s` 的 `shell_port.c` 抽出 LAN8651 命令；`link`→`t1link` | 避免与 GETH 的 YT8011 `link` 重名；`ifconfig`/`ping` 用 GETH 版（遍历 `netif_list`，两个网口都能用） |
| 10 | `Configurations/ConfigurationIsr.h` | 新增 QSPI2(50/51/52)、QSPI4(60/61/62) 优先级 | GETH 保持 100/101 最高；QSPI2/QSPI4 用不同优先级避免同级别互不抢占 |
| 11 | `build.ps1` | ninja 优先用 AURIX Studio 自带的；**每次构建前删除 `.ninja_deps`** | 见第 9 节踩坑 1 |
| 12 | `App/selftest.c/.h`、`Shell/shell_port.c`、`Cpu0_Main.c` | **新增** `selftest`/`stat`/`bench` 命令与合并后的启动/主循环 | 本工程的核心交付 |
| 13 | `CMakeLists.txt`（GCC 分支） | **去掉 `-fdata-sections`**（保留 `-ffunction-sections`） | TriCore-GCC 会把每个静态变量放到裸 `.<sym>` 段，LSL 的 copy/clear 表只覆盖 `.data/.bss` → 孤儿段，启动不初始化。详见第 9 节踩坑 10（与 `tc397_sdmmc` §1.3 同一个坑） |
| 14 | `Libraries/.../Ifx_Lwip.c` | `Ifx_Lwip_pollTimerFlags()` 的 lwIP 定时器**不再关中断运行** | **串口被阻塞 + T1S 首秒掉速的根因**，详见 §5.2 |
| 15 | `Libraries/LAN8651/lan8651.c/.h` | SPI 超时改成基于 STM 的 1 ms + 3 次重试 + 状态复位；新增 `SPI timeouts/busy/recovered`、`TX hdrb/fail` 计数器 | 原来 2,000,000 次循环 ≈ 300 ms 的超时会卡死主循环；计数器从 `t1stat` 可读 |
| 16 | `Libraries/.../ethernetif_lan8651.c` | `tx_error` 只前 8 次打印（带累计值） | 在 TX 路径里刷串口会把问题放大 |
| 17 | `Cpu0_Main.c` | `lwiperf_report()` 的回调签名改回 `u64_t bytes_transferred`（并用 `%llu` 打印） | 本仓库的 `lwiperf` 已把字节计数器改成 64 位，重写 `Cpu0_Main.c` 时写成了 32 位，导致后面实参整体读错 → `kbits/s` 恒 0。详见 §5.3 |
| 18 | `Shell/letter-shell/src/shell_cfg.h` | 给 `SHELL_CFG_USER` 加默认值 `"shell_cfg_user.h"` | ADS 的 `.cproject` 里没有任何 `-D`，不兜底则 `shell.c` 看不到用户配置 → `SHELL_TASK_WHILE` 回落成 1（`shellTask()` 死循环）+ `Shell` 结构体布局错位 → 上电有打印、输入无响应。详见 §12 与第 9 节踩坑 16 |
| 19 | `.cproject`（两个 TASKING 配置） | 各加 `--language=+gcc`（插件里默认 false） | ADS 的 TASKING 默认只有 `+volatile`，letter-shell 的 `##__VA_ARGS__` 会让 cctc 报 68 个 `E250`、Build Failed。详见 §12 |

---

## 9. 踩坑记录（新会话别重踩）

1. **`.ninja_deps` 污染 → ninja 增量构建必失败**
   TASKING 的 `--dep-file` 写成 make 风格的两行对（`target : dep` / `"dep" :`），ninja 解析后会把
   一个截断的目录路径写进 `.ninja_deps`（本工程是 `.../App`，`tc397_lwip_iperf` 是
   `.../Configurations/Debug`）。下次 ninja 启动 stat 这个路径直接报错退出：
   ```
   ninja: error: FindFirstFileExA("C:/.../tc397_selftest/App): The filename, directory name,
   or volume label syntax is incorrect.
   ```
   **与 ninja 版本无关**（PyPI 1.13.0、AURIX Studio 1.13.2、WinGet 1.13.2 都复现）。
   规避：构建前删掉 `.ninja_deps`（本工程 `build.ps1` 已自动做），或者干脆 `-Action rebuild`。
   代价：删掉后头文件改动不再自动触发重编，改头文件请用 `-Action rebuild`。
2. **`lwipopts.h` 注释里不能出现 `*/`**：写 `CHECKSUM_GEN_*/CHECKSUM_CHECK_*` 会把注释提前结束，
   cctc 报几十条 `E207/E208` 语法错误。
3. **DSPR0 只有 240 KB**：8 个工程合并后要 ~390 KB。合并时先按第 8 节把大缓冲搬到 LMU，
   否则链接报 `ltc E112: cannot locate N section(s)` + `requirement: xxx bytes of RAM area in
   space mpe:vtc:linear`。`ltc` 只列前 10 条，**要看 `-Wl-mf` 生成的 `.map` 里的 "Memory usage" 表**。
4. **`#pragma section` 作用域要收窄**：TriCore-GCC 的 `#pragma section ".lmubss" aw` 会连 const 对象
   一起改默认段，导致 `SHELL_EXPORT_CMD` 的 `section("shellCommand")` 冲突：
   `error: section of 'shellCommandsd' conflicts with previous declaration`。
   必须在 `SHELL_EXPORT_CMD` 之前用 `#pragma section`（GCC）/ `#pragma section farbss "bss_cpu0"`（TASKING）恢复。
5. **缺 `<stdio.h>` 会静默产生错误代码**：`netif_lan8651.c` 里漏了 `<stdio.h>`，`snprintf` 被隐式声明
   （`ctc W505`），打印出来的 MAC 是 `10:BA:5E:80032390:9006:`（栈上的垃圾）。
   凡是新写的文件，用 `snprintf` 就必须 `#include <stdio.h>`。
6. **`Ifx_Lwip_init*()` 内部会再调一次 `initUART()`**：会重新初始化 ASCLIN0 的收发环，
   把正在输出的启动横幅切成碎片（`ADC | CAN x12 | FlexRa YT8011AN: link UP after 1953 polls`）。
   本工程已去掉这两处调用。
7. **板子"没反应"先看是不是被 Trap 了**：`frd_is_ready()` 的空指针 Trap 让整机静默、串口无输出、
   复位才恢复。遇到这种情况先用 `AURIXFlasher -start on` 复位，再想是不是某个"看起来无害"的查询函数
   在未初始化时解引用了外设指针。
8. **串口脚本要能放大单条命令的空闲超时**：`selftest`（FlexRay 冷启动 ~1 s）、`sd mkfs`（3.7 s）
   中途可能长时间无输出。`tc397/temp/st_shell.py` 支持 `@<秒>:<命令>` 前缀。
9. **烧录偶发 `Cannot initialize device connection`**（约 1/5 概率）：等 3 秒重试即可，与固件无关。
10. **TriCore-GCC 的 `-fdata-sections` 会产生“孤儿段”（家族工程通用坑）**
    tri­core-gcc（13.x，`/opt/tricore-gcc`）的 `-fdata-sections` 把每个静态变量放到**裸 `.<sym>` 段**
    （如 `.shellList`，而不是 `.bss.shellList`）。而 `Lcf_Gnuc_Tricore_Tc.lsl` 只把
    `*(.data)/*(.data.*)/*(.bss)/*(.bss.*)` 收进 `.data/.bss`，copy/clear 表也只列这些输出段
    → 裸段虽被分配但**启动时不会被清零**，变量保留上电随机值。
    实测后果（`tc397_sdmmc` README §1.3）：`shellList[1..4]` 野指针，`shellGetCurrent()` 跳野指针 trap，
    现象是**上电串口无输出**，小固件/换命令数时又能碰巧跑起来。
    **修复：`CMakeLists.txt` 去掉 `-fdata-sections`**（保留 `-ffunction-sections`，代码段不需初始化，
    `--gc-sections` 仍能删无用代码）。注意 ADS 的 tricore-gcc11 11.3.1 会正常生成 `.bss.<sym>`，
    所以 Windows GCC 构建看不出问题，**只有 Ubuntu `/opt/tricore-gcc` 会中招**——本工程 `build.sh` 就是走那条路。
11. **“关中断跑 lwIP 定时器”在多网口下是致命的**（本项目最重要的一条）
    原 `tc397_lwip_iperf` 把 `tcp_fasttmr/tcp_slowtmr/etharp_tmr` 放在关中断区里，理由是
    “RX ISR 会调 lwIP 核”。但本工程的 GETH RX ISR **明确不碰 lwIP**（只清 DMA 状态位，
    真正排空在主循环），所以关中断毫无必要，而且会死锁：`tcp_fasttmr()` 发的延迟 ACK
    要经过 LAN8651 的 `low_level_output()`，而它必须等 QSPI4 中断才能完成一笔 SPI 传输——
    中断被屏蔽 → 必然超时 → 丢帧 + 主循环被卡住（+UART RX FIFO 溢出丢字符）。
    现象就是 §5.2 里的 `tx_error len=60` + 首秒掉速 + 串口成片失聪。
    **写第二个（SPI/中断驱动的）netif 时，先确认 lwIP 定时器不是在关中断下跑的。**
12. **SPI 超时不要用“循环次数”**：`LAN8651_SPI_TIMEOUT_LOOPS = 2000000` 在不同优化级别/主频下
    含义差很多（本板上约 300 ms），一旦超时就是把主循环整个卡住。用 STM 换算成时间（本项目 1 ms）。
13. **调试串口的 COM 号会变**：本机曾从 `COM169` 变成 `COM162`（CH343 重新枚举）。
    脚本里传的端口不对会报 `could not open port`；先用
    `python -c "import serial.tools.list_ports as lp;[print(p.device,p.description) for p in lp.comports()]"` 确认。
14. **回调函数的参数类型必须和头文件逐字一致（TriCore ABI）**：本仓库的 `lwiperf.h` 里
    `bytes_transferred` 是 `u64_t`，本工程写成 `u32_t`。**不是"截掉高 32 位"那么简单**——
    64 位实参在 TriCore 上占另一套寄存器/栈位置，声明错了会让**后面所有实参整体错位**，
    表现为 `kbits/s` 恒 0、`duration` 打印出字节数。
    **规则：实现某个库的回调时，签名直接从它的头文件拷过来（包括 `u64_t`/`u32_t` 这种细节）。**
15. **不要看一次 iperf 数字就下结论**：千兆侧在同一固件上会在 345~500 Mbps 之间波动
    （PC 侧网卡中断裁决/后台负载），SD 写也会偶尔从 11 MB/s 掉到 4 MB/s（卡的内部 GC）。
    记录时给区间和测量条件，不要只写一个最好值。
16. **ADS 的托管构建（`.cproject`）和 CMake 构建是两套参数，必须逐项对齐**
    ADS 的默认参数在插件里（GCC：`-fno-common -fstrict-volatile-bitfields -fdata-sections
    -ffunction-sections -mtc162` + `-T ../Lcf_Gnuc_Tricore_Tc.lsl -nocrt0`；TASKING：
    `--language=+volatile` 等），**与 CMake 有两处不同，都会真出问题**：
    (a) `.cproject` 里**一个 `-D` 都没有**（GCC 配置连 “Defined symbols” 选项都没有）→
        `shell.c` 看不到 `shell_cfg_user.h` → `SHELL_TASK_WHILE` 回落成 1、`Shell` 结构体布局
        与 `shell_port.c` 不一致 → **上电串口有打印、敲回车没反应**（详见 §12.1）；
    (b) TASKING 默认没有 `--language=+gcc` → letter-shell 的 `##__VA_ARGS__` 报 `E250`
        → **ADS 里 TASKING 根本编不过**（详见 §12）。
    要查 ADS 到底传了什么参数，去读 `plugins/*.jar` 里的 `plugin.xml`（jar 是压缩包，
    `findstr` 搜不到），工具见 §10 的 `adsgrep.ps1` / `adsdump.ps1`。

---

## 10. 中间脚本

`C:\github\embedded\tc397\temp\`（**git-ignored，不进仓库**）：

| 文件 | 用途 |
| --- | --- |
| `st_shell.py` | 本工程主力串口驱动：`python st_shell.py -p COM162 --boot 6 "@180:selftest all"` |
| `st_uart_probe.py` | 串口响应测量：CR 首字节延迟 ×10 + 300 字符粘贴回显完整性 |
| `st_netload.ps1` | 一边跑 iperf 一边测串口延迟（复现/验证 §5.2 那个问题） |
| `st_txerr.ps1` | 跑 iperf 同时抓串口日志，专门找 `tx_error` |
| `bld.ps1` | 直接调 ninja 构建（绕过 build.ps1，方便看完整错误） |
| `memsum2.ps1` | 从 `.map` 提取 "Memory usage" 表 |
| `cmpdir.ps1` | 比较两个工程同名目录的文件差异（合并前确认库一致性） |
| `bfam.ps1` | 批量编译家族工程：`.\bfam.ps1 -Compiler gcc|tasking [-Action rebuild] [-Projects ...]` |
| `bflash.ps1` | 烧录 + 跑命令：`.\bflash.ps1 -Project tc397_selftest -Port COM167 -Cmds 'ver','stat'` |
| `cap_boot.ps1` | **先开串口再复位**，抓完整冷启动日志（否则 banner 已经打完） |
| `adsgrep.ps1` / `adsdump.ps1` | 在 ADS 插件 jar 的 `plugin.xml` 里搜字符串 / 导出断行（查 ADS 默认编译参数用，见第 9 节踩坑 16） |
| `addgccoption.ps1` | 幂等给 `.cproject` 的 TASKING 配置插 `--language=+gcc`，并校验 XML |
| `adscc2.ps1` | 用"ADS 同款 TASKING 参数 + `.cproject` 里的 include 列表"真编指定文件（`-NoGcc` 可复现 E250） |

---

## 11. 已知限制 / 后续可做

1. `selftest` 的 NET 项恒为 SKIP（需要 PC 对端）。要做成全自动，需要 PC 侧常驻一个应答服务。
2. LAN8651 netif 名字是 `t11`（它是第二个加入 lwIP 的 netif，`num=1`）；纯属显示问题。
3. `sd big` / `sd erase` 单次最大 96 块（48 KB）——为省内存从 320 块降下来的；
   要更大需要恢复 `s_bigBuf` 尺寸并确认 LMU 余量（当前 LMU 还空 500 KB，可以调）。
4. 千兆 386 Mbps 仍受 PC 侧网卡中断裁决限制；要在板侧继续挖需先解决 PC 侧
   （见 `../tc397_lwip_iperf/README.md` §7.7）。
5. `sd bench`（8 KB 缓冲）比 `bench sd`（32 KB 缓冲）慢约 4.5 倍，两者都保留了，便于对照。

---

## 12. AURIX Development Studio 里的 TASKING 构建修复（2026-09-22）

> 用户报告：8 个外设工程在 ADS 里用 TASKING 都好了，**只有本工程报 68 个 `ctc E250`、Build Failed**。

### 12.1 根因：本工程漏了 `--language=+gcc`

上一轮（`../handover/2026-09-22_tc397_ads_gui_build_fix.md`）给家族修了两处"只在 ADS 里发作"的问题，
其中 **TASKING 缺 `--language=+gcc`** 那一项当时**漏掉了本工程**——本工程不在那一轮的清单里，
只被顺带改了 `.settings` 和 `Shell/letter-shell/src/shell_cfg.h`，`.cproject` 一直没动。

letter-shell 的 `SHELL_EXPORT_CMD()` 用了 GNU 扩展 `, ##__VA_ARGS__`（`shell.h` 149/187/260 行），
而 ADS 的 TASKING 默认参数只有 `--language=+volatile`（见 ADS 生成的 `subdir.mk`），于是：

```
ctc E250: ["../Shell/letter-shell/src/shell.c" 1237/29] missing argument for "..." parameter
ctc E250: ["../Shell/shell_port.c" 740/113] missing argument for "..." parameter
... 还有 shell_adc.c / shell_adcdbg.c / shell_can.c / shell_flexray.c / shell_sd.c / shell_t1s.c / shell_tlf.c
```

（GCC 侧不受影响：`shell_cfg.h` 里已有 `SHELL_CFG_USER` 兜底，见 §9 踩坑 16。）

### 12.2 修复

`.cproject` 的两个 TASKING 配置（Debug / Release）各加一行——插件里本就有这个开关，只是默认 false：

```xml
<option id="com.infineon.aurix.buildsystem.managed.c.compiler.tasking.gcc.<唯一数字>"
        name="Allow GNU C extensions (--language=+gcc)"
        superClass="com.infineon.aurix.buildsystem.managed.c.compiler.tasking.gcc"
        value="true" valueType="boolean"/>
```

### 12.3 验证

用 **ADS 同款参数**（include 列表也从 `.cproject` 里取，写成 cctc 的 `-f` 选项文件，避免命令行过长）真编：

| 参数 | 结果 |
| --- | --- |
| `--language=+volatile`（ADS 默认 = 修复前） | `Shell/shell_port.c` **FAIL**：`ctc E250`，行号 `740/113…` 与用户日志逐字一致 |
| `--language=+volatile,+gcc`（修复后） | `shell_port.c`、`Cpu0_Main.c` 通过；再抽查 `App/selftest.c`、`shell_t1s.c`、`shell_can.c`、`shell_flexray.c`、`shell_sd.c`、`Ifx_Lwip.c`、`mmc_sdmmc.c`、`flexray_dual.c`、`lan8651.c`、`Ifx_Cfg_Ssw.c` → **10/10 通过** |

后者同时证明：ADS 自动改写过的 include 列表（补了 `App/`、`Libraries/Ethernet/**`、`Libraries/FatFS`、
`Libraries/FlexRay`，删掉了用不到的 iLLD 模块）**是充分的**。
CMake 侧回归：GCC 与 TASKING 全量重编均 **0 error**。

```powershell
# 复现（ADS 默认参数）
& C:\github\embedded\tc397\temp\adscc2.ps1 -Project tc397_selftest -Files 'Shell\shell_port.c' -NoGcc
# 修复后
& C:\github\embedded\tc397\temp\adscc2.ps1 -Project tc397_selftest -Files 'App\selftest.c','Cpu0_Main.c'
```

---

## 13. Ubuntu26 + GCC13 回归：AN3 初始化竞态与队列自检（2026-09-22）

> 本轮回到 Ubuntu26（`/opt/tricore-gcc` 13.4.1），9 工程 Debug + Release 全部 0 error、
> 全部上板实测通过。唯一发现的真实缺陷是本工程的 ADC 偶发 FAIL（`selftest` 报
> `32/48 ch ok, 1 err`），已修复。详情另见 `../handover/2026-09-22_tc397_ubuntu26_gcc13_regression.md`。

### 13.1 现象

烧录后首次 `selftest`：ADC 项 FAIL，`adc` 显示 `AN03 SPARE NO-DATA`，
`adcdbg` 显示 G0 `QSR.FILL=6`（应为 7）、`VFR=0xF7`（RES3 从未有效）、
`Q0R.REQCHNR` 在 0,1,2,4,5,6,7 间循环、**永远跳过 3**。
DAP 直读寄存器（`aurix_flasher -read`）确认：`CHCTR3=0x00030000`（RESREG=3 正确）、
`QMR=0x1`、`RCR3=0x0` 全部正常，`QBUR.V=0`——即 G0 队列里**少了 CH3 这一项入队请求**。

### 13.2 定位过程（关键证据链）

1. 独立工程 `tc397_adc` 的 `App/adc.c` 与本工程**逐字节一致**，iLLD EVADC 源码一致、
   `.cproject` 排除项一致，且独立工程上板后 G0 八通道全有效 → 不是配置错误。
2. 本工程暖复位 6 次全正常；重新烧录后的首次启动有时坏、有时好（3 次烧录中 2 坏 1 好，
   坏时必为 CH3）→ **初始化时序竞态**：某次 `QINR` 写在内核未就绪时丢失，
   而非确定性 bug。
3. 运行时实验：在 `adcdbg` 旁临时加 `adcrepair`（`clearQueue` + 重加 AN0..AN7），
   一次即救活（`FILL 6→7`，`RES3 ALIVE`）→ flush+重加是有效修复手段（实验命令已移除，
   由下面的自检替代）。

### 13.3 修复：`Adc_Init` 尾部队列自检（`App/adc.c`）

健康的状态机是 gate-always + refill，必然总有一项在途，所以 `FILL == count 或 count-1`；
低于此即丢项 → 对该组 `clearQueue` + 重加本组通道 + `startQueue`，并置位
`s_adcQueueRepairs`（按 groupId 的 bitmask，可用 `Adc_QueueRepairFlags()` 读取）：

* `adcdbg` 末行打印 `init queue repairs: 0x00000000`（修复后 3 次烧录启动全为 0，
  干净启动无误报；修复前另有 6 次暖复位全健康）；
* `selftest` 的 ADC 证据串在非零时追加 `[init qrepair=0xXX]`（修好仍判 PASS，
  修的是初始化瞬态，功能无损；若某天看到非零，说明竞态又发作了一次，但已被自动修复）。

### 13.4 同步与兼容

* `tc397_adc` 的 `App/adc.c`、`App/adc.h`、`Shell/shell_adcdbg.c` 已同步**同一份实现**
  （三文件与本工程一致，`diff` 无差异），独立 `adc` 工程同样获得自检保护。
* 改动为纯工具链无关 C 代码，未碰 `CMakeLists.txt` GCC/Tasking 分支、未碰 LSL、
  未碰 `build.ps1`；Windows 侧无需验证（此前 GCC/TASKING 全量 0 error 的结论不受影响）。
* 另修：本工程 `build.sh` 丢了可执行位（`rw-rw-r--`），已 `chmod +x`
  （git 记录为 mode 变更；其余 8 工程原本即 `rwxrwxr-x`）。

### 13.5 本轮上板实测（Ubuntu GCC13 Debug，`/dev/ttyACM0`）

* `selftest`：**9 PASS 0 FAIL 1 SKIP → OVERALL PASS**
  （ADC 33/48 ch ok；CAN 12/12；FlexRay 双节点 6/6；TLF DEVSTAT 0xFA；
  SD 32KB 写 4315~11906 / 读 15515~18856 KB/s；T1S PLCA；GETH 1000M link-up）。
* `bench`：CAN/FlexRay/SD 正常（FlexRay 需先 `selftest` 初始化，属预期行为）。
* 双网口 iperf2：T1S **7.85Mbps**（基线带内），千兆 **343Mbps**
  （本工程参考值 359Mbps，带内；独立 `lwip_iperf` 工程同环境 535Mbps）；
  板端 `IPERF report` 与 PC 侧一致（`kbits/s: 8177` vs 8.18M，u64 修复有效）。
* Release（`build/gcc-rel`）同样 0 error，上板 `selftest` **OVERALL PASS**。

---

## 14. 相关文档

- `../handover/2026-09-22_tc397_ubuntu26_gcc13_regression.md` —— 本轮（Ubuntu26 + GCC13.4.1
  九工程回归 + AN3 初始化竞态修复 + MiniWiggler 掉线恢复）交接说明

- `../handover/2026-09-21_tc397_selftest.md` —— 第一轮（合并 8 个外设 + selftest/stat/bench）交接说明
- `../handover/2026-09-21_tc397_selftest_round2.md` —— 第二轮（串口阻塞 / T1S 首秒掉速 / 孤儿段）交接说明
- `../handover/2026-09-22_tc397_selftest_round3.md` —— 第三轮（板端 IPERF 报告 kbits/s 恒为 0）交接说明
- `../handover/2026-09-22_tc397_ads_gui_build_fix.md` —— ADS（GCC/TASKING）构建修复总说明
- `../tc397_uart_lettershell/README.md`、`../tc397_adc/README.md`、`../tc397_can_x12/README.md`、
  `../tc397_flexray/README.md`、`../tc397_tlf35584/README.md`、`../tc397_sdmmc/README.md`、
  `../tc397_lan8651_t1s/README.md`、`../tc397_lwip_iperf/README.md` —— 各外设的详细文档

---

## 15. rev B 新板适配（2026-12-16）

> 固件：Ubuntu26 + tricore-elf-gcc 13.4.1 Debug（`build/gcc`），`FW Dec 16 2026 15:01:15`；
> 日志：`../temp/revb_core_regression.log`（整段在 `/tmp/tc397_bench.lock` 内运行，
> 由 `../tools/revb_core_test.py --boot-reset` 驱动）、`revb_core_build_selftest.log`、
> `revb_core_flash_selftest.log`。

### 15.1 板卡差异与 ChipID / board rev 识别

| 项 | rev A 旧板 | rev B 新板 |
| --- | --- | --- |
| 板上芯片 | SAK-TC397XX-256F300S BD | SAL-TC397XXP-256F300S BD |
| SCU_CHIPID 实测 | `0xAF239793`（CHREV=0x13） | `0x8F239793`（CHREV=0x13） |
| 屏蔽 UCODE 后 base | `0xAF019793` | `0x8F019793` |
| TF 卡 | 32GB microSD FAT32 | 64GB TF FAT32（60906 MiB） |
| AN23 R36 | 1K（10K+1K，pin=VUC/11） | 2K（10K+2K，pin=VUC/6） |
| SD 32KB 缓冲写/读 | 5825~11130 / 17210~19801 KB/s | 4366~5043 / 16169~16227 KB/s（见 §15.3） |

* 两板实测 ChipID 只差 bit29（VART 位）：`0xAF239793` vs `0x8F239793`；UCODE 字段
  [23:17] 实测为 0x11（贡献 `0x220000`，datasheet addendum 注明该字段不是芯片身份），
  屏蔽后 base 为 `0xAF019793` / `0x8F019793`；datasheet addendum v1.5 Table 1 对
  BD step `SAL-TC397XP-256F300S BD` 给出的 Chip ID 正是 `0x8F019793`。
* 新增 `App/board.h`：`Board_Detect()` 屏蔽 UCODE 后比较 base，`Board_RevName()` 返回
  `rev A`/`rev B`/`unknown`，`Board_PartName()` 返回对应料号；未知值走 `unknown` 兜底，
  不误判也不让 CORE/CLOCK FAIL。
* 启动日志、`mcu`、`version`、`uid`、`selftest` 表头、`selftest` CORE/CLOCK 项、`stat`
  均打印 board rev；实测（rev B）：
```
ChipID: 0x8F239793 CHREV=0x13 board: rev B (SAL-TC397XXP-256F300S BD)  SCU_ID: 0x00C4C0C1 RSTSTAT: 0x10010010

=== MCU Info ===
ChipID  : 0x8F239793 (CHREV=0x13, base 0x8F019793)
Board   : rev B (SAL-TC397XXP-256F300S BD)
...
 1 CORE/CLOCK   PASS  ChipID 0x8F239793 (rev B) CPU 300 MHz STM 100 MHz tick 1622 ms

 MCU      : ChipID 0x8F239793 (rev B)  CPU 300 MHz  STM 100 MHz  temp 23 C  uptime 24087 ms
```
* `CORE/CLOCK` 判定不变：ChipID≠0 + CPU≥100MHz + STM=100MHz；rev A/rev B 均 PASS。

### 15.2 ADC：AN23 分压改动、selftest 判定与全表实测

| 项 | rev A | rev B |
| --- | --- | --- |
| R35 / R36 | 10K / 1K | 10K / 2K |
| AN23 引脚电压 | VUC/11（≈0.30V） | VUC/6（≈0.55V） |
| 换算 | `vuc = pin * 11` | `vuc = pin * 6` |
| 本次实测 AN23 | — | pin=0.552V raw=452 -> **vuc~3.311V**（AN16 VUC=3.308V） |

* 改动：`App/adc.h` 新增 `App/board.h` 自动识别 rev A/B，`Adc_HwVer_ToVuc()` 按 `SCU_CHIPID` 自动选 `*11`（rev A）/`*6`（rev B）；`App/adc.c` AN23
  行注释、`Shell/shell_adc.c` 文件头与 `adc` 末尾图例改为
  `HW_VERSION vuc~=pin*6 (rev B 10K+2K)`；`tc397_adc` 三处同步（两工程 `App/adc.*`、
  `Shell/shell_adc.c` 逐字节一致）。旧固件按 `*11` 在 rev B 输出 `vuc~6.056V` 是错的。
* `selftest` ADC 阈值复核：VUC 3.31±0.35、3V3 3.25±0.35、1V25 1.24±0.15、0V9 0.92±0.12
  在新板实测值下都留有充足余量；另新增 AN23 一致性检查：已知板版本时按板 rev 换算
  VUC（rev B `*6`，rev A `*11`，未知 rev 跳过），与 AN16 直测 VUC 偏差 >0.40V 才计 bad。
  实测偏差 0.002~0.003V，证据串：
  `VUC=3.31(3.31) 3V3=3.28(3.25) 1V25=1.25(1.24) 0V9=0.91(0.92) HW=3.31(3.31)`
  与 `HW_VERSION AN23 -> VUC 3.311V vs AN16 VUC 3.308V (rev B 10K+2K, *6 divider)`。
* rev B 全表实测（`temp/revb_core_regression.log` 中 `adc`）：

| AN | 信号 | Pin (V) | Raw | 换算/说明 |
| --- | --- | --- | --- | --- |
| AN08 | VPREREG | 0.348 | 285 | ext 5.798V |
| AN09 | VS1 | 0.685 | 561 | ext 11.414V |
| AN10 | VBAT | 0.706 | 578 | ext 11.759V |
| AN11 | ETH_INH | 0.197 | 161 | ext 3.276V |
| AN12 | CAN0_INH | 0.697 | 571 | ext 11.617V（CAN 初始化后 INH 约 11.6V） |
| AN13 | IG | 0.719 | 589 | ext 11.983V |
| AN14 | HSS0 | 0.000 | 0 | ext 0.000V（HSS 关断） |
| AN15 | HSS1 | 0.000 | 0 | ext 0.000V（HSS 关断） |
| AN16 | VUC | 3.308 | 2710 | 直连 |
| AN20 | 3V3 | 3.286 | 2692 | 直连 |
| AN21 | 1V25 | 1.251 | 1025 | 直连 |
| AN22 | 0V9 | 0.911 | 746 | 直连 |
| AN23 | HW_VERSION | 0.552 | 452 | **vuc~3.311V**（×6，与 AN16 吻合） |
| AN35 | T1S_INH | 3.281 | 2688 | 直连 |
| AN40 | EXTADC0 | 0.721 | 591 | ext 12.024V（外接 12V） |
| AN47 | EXTADC7 | 0.719 | 589 | ext 11.983V（外接 12V） |
| AN41~46 | EXTADC1~6 | 0.000~0.001 | 0~1 | 悬空≈0V |
| AN0~7/30/31/34 | SPARE | 0.374~0.405 | 306~332 | 悬空预留 |
| AN17~19/24~29/32/33/36~39 | P40-GPIO | — | — | Reserved，不采样 |

* `tc397_adc` 工程已编译并烧录实测一次（`temp/revb_core_adc_project.log`）：`adc` 输出与
  上表一致（AN16 3.309V、AN20 3.290V、AN21 1.251V、AN22 0.908V、AN23 pin 0.552V
  vuc~3.311V），图例为 `HW_VERSION vuc~=pin*6 (rev B 10K+2K)`；测完已重新烧回
  `tc397_selftest` 固件（`temp/revb_core_flash_selftest_final.log`）。

### 15.3 SD 64GB FAT32：容量、写性能诊断与 3 次重复数据

**卡/文件系统状态**（`sd init` / `sd info` / `sd free` / `sd clk meas`）：
```
SDMMC: RCA=0xAAAA state=0x00 type=SDmem cap=SDHC/SDXC(block)(0x0C)
Clk: SDCLK=50000 kHz (CLKCTL=0x000F FREQ_SEL=0 PRESET_VAL_ENABLE=1)
Capacity: 124735488 sectors x 512B = 60906 MiB (~59.5 GiB)
  source: read probe (34 CMD17 attempts) - this IP does not latch R2, see 'sd csd'
FS: FAT32, cluster=64 sectors, free=1948192 clusters (~60881 MiB)
clk meas: data phase 21 us/block -> effective SDCLK = 48311 kHz (nominal 50 MHz)
```
* **cluster = 64 sectors = 32 KB**（不是 64 KB）；与旧 32GB 卡相同。
* **写慢不是 64KB cluster 造成的读-改-写**：自检 32KB 缓冲恰好等于 1 个 cluster，
  `f_write()` 从文件偏移 0（扇区/簇对齐）整簇写，直接调用 `disk_write()`（64 块），
  无 RMW；`sd write` 的 8KB 分块在扇区对齐时同样直接 `disk_write()` 16 块，无 RMW。
  因此**不把自检缓冲升到 64KB**（保持 LMU 32KB；且 64KB = 2 个 32KB cluster，只是两次写）。
* 写速度随缓冲/测试方式变化很大（3 次重复，rev B）：
  | 命令（缓冲） | 写 | 读 | 备注 |
  | --- | --- | --- | --- |
  | `selftest` / `selftest all`（32KB 单次写） | **5043 / 5021 / 4366 KB/s** | 16218 / 16169 / 16227 KB/s | 3 次；另 15:00 两次 4972/5152；早期旧固件一次 1825 为离群值 |
  | `bench sd 2`（32KB 缓冲，2MB） | 6965 / 7340 / 7907 / 8641 KB/s | 16253 KB/s | 含 `bench` 默认那次，共 4 次 |
  | `bench sd 8`（32KB 缓冲，8MB） | 8216 KB/s | 16318 KB/s | — |
  | `sd bench 4`（8KB 缓冲，4MB） | 3250 / 3346 / 3170 KB/s | 11838 / 12047 / 11838 KB/s | 3 次 |
  | `sd bench 8`（8KB 缓冲，8MB） | 3065 KB/s | 11441 KB/s | — |
  | `sd write` 32KB（8KB 分块+close） | 1777 / 1000 / 1600 KB/s（18/32/20 ms） | 10666 KB/s（3ms） | 文件小、固定开销占比大 |
  | `sd write` 64KB / 128KB / 256KB / 512KB / 1MB / 4MB | 2064 / 2723 / 3160 / 3200 / 3250 / 3271 KB/s | — | 早期诊断，随文件增大趋近 3.2 MB/s |
* 结论：
  1. 32KB 缓冲（=1 cluster）确实比 8KB 缓冲快约 **2.2~2.7 倍**（写 7.0~8.6 vs 3.1~3.4 MB/s；
     读 16.2 vs 11.4~12.0 MB/s），旧 README "对缓冲敏感" 方向正确，但机制是**多块写
     命令大小/次数**，不是读-改-写；32KB 已是本卡最优，无需 64KB。
  2. 新 64GB 卡的持续写（32KB 缓冲 7.0~8.6 MB/s）低于旧 32GB 卡（10.8~11.3 MB/s），
     32KB 单文件写 4.4~5.0 MB/s（旧卡 5.8~11.1）；读 16.2 MB/s（旧卡 17~19.8）。
     慢主要来自卡本身的写入特性/状态波动；自检 1825 KB/s 是单次离群，本轮 5 次为
     4366~5152 KB/s。固件侧（ADMA 50MHz/4-bit、32KB 缓冲）已验证无配置瓶颈。
  3. **异常记录**：2026-12-16 14:54 诊断中 `sd bench 4` 曾 1 次写失败于 3800/4096KB：
     `write FAILED at 3800/4096 KB: DISK_ERR(hard error in low level disk I/O)`，下一条
     `sd bench 4` 重试即成功（`sd st`: disk_status=0x00、R1=0x00000900 TRAN、lock=0；
     `sd regs`: EISTR=0、NISTR=0x0008）。其后稳定性测试 3 次、本轮回归 3 次 `sd bench 4`
     + 1 次 `sd bench 8` 均通过（约 1/9 次失败，间歇性，未定位到固定条件，列为风险项）。

### 15.4 rev B 回归结果（`temp/revb_core_regression.log`）

* `selftest all` 连续 2 次：**9 PASS / 0 FAIL / 1 SKIP -> OVERALL PASS**，内容一致：
  CORE/CLOCK rev B PASS；UART0 921659 baud 8N1 PASS；ADC 33/48 ch、0 err、0 rail bad、
  HW=3.31(3.31) PASS；CAN 12/12 links、0 fail/retried PASS；FlexRay FR0A/FR1A
  NORMAL_ACTIVE、6/6 frames PASS；TLF35584 DEVSTAT 0xFA NORMAL、SPI link ok PASS；
  SD 60906 MiB FAT32、32KB w 5043/5021、r 16218/16169、verify OK PASS；
  LAN8651 T1S PLCA on、link up PASS；GETH 1000M full-duplex link-up PASS；NET(PC) SKIP。
* `selftest core` / `selftest adc` / `selftest sd` 单组模式实测各只打印对应项并 PASS
  （修复了原先 `cmd_selftest` 忽略 `<key>`、任何参数都跑全量的问题；见 §15.5）。
* `bench`（rev B）：UART 4096B / 33560 us（3072B 节流理论 33333 us，+0.7%）；
  CAN0→1 3450 frames/500ms = 6900 frame/s（约 3532 kbit/s 净荷，RX overflow 0）；
  FlexRay 200 frame/s；SD 2MB 写 6965 KB/s、读 16253 KB/s、verify OK。
* 日志文件：`temp/revb_core_regression.log`（完整串口会话，含开机日志）、
  `temp/revb_core_baseline1.log`（改前基线：ChipID/AN23*11/SD 状态）、
  `temp/revb_core_sd_diag1.log`、`revb_core_sd_diag2.log`、`revb_core_sd_stab1.log`、
  `revb_core_adc_project.log`、`revb_core_build_*.log`、`revb_core_flash_*.log`。
* 复现命令（均在 bench 锁内）：
```bash
# 编译（锁外）
cd /home/z/temp/embedded/tc397/tc397_selftest && ./build.sh build
cd /home/z/temp/embedded/tc397/tc397_adc     && ./build.sh build

# 烧录 selftest + 整段回归（持锁）
flock /tmp/tc397_bench.lock bash -lc '
  cd /home/z/temp/embedded/tc397/tc397_selftest && ./build.sh download &&
  python3 /home/z/temp/embedded/tc397/tools/revb_core_test.py --boot-reset \
    --boot-timeout 25 --log /home/z/temp/embedded/tc397/temp/revb_core_regression.log'
```

### 15.5 改动文件汇总（本轮 rev B）

| 文件 | 改动 |
| --- | --- |
| `tc397_selftest/App/board.h` | **新增**：ChipID→board rev 识别（`0xAF239793`/`0x8F239793`，屏蔽 UCODE，unknown 兜底） |
| `tc397_selftest/App/adc.h` / `App/adc.c` | AN23 `Adc_HwVer_ToVuc` `*11`→`*6`，注释更新 |
| `tc397_selftest/Shell/shell_adc.c` | 注释与图例 `vuc~=pin*6 (rev B 10K+2K)` |
| `tc397_selftest/App/selftest.h` / `App/selftest.c` | CORE/表头/stat 打印 board rev；ADC 增加 AN23 HW_VERSION 一致性检查；`s_det` 112→160；新增 `Selftest_RunOne()`；SD 缓冲注释更新（缓冲仍 32KB） |
| `tc397_selftest/Shell/shell_port.c` | `version`/`mcu`/`uid` 打印 board rev；`selftest <key>` 改走 `Selftest_RunOne()` |
| `tc397_selftest/Cpu0_Main.c` | 启动 ChipID 行增加 board rev/料号；文件头 SD 注释更新 |
| `tc397_adc/App/adc.h` / `App/adc.c` / `Shell/shell_adc.c` | 与 selftest 相同的 `*6` 与注释/图例改动 |
| `tc397_adc/README.md` | §1.3 AN23 说明 + 新增 §11 rev B 适配 |
| `tc397_selftest/README.md` | 顶部 rev B 注明、§4.1 判定补充、§5.1 更正注、新增本节 §15 |
| `tc397/tools/revb_core_test.py` | **新增**：整段回归串口脚本（持锁运行，自动复位抓启动日志，保存 `temp/revb_core_*.log`） |

### 15.6 已知问题 / 未决项 / 风险

* **SD 间歇性写失败（2026-12-17 已定位并修复，见 §17）**：1/9 次 `sd bench 4` 在 3800/4096KB 报 `DISK_ERR`，重试恢复；
  未复现固定条件，不排除卡内部 GC/写超时或 64GB 卡本身问题；建议后续换卡对比/长稳测试。
* **SD 写性能**：64GB 卡 32KB 缓冲持续写 7.0~8.6 MB/s、单 32KB 4.4~5.0 MB/s，低于旧 32GB
  卡；读 16.2 MB/s；属卡特性，固件无进一步优化项（ADMA 分块/缓冲/时钟均已验证）。
* **ADC 兼容性（2026-12-16 已修复）**：`Adc_HwVer_ToVuc()` 及 `adc` 图例已改为按 ChipID
  自动选择 ×11（rev A `0xAF239793`）/ ×6（rev B `0x8F239793`），`tc397_adc` 工程同步；
  同一份固件可在两版板上直接使用，rev A 物理复测需接旧板确认（代码路径与 selftest 自动判定一致）。
* **阶段未验证**：TASKING/ADS 构建未在本轮跑（环境只有 Linux GCC 13.4.1）；改动为
  工具链无关的 C 代码。`selftest` 的单 32KB 写速度波动大（1.8~5.2 MB/s），若用于产线
  判定不应设硬性 write KB/s 阈值（当前只判 verify OK）。
* 其它外设的 rev B 适配（HSS/LIN/FlexRay/Ethernet）由各自任务负责，不在本节范围。

---

## 16. 2026-12-16 第二轮：Release 预编译固件、SD 重复初始化修复、第二块 rev B 板实测

### 16.1 双向兼容与源码改动

* **ADC 统一自动识别**：`tc397_selftest` 与 `tc397_adc` 均新增/同步 `App/board.h`，`Adc_HwVer_ToVuc()` 按 ChipID 自动 ×11/×6，`adc` 图例动态显示；rev A / rev B 共用同一份固件。
* **SD 初始化幂等（修复重复运行 `selftest all` 失败）**：
  - 现象：同一上电周期先跑 `selftest sd` 再跑 `selftest all`（或 `selftest all` 连续跑两次）时，第二次报 `disk_initialize=0x05 STA_NOINIT` 或 `f_mount=3 (no FAT volume / card wedged)`；单次 `selftest sd` 正常。
  - 根因：`disk_initialize_sdmmc()` 非幂等——FatFs `find_volume()`/`f_mount(force=1)` 会对已初始化的 SDMMC0 再次调用 `disk_initialize()`，`IfxSdmmc_Sd_initModule()` 重入失败并清掉 `g_Sdmmc_Inited`；`t_sd`/`sd init` 也无条件调用 `disk_initialize()`。
  - 修复：`Libraries/FatFS/mmc_sdmmc.c` 的 `disk_initialize_sdmmc()` 在 `g_Sdmmc_Inited` 时先用 `disk_status_sdmmc()` 检查，卡仍应答则直接返回状态；若 CMD13 失败则用 `Sdmmc_ReInitCard()` 重新识别而不重初始化主机控制器；`App/selftest.c::t_sd()` 先 `disk_status(0)`，仅未初始化时调用 `disk_initialize()`；`Shell/shell_sd.c::sd_cmd_init()` 同样复用已初始化卡并打印 `already initialised (reuse, disk_initialize skipped)`。
  - 验证：同一上电周期 `selftest sd` → `selftest sd` → `selftest all` → `selftest all` → `sd init` 全 PASS（`temp/revb2_release_selftest_fixed3.log`）；第二块 rev B 板 2 次 `selftest all` 均 9 PASS / 0 FAIL / 1 SKIP。
* **`tc397_flexray` 默认通道按板版本**：rev A 默认 A-only、rev B 默认 A+B（`Cpu0_Main.c` 按 ChipID），`fr mode` 可覆盖；`tc397_hss` 按 rev B 引脚（rev A 需飞线/不支持 HSS1）。
* **主机 T1S 测试脚本**：`tools/revb_eth_test.py` 在配置 `enx001ec0d1c337` 前执行 `nmcli device set ... managed no`，避免 Ubuntu NetworkManager 启动 DHCP 超时后清掉静态 `192.168.1.1`（表现像 T1S 链路掉线）。

### 16.2 Release 预编译固件与第二块 rev B 板实测

* 构建：`cd tc397_selftest && ./build.sh build --build-type Release --build-dir build/gcc-rel`（clean 构建）：`text 386416 / data 290376 / bss 244844`；产物 `build/gcc-rel/tc397_selftest.hex` 已复制到 **`tc397/hex/tc397_selftest.hex`**（1,861,744 字节（LF 换行），SHA256 `384bd5b84a58b04505a57529b8b88be724af69ab320dee90a8c02f0b6d2065a6`），同一 hex 支持 Rev A/Rev B，随仓库推送到 GitHub。
* 新板（另一块 rev B，ChipID `0x8F239793`，旧固件为 2026-09-23 Debug/旧 hex）烧录上述 Release：
  - `selftest all`：**9 PASS / 0 FAIL / 1 SKIP**（连续多次，SD 修复后 PASS）；`adc 23` 显示 `pin=0.549~0.552V vuc~3.296~3.311V`（×6）。
  - `bench`：UART 33678 µs（+1.0% vs 理论）、CAN 6902 frame/s、FlexRay 200 frame/s；SD 32KB 写 4.4~5.0 MB/s / 读 16.2~18.3 MB/s；`sd` 容量 60906 MiB、cluster 32KB。
  - 1000BASE-T1（`selftest` Release）：iperf2 `-w16K`/默认/`-w64K` 均 **424 Mbps**；60 s 稳定 **424 Mbps**（并发 ping 60/60 0% loss，host/板端错误 0）。
  - 10BASE-T1S（`selftest` Release，PLCA：适配器 id=0 coordinator / 板 id=1 follower）：`-w32K -M1024` **8.68 Mbps**、`-w64K`/默认 **9.05 Mbps**；60 s 稳定 **8.68 Mbps**，并发 ping 60/60 0% loss；`SPI timeouts=2 recovered=2`（两次超时已自动恢复，无丢包/断链）。
  - 日志：`temp/revb2_release_selftest_fixed3.log`、`revb2_release_final_build.log`、`revb_eth_20261216_171235_revb2_release.log`（1000T1）、`revb_eth_20261216_172131_revb2_t1s.log`（T1S）。

### 16.3 注意/未决

* 第二块 rev B 板首次 T1S 失败是主机 NetworkManager 导致（DHCP 超时清 IP），不是板子/固件；脚本已处理。
* 新板 T1S 偶发 `SPI timeouts=2` 自动恢复，第一块板为 0；建议后续长稳观察。
* 1000T1 Release selftest 424 Mbps 高于 Debug 343 Mbps，但低于 `tc397_lwip_iperf` Release 的 574~575 Mbps（不同 lwIP 配置/单流实现），均非 PHY 线速上限。
* rev A 原版板本次未接，硬件兼容性依据代码路径（ChipID 自动 ×11/×6、FlexRay A-only 默认）和 2026-09-15~22 旧板实测；如接原版板请复测 `selftest all` 与 `adc`。
* **2026-12-17 更新**：SD 间歇写失败（iLLD 固定轮询超时过短）、失败后卡死（恢复路径缺陷）与容量偶发 49152 MiB 已定位并修复，Release hex 已更新；详见 §17。

---

## 17. 2026-12-17 第三轮：TF 卡间歇写失败 / 卡死 / 容量 49152 MiB 的根因修复（Release hex 更新）

### 17.1 现象（2026-12-17 上午，第二块 rev B 板 + 64GB FAT32 卡）

* `selftest all`：`sd : init=0x00 mount=OK capacity=60906 MiB (LBA probe)`，随后 `32 KB write 0 KB/s read 0 KB/s verify=FAIL` → `SD CARD FAIL`。
* 紧接着 `sd init` 返回 `disk_initialize(0) -> 0x01 (NOT READY - no card?)`；`sd info` 显示 `memInit=0 f2=0 f8=0`、`CLKCTL=0x0004`。
* 重启后 `sd init` 成功（60906 MiB / FAT32），但 `sd bench` 首次 `f_open(0:/BENCH.BIN,W)` 即 `DISK_ERR`；`sd ls` 可见 0 字节 `BENCH.BIN`/`STEST.TMP`；`sd rm` 也 `DISK_ERR`；`sd reinit -> 4`；`sd free -> f_getfree NOT_READY(3)`。
* 另有容量异常：`sd info` 偶发读到 **49152 MiB**（100663296 扇区），同一上电周期后又读回 60906 MiB。
* 本地复现（`sd dbg on`）：`sd bench 4` 在 88 KB / 2408 KB / 3992 KB 等不同位置 `write FAILED ... DISK_ERR`；失败后 `sd init` / `sd recover` / `sd reinit` / `selftest` 全部无法自愈，只有 MCU 复位（DAP/掉电）能恢复；`sd raw r 124735488 1`、`sd exp r 124735488` 也会把卡留在不可用状态。

### 17.2 根因（均已实测确认）

1. **写数据阶段超时阈值过短（写失败主因）**：iLLD `IfxSdmmc_Sd_multiBlockAdma2Transfer()` 用固定 `IFXSDMMC_TIMEOUT_1E5` 次轮询等 `XFER_COMPLETE`，只检查 ADMA error 位；Release(-O3) 下有效超时只有约 2~5 ms（Debug 约 15 ms）。64GB 卡持续写 3.3~5 MB/s，内部 GC 时 8 KB/32 KB 写会停顿超过该阈值 → 误报 `dataError(13)`；此时 `ADMA_ERR_STAT[2:0]=0`、`EISTR=0`（无 CRC/线路错误）。把单命令降到 4 块（2 KB，`sd lim 4`）仍复现，排除大块/信号完整性/接触问题；所有抓到的失败 EISTR 均无 `DATA_CRC`/`CMD_CRC`/`END_BIT`。
2. **失败后的恢复路径三重缺陷**：
   - a) `sdmmc_recover_datapath()` 先调 `IfxSdmmc_sendCommand(CMD12)`。该函数写 CMD 前会等 `PSTATE.CMD_INHIBIT / CMD_INHIBIT_DAT` 清零；数据阶段超时后 host 仍保持 `CMD_INHIBIT_DAT=1 / RD_XFER_ACTIVE=1`（PSTATE=0x03F70206），于是忙等 1e6 次直接返回 timeout(6)，**CMD 寄存器根本没写**，CMD12 实际未发出（`REC-c12:00000006 03F70206`）。
   - b) 随后 `IfxSdmmc_Sd_initModule()` 写 `SW_RST_ALL=1` 后不等自清就写 `CLK_CTRL/HOST_CTRL2/HOST_CTRL1`；异常后复位变慢，配置写入被吞（实测 `CLKCTL=0x0004`、`HOST1=0x00`、`HOST2=0x0000`，只剩晚写的 `SD_CLK_EN=1`）→ 没有 SD 时钟 → CMD0 等不到完成标志 → init 返回 4。且 `g_Sdmmc_Inited` 仍为 TRUE，后续 `disk_initialize()` 的幂等分支只调 `Sdmmc_ReInitCard()`（仅重识别卡、不重配 host），所以 `sd init`/`sd recover`/`selftest` 都无法自愈，只能 MCU 复位。
   - c) 即使 host 配置正确，`SW_RST_ALL` 后从 50 MHz 切回 400 kHz 立刻发 CMD0/CMD8，卡在时钟切换后需要数 ms 稳定时间；否则 CMD8 无响应（`EISTR.CMD_TOUT`、RESP01=0），而本 IP 在命令超时时也会置 commandComplete，iLLD 读回过期 RESP01 判成 `badResponse(7)`。实测在 `IfxSdmmc_Sd_initCard()` 前先给 400 kHz 时钟 5 ms 后恢复成功。
3. **越界读让卡停在 SEND_DATA(state=5)**：本卡对越界 CMD17/CMD18 **不报** OUT_OF_RANGE（R1=0x00000900 正常），而是接受命令进入数据态却永远不发数据 → 数据超时。卡在 state=5 时只应答 CMD13，CMD0/CMD8 不会被正确识别；`disk_status_sdmmc()` 原先只看 CMD13 是否成功（state=5 时 R1 无错误位），误报 ready，FatFs 继续挂载/读写失败。
4. **容量 49152 MiB 假值**：`Sdmmc_ProbeCapacitySectors()` 二分搜索第一个中点是 `0x06000000`（49152 MiB）。旧 `sdmmc_lba_ok()` 在读失败且 **recovery 失败** 时直接返回 FALSE（不再重试同一 LBA），于是可读的 96M 被误判为卡尾，二分收敛到 hi=0x06000000（总探测次数恰好仍为 34，与正常一致）。根因同样是 (2) 的恢复失败；不是 48 GiB 卡或固定坏块，DAP 复位后同一卡稳定读到 124735488 扇区。
5. **CMD9/R2 会破坏下一条数据命令**：本 IP 不锁存 R2，但 `Sdmmc_GetCapacitySectors()`/`disk_ioctl(GET_SECTOR_COUNT)` 原先仍先试 CMD9；实测 CMD9 之后第一条 CMD18 被卡以 `R1=0x00400900`（ILLEGAL_COMMAND）拒绝并让 host 进入数据态 → 级联超时。既然 R2 不可用，运行时不再发 CMD9（`sd csd` 仅保留为手动诊断）。

### 17.3 修复内容（`tc397_selftest`）

| 文件 | 改动 |
| --- | --- |
| `Libraries/FatFS/mmc_sdmmc.c` | 自实现 ADMA2 传输 `sdmmc_adma2_transfer_once()`：寄存器编程同 iLLD，但用 STM0 时间基准 **1000 ms** 超时，轮询同时检查 `EISTR[12:0]` 全部错误位与 `ADMA_ERR_STAT[2:0]`，完成时清全部 NISTR；保留失败快照给 `sd regs`。 |
| 同上 | 新增 `sdmmc_abort_cmd12()`：直接写 CMD 寄存器发 `CMD12, CMD_TYPE=abort(3), R1b`（绕过 iLLD 的忙等），等命令完成与 DAT0 释放。 |
| 同上 | 重写 `sdmmc_recover_datapath()`：abort CMD12 → `SW_RST_DAT/CMD` 等自清 → 清 sticky → `sdmmc_init_module_once()`；最多 3 轮，失败轮先延时再 abort。 |
| 同上 | 重写 `sdmmc_init_module_once()`：按 iLLD 顺序调用 `IfxSdmmc_enableModule` / `SW_RST_ALL`（等自清+1 ms）/ `IfxSdmmc_Sd_initHostController` / DMA_SEL / 中断 / pins / `IfxSdmmc_Sd_initCard`；initCard 前开 PWR/SD_CLK 并等 **5 ms** 400 kHz 时钟稳定；成功后校验 `CLK_CTRL`/`HOST_VER4`/`DMA_SEL`。 |
| 同上 | `disk_status_sdmmc()`：CMD13 同时取卡状态，必须 `CURRENT_STATE==4 (TRAN)` 才算 ready；`disk_initialize_sdmmc()` 在已初始化但状态异常时走完整 `sdmmc_recover_datapath()`，恢复失败清 `g_Sdmmc_Inited` 回退全量 init。 |
| 同上 | 容量：新增 `sdmmc_cap_from_table()`（GPT `BackupLBA+1` → 否则 MBR 分区 end → 否则 LBA0 FAT BPB `TotSec` → 否则读探测），常规 `sd init`/`selftest` 不再做越界读；读探测保留并加固：探测期间临时 `TOUT_CNT=4` 让越界读快速失败、结束恢复；`sdmmc_lba_ok()` 每次失败先恢复再重试，连续 2 轮「读失败+恢复成功」才判卡尾，恢复失败不污染 hi。删除驱动内 CMD9/CSD 解析死代码。 |
| 同上 | 新增 `Sdmmc_Recover()`（供 shell `sd recover` 调用）。 |
| `Libraries/FatFS/mmc_sdmmc.h` | 声明 `Sdmmc_Recover()`；注释更新。 |
| `Shell/shell_sd.c` | `sd recover` 改为调用 `Sdmmc_Recover()`（abort+host reset+重识别）；`sd info`/`sd cap` 显示容量来源 `GPT/MBR/BPB` 或 `read probe`（`sd cap probe` 强制读探测）。 |
| `tools/revb_sd_test.py`（新增） | 自动复位 + 多轮 TF 卡回归：`selftest all`、`sd bench 4/8`、`sd cap probe`、越界读恢复、256 KB 读写校验、可选写入压力与空闲后写入。 |

### 17.4 验证结果（2026-12-17，第二块 rev B 板，LF Release hex `619a6363...`）

自动回归命令（持 `/tmp/tc397_bench.lock`）：
```bash
flock /tmp/tc397_bench.lock python3 tools/revb_sd_test.py --cycles 2 --stress-mb 32 --idle-sec 150 --log temp/cur_final_sdtest.log
```

* **2 个上电周期**（每轮先 DAP 复位）：每轮 15 项检查全部 PASS（两轮 + 压力 + 空闲共 **34/34**）：
  - `sd init`：`disk_initialize=0x00`、`f_mount=OK`、`Capacity: 124735488 sectors = 60906 MiB`（来源 `GPT/MBR/BPB`，0 次 LBA 探测）、FAT32；
  - `selftest all`：**9 PASS / 0 FAIL / 1 SKIP -> OVERALL PASS**，SD 32 KB 写 4.5~4.8 MB/s / 读 18.2 MB/s verify OK；
  - `sd bench 4` / `sd bench 8`：写 3.3 MB/s、读 12.7 MB/s，VERIFY-OK；
  - `sd cap probe`（强制读探测）：`124735488 sectors`，34 次 CMD17，`first rejected LBA 0x076F5000`，耗时约 0.8 s；
  - 越界读 `sd raw r 124735488 1`：预期 `disk_read -> 1`；3 次恢复全部成功（`REC-abort -> REC-reinit -> INIT-card=0 -> PRIME=0`），随后 `sd st` state=4 (TRAN)、`sd init` OK、`selftest sd` PASS；
  - `sd write/read/rm 0:/SDTEST.BIN 256`：写 2.9 MB/s、读 12.2 MB/s VERIFY-OK；`sd regs` NISTR/EISTR=0。
* **写入压力 32 MB**（4 × `sd bench 8`）：全部 OK + VERIFY-OK（写 3.3~3.4 MB/s，读 12.7 MB/s）。
* **空闲 150 s 后**：`sd init` / `selftest sd` / `sd bench 4` 全部 PASS（旧固件曾空闲约 3.8 分钟后首笔 88 KB 写失败）。
* 另外手工验证：`sd recover` 在 `sd exp r 124735488` 后返回 0 并恢复 TRAN（`temp/cur_t9_c.log`）；`sd cap` 缓存值/来源显示正常；`sd init`+`sd cap`+`sd bench 4`+`selftest all` 整段约 2.6 s（`temp/cur_t12.out`）。
* 证据日志（`tc397/temp/`，不进 git）：`cur_final_sdtest.log`、`cur_final_build.log`、`cur_final_hex_flash.log`、`cur_t9_a/b/c.log`、`cur_t12_a/b/c.log`。

### 17.5 Release 预编译固件（已更新）

* clean 构建：`cd tc397_selftest && export PATH=/opt/tricore-gcc/bin:$PATH && ./build.sh clean --build-dir build/gcc-rel && ./build.sh build --build-type Release --build-dir build/gcc-rel`；`text 388524 / data 290376 / bss 244848`。
* `tc397/hex/tc397_selftest.hex` 已更新并规范化为 LF：**1,867,544 字节 / 42,470 行**，SHA256 `619a636390de885fc086a1aaa61a5b452ee3dbbfb66cba03aa2a43719acda91d`；已实际烧录到板子（AURIXFlasher Loading/Erase/Program/Verify 全 Pass）并完成上述回归。

### 17.6 注意 / 未决

* 以上根因针对本块 rev B 板 + 64GB 卡；驱动修改（超时、恢复、容量来源）是通用逻辑，理论上兼容 Rev A 32GB 卡，但本轮未接原版 Rev A 板复测。
* `tc397_sdmmc` 独立工程已同步同一份 `mmc_sdmmc.c/.h` 与 `shell_sd.c`（`sd recover`/`sd cap` 来源显示），GCC Debug 构建并上板冒烟通过：`sd init` 60906 MiB（GPT/MBR/BPB）、`sd cap probe` 124735488（34 次）、`sd bench 4` VERIFY-OK、越界读后 `sd st` 回 TRAN、`sd recover` 返回 0、再跑 `sd bench 4` 通过；测完已恢复 `tc397_selftest` Release hex（日志 `temp/cur_sdmmc_test.log`）。
* 卡侧因素（该 64GB 卡写 3.3~5 MB/s 且 GC 停顿较长）是触发条件；若换用更慢/更差的卡，1000 ms 软件超时与恢复逻辑可兜底，但极端情况下仍可能超时失败（会走恢复并重试，不再卡死）。
* `sd raw`/`sd exp` 的越界读仍会先失败再恢复（预期行为），仅用于诊断；`sd csd` 仍可能让随后的数据命令失败（本 IP 不锁存 R2），不要在日常读写前使用。
* 未做整卡写满/长时间（小时级）稳定性测试（按约束单次测试 <10 分钟）；已做 32 MB 连续写 + 2 次复位 + 150 s 空闲后写入。
* 若卡无 GPT/MBR/BPB（空白卡），`Sdmmc_GetCapacitySectors()` 回退到读探测（`sd cap probe` 同）；`sd mkfs` 会用该值。
