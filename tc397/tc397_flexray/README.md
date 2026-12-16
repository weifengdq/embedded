# tc397_flexray — TC397 双 ERAY (FR0A + FR1A) FlexRay 自收发测试工程

本工程以 `tc397_uart_lettershell`（ASCLIN0 921600 + Letter-Shell + P13.0 LED）为蓝本，
新增 **ERAY0/ERAY1 双控制器 FlexRay 自测试**：两路 A 通道（FR0A/FR1A）在板上连到同一
FlexRay 总线（经 2 片 NCV7383 收发器），互相冷启动、同步并交换静态段帧，
全部经 `flexray`/`fr`/`eray` Shell 命令驱动与验证，无需外部 FlexRay 设备。

* 基线：`tc397_uart_lettershell`（UART/时钟/LED/Shell 保留，见其 README）
* 工具链：tricore-gcc 13.4.1（`/opt/tricore-gcc`）+ CMake/Ninja + TAS/DAS 8.3.0 +
  `aurix_flasher`（复用 `/home/z/lz/tc387/ref/aurix_flasher_linux-master/linux/aurix_flasher`）
* 串口：`/dev/ttyACM0`（1a86:55d3），921600-8N1；DAP MiniWiggler `058b:0043` 仅用于下载
* 实测状态：**`fr test 10` 双向 20/20 OK，PASS**（§7）；板上为 Debug 版。rev B 四片 NCV7383
  全贴片后的 A+B 双通道支持与实测见 **§14**（2026-12-16，219/219 检查 PASS）
* **原版 Rev A / 新版 Rev B 自动适配**：`Cpu0_Main.c` 按 SCU_CHIPID 设置默认通道模式——
  rev A（`0xAF239793`）默认 **A-only**（仅 2 片 A 通道收发器），rev B（`0x8F239793`）默认 **A+B**
  （4 片全贴）。`fr mode ab|a|b` / `fr test n a|b|ab` 仍可手动覆盖。

---

## 1 原理说明

### 1.1 FlexRay / ERAY（TC397 协议控制器）

* FlexRay 是车用确定性总线（本工程 10 Mbit/s，E-Ray IP V3.2.11，遵循 FlexRay Protocol v2.1）：
  通信按固定**周期（cycle，本工程约 5 ms）**进行，每周期分静态段（时分复用 slot）、
  动态段、符号窗、网络空闲（NIT）四部分；节点在自己拥有的静态 slot 发送，其余时间接收。
* TC397 的 FlexRay 协议控制器叫 **ERAY**，一片 TC397 有 **2 个（ERAY0/ERAY1）**，
  各带 A/B 双通道物理接口 + 8 KB Message RAM（最多 128 个 Message Buffer）。
* **POC（Protocol Operation Control）** 状态机：`DEFAULT_CONFIG → CONFIG（配 GTU/MessageRAM/引脚）
  → READY → WAKEUP → COLDSTART → RUN → NORMAL_ACTIVE`。启动一个集群至少需要
  **2 个 coldstart 节点**（互相收 startup/sync 帧对时），本工程 FR0/FR1 互为 coldstart。
* 关键寄存器（`fr regs` 可看）：`SUCC1`（命令/通道/启停配置）、`CCSV`（POC 状态）、
  `CCEV`（时钟校正错误计数）、`EIR/SIR`（错误/状态中断）、`TEST1`（引脚活动/编码错误计数）、
  `MHDS`（收发 buffer 指示）、`NDAT1`（新数据标志）、`TXRQ1`（发送请求标志）。
* 手册：TC3xx User Manual Part-2 第 41 章（已抽取 `temp/eray_ch41.txt`，148 页，不进 git）。

### 1.2 NCV7383DB0R2G（FlexRay 收发器，onsemi）

* 单通道 FlexRay 收发器，符合 Electrical Physical Layer Rev 3.0.1，最高 10 Mbit/s，
  差分 BP/BM，发送差分幅度约 0.6–2 V（40–55 Ω 负载），总线 ESD >10 kV。
* 引脚：`VIO`（数字电平适配 2.3–5.25 V）、`TxD/TxEN/RxD`（接 ERAY）、`BGE`（bus guardian 使能，
  低电平封发送）、`STBN`（High=Normal，Low=Standby 低功耗+唤醒检测）、
  `ERRN`（错误指示）、`CSN/SCK/SDO`（SPI 读状态寄存器，可不用）。
* **TrackMode vs LatchedMode**：出厂默认 Latched（经 SPI 读状态清错）；
  把 `CSN` 接地 + `SCK` 拉高保持 `dERRNModeChange` 即进 TrackMode，
  错误直接反映在 `ERRN` 引脚，无需 SPI。本板即此接法（§2）。
* 保护：TxEN 超时（>约 1.5 ms 持续使能则封发送）、过温关断（约 165 ℃）、
  VCC/VIO 欠压进 Standby、BP/BM 短路限流（约 60 mA）。
* 外围：VCC/VIO 各 100 nF 去耦；总线端 `RBUS1+RBUS2` 匹配线缆阻抗（本板两端各约 47.5 Ω，
  终端电阻已启用）；共模扼流 + 4.7 nF 共模电容（参考手册 Figure 2）。
* 手册已抽取 `temp/ncv7383.txt`（1302 行，不进 git）；
  在线：https://www.onsemi.com/products/interfaces/wired-transceivers-modems/ncv7383

### 1.3 本板接线（§2 表）

| 信号 | TC397 引脚 | ERAY 符号 | 说明 |
| --- | --- | --- | --- |
| FR0A_TXD | P02.0 | `IfxEray0_TXDA_P02_0_OUT`（alt6） | ERAY0 A 通道发送 |
| FR0A_TXEN | P02.4 | `IfxEray0_TXENA_P02_4_OUT`（alt6） | 发送使能（低=使能） |
| FR0A_RXD | P02.1 | `IfxEray0_RXDA2_P02_1_IN`（RxSel_c） | ERAY0 A 通道接收 |
| FR1A_TXD | P14.10 | `IfxEray1_TXDA_P14_10_OUT`（alt7） | ERAY1 A 通道发送 |
| FR1A_TXEN | P14.9 | `IfxEray1_TXENA_P14_9_OUT`（alt7） | 发送使能（低=使能） |
| FR1A_RXD | P14.8 | `IfxEray1_RXDA0_P14_8_IN`（RxSel_a） | ERAY1 A 通道接收 |
| 调试串口 | P14.0/P14.1 | ASCLIN0，921600 | 与 FlexRay 引脚无冲突（不同 pin） |
| LED | P13.0 | 低=亮，1 Hz 心跳 | 同 uart 基线 |

* 原版 Rev A：两路 A 通道（FR0A/FR1A）在板上连在一起自收发；B 通道的 2 片 NCV7383 未贴片，
  默认只配 A（`SUCC1.CCHA=1/CCHB=0`，RX header 只有 `channelAFiltered`）。
  新版 Rev B：4 片全贴，A-A / B-B 相连，默认 A+B（`CCHA=1/CCHB=1`），见 §14。
* 收发器 strapping（免 SPI）：`BGE/STBN/SCK`=3.3 V（Normal + 发送使能），
  `CSN`=GND（TrackMode），`SDO/ERRN` 悬空。

### 1.4 集群配置（双节点 identical）

* 10 Mbit/s，静态段 **91 slot × 24 MT**，静态 payload **8 word = 16 B**，
  动态段 289 × 5 MT，周期 3636 MT（约 5 ms），cycle filter = 1（奇周期）。
  数值沿用 `ref/uarteray` 在 TC387 验证过的 PowerTrain/BSC profile
 （`Libraries/FlexRay/flexray_dual.c:frd_fill_cluster`）。
* FR0（ERAY0）key slot **11**，FR1（ERAY1）key slot **12**（各 static TX buf0，
  continuous，startup+sync 帧，错开 slot 防碰撞；两节点都 coldstart+sync，
  谁先 wakeup 谁先 cold-start，另一方 integrate，约 2–4 s 进双 NORMAL_ACTIVE）。
* Message RAM（每节点 3 buffer，无 FIFO）：buf0=TX key slot，
  buf1/buf2=RX slot 11/12（channel A，cycle 1）。
* POC 命令一律经 **LCK 解锁的全字 SUCC1 写**（`0xCE/0x31`，见 §8.2），
  每步带 STM 超时，`fr init`/`fr test` 直接报 rc（§5）。

---

## 2 目录结构

```
tc397_flexray/
├── Libraries/FlexRay/flexray_dual.{h,c}  # 双 ERAY 驱动（frd_ 前缀；prepare/startup/send/poll/status/view）
├── Shell/shell_flexray.c                 # flexray|fr|eray 命令（init/status/send/recv/test/regs/pins/txact/txview）
├── Shell/shell_port.c                    # Shell_Get 直接句柄（见 §8.1）+ 原有 mcu/temp/led 等命令
├── Cpu0_Main.c                           # 基线 + frd_poll() 后台轮询 + 直接打印 banner（见 §8.1）
├── build/gcc/tc397_flexray.{elf,hex,map} # 本地构建产物（不进 git）= 板上 Debug 版
└── 其余同 tc397_uart_lettershell（UART/STM/DTS/Lcf/CMake/build.sh/serial_monitor.py）
```

`ref/uarteray`（3150 行）/`ref/mcutc3` 仅借了集群时序数值、LCK 全字写、
POC 状态值表等经验；本工程驱动为重写（`frd_`），无 UART 二进制桥接协议，
命令全部是可读 Shell 文本。

---

## 3 构建与下载（Ubuntu）

```bash
export PATH=/opt/tricore-gcc/bin:$PATH
cd tc397_flexray
./build.sh build                        # Debug（text ~86K，hex ~300K）
./build.sh download                     # 需 TAS: systemctl status tas-server
./build.sh reset                        # 经 flasher -read 复位并恢复运行
```

* 下载后串口约 15 s 二进制乱码风暴（CH340/USB 毛刺，tlf 工程同源记录），自清除后再测；
  首条命令若被风暴吞掉属正常，重发即可。
* `ModemManager` 会抢 `/dev/ttyACM0`（AT 探测吞字节、报 device disconnected），
  已 `sudo systemctl disable ModemManager`（§8.5）。
* 不要用 `aurix_flasher -read <DSRAM/SCU 地址>` 查运行状态——热挂接读会复位/挂起 CPU
  （§8.5）；以串口为准。

---

## 4 串口与 Shell

```bash
python3 -m serial.tools.miniterm /dev/ttyACM0 921600 --raw
python3 /tmp/cap.py "fr init" "fr test 3"   # 复位+抓启动窗口+依次执行（日志 temp/bootcap.log）
```

| 命令 | 说明 |
| --- | --- |
| `fr`（= `flexray` = `eray`） | 无参数=用法 |
| `fr init` | 双节点阻塞 bring-up（HALT→CONFIG→READY→WAKEUP→COLDSTART→RUN→NORMAL），打印每节点 rc/POC/寄存器 |
| `fr status` | 双节点 POC/CCSV/SUCC1/EIR/SIR + 收发计数 + MBS 快照 |
| `fr send <0\|1> [hex]` | 发一静态帧（默认 seq 递增 pattern；`fr send 0 001122...` 自定义 16 B） |
| `fr recv <0\|1>` | 看某节点最后收到的有效帧（slot/cycle/len/hex） |
| `fr test [n]` | 自动双向回环（默认 5）：FR0→FR1 slot11 原样 + FR1→FR0 slot12 按位取反，逐轮比对 |
| `fr regs` | 原始寄存器（SUCC1/CCSV/CCEV/EIR/SIR/TEST1/MHDS/ACS/FSR/NDAT1/TXRQ1） |
| `fr pins` | P02/P14 复用（IOCR）+ 电平粘滞采样（TXD/TXEN/RXD 空闲应全高） |
| `fr txact` | 全周期轮询 TEST1 活动位（AOA/RXA/TXA/TXENA）+ CERA/CERB 编码错误计数 |
| `fr txview <0\|1> [buf]` | OB VIEW 看 message RAM（header/CRC/DP/MBS/MHDS/数据，诊断用） |
| `help/mcu/temp/led/...` | 基线命令（`help` 内建命令因 §8.1 原因可能无响应，用 `fr` 系 + `mcu` 即可） |

---

## 5 bring-up 步骤与 rc 表（`fr init` 失败时看这里）

Phase A（逐节点到 RUN）→ Phase B（双节点联合等 NORMAL，12 s）。
`FrBootInfo.rc`（`fr init` 打印 `rc=-N@STEP`）：

| rc | STEP | 含义 |
| --- | --- | --- |
| 0 | OK | 到达 RUN（Phase A）/双 NORMAL（Phase B 成功） |
| -1 | HALT | FREEZE 后 300 ms 未进 HALT（含 PBSY 卡死） |
| -2 | DEFAULT_CONFIG | CONFIG 命令后 300 ms 未进 DEFAULT_CONFIG |
| -3 | CONFIG | 同上未进 CONFIG |
| -10 | APPLY | message RAM setSlot（IBBS 卡死，100 ms 超时） |
| -4 | READY | READY 后 300 ms 未进 READY |
| -5 | WAKEUP | WAKEUP 命令被拒（SUCC1.CMD 回读≠3，见 §8.2） |
| -6 | WAKEUP_WAIT | 1500 ms 未见 LISTEN/SEND/DETECT（集齐 `{1,16,17,18,19}`） |
| -7 | COLDSTART | ALLOW_COLDSTART 被拒 |
| -8 | RUN | 500 ms 内 RUN 未被接受 |
| -9 | NORMAL | 12 s 联合等待未双 NORMAL（看双方 POC/CCSV/EIR 定位） |

正常 `fr init`（§7 日志）：双 `rc=0@OK poc=2(NORMAL_ACTIVE)`，
`SUCC1=0x04004304`（bring-up 末）→ `0x04004305`（ALLSLOTS 后，CMD=5），
`EIR=0x00000016`（启动期瞬态，见下）随后清零。

---

## 6 测试方法

1. 烧录 → 等风暴自清除（约 15–20 s）→ `fr init`（双 NORMAL_ACTIVE）。
2. `fr pins`（复用正确：P02.0=0xB0/alt6，P14.9/10=0xB8/alt7，RXD 输入；电平全高）。
3. `fr test n`：每轮 A 向（FR0 slot11 发 `r*16+i` 递增 16 B）+ B 向
   （FR1 slot12 发按位取反），200 ms 窗口轮询比对整帧；计数器汇总。
4. `fr regs` 复核（EIR 应回 0，CERA/CERB 恒 0，NDAT/TXRQ 语义见 §8）。
5. 日志存 `temp/fr_*.log`（不进 git）。

---

## 7 测试结果（2026-09-16 bench）

* `fr init`：FR0/FR1 均 `NORMAL_ACTIVE`（CCSV POCS=2），可重复；
  启动期 `EIR=0x00000016` = CNA（bit1，命令曾被拒）+ SFBM（bit2，sync 帧不足，
  对端未起）+ CCF（bit4，时钟校正失败，集成期瞬态），随后 `EIR=0` 不再出现。
* `fr test 3`：**PASS（3 轮，0 fail）**（`temp/fr_test9.log`）。
* `fr test 10`：**PASS（10 轮 20 向，0 fail）**（`temp/fr_test10.log`）：
  `txOk=13 txBusy=0 rxErr=0`，`CERA/CERB` 恒 0（物理层干净），
  数据重复发送（continuous，见 §8.4），字节级比对全对。
* `fr send/recv` 手动路径验证 OK（`temp/fr_send1.log`）。
* `fr pins`：复用与电平符合预期（§4）。
* `fr txact`：AOA=1（总线活动），CERA/CERB 0→0 无增长。

---

## 8 移植与调试笔记（坑位汇总，必读）

### 8.1 letter-shell `shellGetCurrent()` 在本镜像不可用（已绕过）

* 现象：启动死在 `Shell_PrintBanner()` 内第一行 `shellPrint`；`help` 等内建命令无响应；
  而直接 `IfxAsclin_Asc_write` 与（不依赖 GetCurrent 的）命令派发正常。
* 根因未完全定位（疑为新增段与 BSS/命令表共同作用，`shellList` 状态异常；
  同一份 letter-shell 在 uart 基线工作正常）。
* 处理：`Shell/shell_port.c` 新增 `Shell_Get()`（`Shell_Init` 置 `sShellSelf=&gShell`），
  本工程全部自有命令（`fr/*` + `mcu/temp/led/...`）改用它；
  `Cpu0_Main.c` 用直接打印代替 `Shell_PrintBanner()`。
  **后果**：`help` 等 letter-shell 内建命令仍可能无响应——用 `fr status`/`mcu` 代替。

### 8.2 SUCC1 POC 命令：LCK 全字写 + CMD 回读语义

* CONFIG/READY 下 plain 位写 SUCC1.CMD 被静默忽略；必须
  `读 SUCC1 → 改 CMD → LCK=0xCE/0x31 → 全字写回`（参考工程已证实唯一有效路径）。
* `SUCC1.CMD` 是 sticky 的：显示**最后下发的命令**；iLLD `changePocState`
  以“回读 == 下发值”为接受（回读 0 = 被拒）。本驱动 `frd_try` 照此实现，
  且写后先等 `PBSY` 清零再判（否则误判拒绝，血泪史）。
* POC 状态值用 iLLD 枚举（CONFIG=15，WAKEUP_LISTEN=17/SEND=18/DETECT=19，
  STARTUP=32…，NORMAL=2/3），不要按 0–13 顺排臆测。

### 8.3 接收头 NFI 极性（最贵的一个教训）

* `IfxEray_ReceivedHeader.nullFrameIndicator`：**1 = 数据帧，0 = 空帧**
  （iLLD 原文：`0: no data frame received; 1: at least one data frame received`）。
* 而 `MBS.NFIS`（bit27）语义相反：1 = 空帧。两者不要混用。
* 本工程曾因此把双向数据流全部判成空帧，`fr test` 全 FAIL；
  修正后 20/20 OK。请以后人以 iLLD 注释为准，不要望文生义。

### 8.4 发送与空帧行为

* 稳态发送只刷数据 + TXRQ（`LHSH=0`）：CONFIG 外传 header（`LHSH=1`）直接
  `EIR.IIBA` 非法（已验证 `0x216`）。TXRQ 状态可读 `TXRQ1`（bit0=buf0）。
* TX buffer（continuous）在无 TXR 时每周期自动发**空 startup/sync 帧**
  （SFI/SYN 置位，NFI 空，payload 为 RAM 残留—— peer 的 `rejD0` 曾抓到）。
  收到空帧属正常（时钟同步维持），`fr test` 只比对数据帧。
* `MLST`（message lost，被覆盖） benign：轮询慢于周期时必然出现，
  当前内容仍是最新帧，只做统计不做拒绝；真错（SEOA/CEOA/SVOA/TCIA）才拒绝。
  本 bench `rxErr`（真错）恒 0，`CERA/CERB` 恒 0。
* 主循环 `frd_poll()` 常开轮询（无 NDAT 门控，只计内容变化），
  避免 NDAT 清除语义坑。

### 8.5 环境坑

* `ModemManager` 抢串口：已 `sudo systemctl disable ModemManager`。
* `aurix_flasher -read <addr>` 热挂接会复位/挂起 CPU（`g_TickCount` 回落/冻结皆为此所致），
  不要拿它做运行态诊断；`build.sh reset/download` 尾部的 `-read 0x80000000` 是官方复位路径。
* 烧录后 ~15 s 乱码风暴：等自清除；与 bench EMI/CH340 毛刺同源（tlf 工程有相同记录）。
* 串口被占用时（本机另一进程或他人会话）表现为零字节/截断——先 `fuser -v /dev/ttyACM0`
  与独占打开（`exclusive=True`）确认。

---

## 9 Windows 11 + TASKING 构建与实测（2026-09-18）

### 9.1 测试背景

* 目标：Ubuntu GCC 功能已验证，现验证同一套源码在 Windows 11 +
  TASKING TriCore v6.3r1（`C:\z\app\TASKING\TriCore_v6.3r1`）下的命令行构建与功能。
* 约束：增量改动不得影响 Ubuntu GCC（`build.sh` 原样保留；源码改动包在
  `__TASKING__` 分支或工具链无关形式）。
* 环境：AURIX-Studio-1.10.36（AURIXFlasher v3.0.18），COM165（921600），
  DAP MiniWiggler；FlexRay 两个 A 通道对连，终端电阻已接。

### 9.2 构建命令

```powershell
.\build.ps1 -Compiler tasking -Action download     # Tasking Debug 编译并烧录
```

### 9.3 通用兼容改动（GCC 行为不变，详见 `tc397/temp/tasking_porting_log.md`）

与 uart 基线同 6 项（`+gcc` 语言扩展、shell.h/shell.c 的 `__TASKING__` 分支、
`SHELL_DSYNC()` 宏、LSL `shellCommand` 命名组、`static inline`）。

### 9.4 本工程实测日志（Tasking Debug）

编译（302 obj，0 error）：

```
[301/302] Linking C executable tc397_flexray.elf
Done.
```

`fr test 5`（双节点 NORMAL_ACTIVE，5 轮双向）：

```
FR0A(ERAY0) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x04004304 CCSV=0x00360302 EIR=0x00000016
FR1A(ERAY1) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x04004304 CCSV=0x00410302 EIR=0x00000016
FR selftest: both nodes NORMAL, 5 rounds each direction
[0] FR0->FR1 slot11 OK
[0] FR1->FR0 slot12 OK
[1] FR0->FR1 slot11 OK
[1] FR1->FR0 slot12 OK
[2] FR0->FR1 slot11 OK
[2] FR1->FR0 slot12 OK
[3] FR0->FR1 slot11 OK
[3] FR1->FR0 slot12 OK
[4] FR0->FR1 slot11 OK
[4] FR1->FR0 slot12 OK
FR selftest: PASS (5 rounds, 0 fails)
```

### 9.5 测试结果

* 编译/烧录/双节点 5 轮双向全 PASS（10/10，rxErr 恒 0）。

## 10 2026-09-22 家族问题专项修复（串口 / lwIP）

> 背景：`tc397_sdmmc` §1.3 与 `tc397_selftest` §5.2/§5.3 定位出的几个"家族通用"问题
> （GCC 孤儿段、lwIP 定时器关中断、SPI 超时按循环计数、`frd_is_ready()` 空指针、
> `Ifx_Lwip_init*()` 重复 `initUART()`）。本次对 8 个 tc397 工程做了一轮横向排查。

### 10.1 改动

| 文件 | 改动 | 原因 |
| --- | --- | --- |
| `CMakeLists.txt`（GCC 分支） | **去掉 `-fdata-sections`**（保留 `-ffunction-sections`） | 家族通用孤儿段坑：Ubuntu gcc13 把静态变量放裸 `.<sym>` 段 → 启动不初始化 → `shellList[]` 野指针 → 上电串口无输出 |
| `Libraries/FlexRay/flexray_dual.c` | `frd_is_ready()` 增加 `s_nodes[i].prepared` 判断 | 原实现直接 `frd_poc(&s_nodes[i])`，而 `frd_poc()` 会解引用 `n->ctrl.eray`；`frd_prepare()` 之前该指针是 NULL → 数据访问 Trap → **整机静默**。本工程的 `frd_poll()` 本来就有 `prepared` 保护所以没炸，`tc397_selftest` 的 `bench` 踩到了；这里按同一份修复对齐 |

本工程无 lwIP / SPI 网口。

### 10.2 验证（2026-09-22，TASKING Debug，COM168）

```
fr test 2
FR0A(ERAY0) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x04004304 CCSV=0x00360302 EIR=0x00000016
FR1A(ERAY1) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x04004304 CCSV=0x00410302 EIR=0x00000016
FR selftest: both nodes NORMAL, 2 rounds each direction
[0] FR0->FR1 slot11 OK   [0] FR1->FR0 slot12 OK
[1] FR0->FR1 slot11 OK   [1] FR1->FR0 slot12 OK
FR selftest: PASS (2 rounds, 0 fails)
```

GCC（ADS tricore-gcc11 11.3.1）与 TASKING v6.3r1 均 **0 error**。

## 11 2026-09-22（续）AURIX Development Studio 里的 GCC/TASKING 构建修复

> 用户报告：在 ADS GUI 里编译下载后 **串口有打印但敲回车没反应**（GCC），TASKING 则根本编不过。
> 本轮把 ADS 的托管构建（`.cproject`）与 CMake 构建逐项对齐，定位到两处**只影响 ADS**的缺陷。

### 11.1 根因一：`.cproject` 里没有任何 `-D`，letter-shell 的用户配置被忽略

* CMake 构建给所有源文件传 `-DSHELL_CFG_USER="shell_cfg_user.h"`，而 ADS 的 `.cproject`
  **GCC 配置连 “Defined symbols (-D)” 选项都没有**（TASKING 配置也只有 `__CPU__=tc39xb`）。
* 于是 `shell.c` 编译时 `shell_cfg_user.h` 根本没被包含，`SHELL_TASK_WHILE` 回落到
  `shell_cfg.h` 的默认值 **1**（用户配置要求 0），`Shell`/`ShellCommand` 结构体布局也与
  `shell_port.c`（它直接 include 该头）不一致：`Shell_Process()` 里的 `shellTask()` 变成
  死循环、字段偏移错位 → **上电有打印、输入无响应**。
* **修复**：`Shell/letter-shell/src/shell_cfg.h` 给 `SHELL_CFG_USER` 加默认值
  `"shell_cfg_user.h"`。这样任何构建系统（ADS GUI / CMake / 其它）都不会漏掉用户配置，
  也避开了在 4 个配置 × 9 个工程里各写一遍带引号 `-D`（Eclipse 命令行生成器对引号的
  处理不可控：实测把引号丢掉后 `#include SHELL_CFG_USER` 会直接报错）。

  **实测复现与验证**（GCC Debug，去掉 `-DSHELL_CFG_USER` 等价 ADS）：

  | | 修复前 | 修复后 |
  | --- | --- | --- |
  | 冷启动日志 | 完整打印 | 完整打印 |
  | 敲 `ver` / `mcu` / `help` | **无任何响应** | 全部正常响应 |

### 11.2 根因二：TASKING 缺 `--language=+gcc`，`##__VA_ARGS__` 直接编译失败

* letter-shell 的 `SHELL_EXPORT_CMD()` 用了 GNU 扩展 `, ##__VA_ARGS__`（`shell.h:149/187/260`）。
* ADS 的 TASKING 默认参数只有 `--language=+volatile`（见 ADS 生成的 `subdir.mk`），
  缺 `+gcc` 时 cctc 报 **`ctc E250: missing argument for "..." parameter`**，
  `shell.c` / `shell_port.c` 编译失败 → **ADS 里 TASKING 根本编不过**。
* **修复**：`.cproject` 的两个 TASKING 配置各加一个选项（插件里本就有，只是默认关闭）：

  ```xml
  <option id="com.infineon.aurix.buildsystem.managed.c.compiler.tasking.gcc.<唯一数字>"
          name="Allow GNU C extensions (--language=+gcc)"
          superClass="com.infineon.aurix.buildsystem.managed.c.compiler.tasking.gcc"
          value="true" valueType="boolean"/>
  ```

  **实测**（用 ADS 同款默认参数调 cctc）：

  | 参数 | 结果 |
  | --- | --- |
  | `--language=+volatile`（ADS 默认） | `ctc E250` 多条 → 失败 |
  | `--language=+volatile,+gcc` | 通过 |

### 11.3 一并说明

* ADS GUI 第一次打开工程时会跑 “Project Booster” 同步库，它会自动给工程打补丁
  （本工程被加了 `Shell/shell_port.c` 的 `#include "shell_cfg_user.h"`、`shell_ext.h` 的
  `#include <stddef.h>`），并在 `tc397/.gitignore` 里加上 ADS 的构建目录 —— 都是 ADS 的正常行为。
* ADS 的 GCC 默认参数含 `-fdata-sections`（插件里 `defaultValue="true"`）。已实测：
  ADS 自带的 tricore-gcc11 会生成 `.bss.<sym>`（被 LSL 的 `*(.bss.*)` 收走、启动清零），
  与 Ubuntu gcc13 生成裸 `.<sym>` 的情况不同，**在 ADS 下无副作用**（见 `tc397_sdmmc` §1.3）。
* 验证：GCC 与 TASKING 全量重编 **0 error**；板端 `fr test 2` 与 shell 命令正常。

---

## 12 Ubuntu26 + GCC13 回归验证（2026-09-22）

* 工具链：`/opt/tricore-gcc` 13.4.1，TAS + `aurix_flasher`，串口 `/dev/ttyACM0` 921600。
* 编译：Debug（`build/gcc`）与 Release（`build/gcc-rel`）均 **0 error**。
* 上板：`fr test 5` 双节点 NORMAL_ACTIVE，双向 5 轮 **PASS（0 fails）**。
* 本次在 Ubuntu 侧无源码改动，Windows（`build.ps1`/TASKING/ADS-GCC）不受影响。

---

## 14 TC397 rev B 板 A+B 通道支持与实测（2026-12-16）

> 历史章节 §1–§12 为 rev A（只有 A 通道收发器 U19/U21 贴片）的 A-only 记录，原样保留。
> 本节是 rev B 板（4 片 NCV7383 全贴片）新增的 B 通道支持、命令与实测。

### 14.1 rev B 硬件确认（原理图 page 6 + iLLD PinMap + 实测）

* 4 片 NCV7383 全部贴片：**U19=FR0A、U20=FR0B、U21=FR1A、U22=FR1B**；
  2 路 A 通道相连（FR0A↔FR1A），2 路 B 通道相连（FR0B↔FR1B），终端电阻 ON，
  供电 5 V / VIO 3V3、TrackMode/strapping 与旧版一致（BGE/STBN/SCK=3V3，CSN=GND）。
* MCU 引脚与 iLLD PinMap（<code>_PinMap/TC39xB/IfxEray_PinMap_TC39xB_LFBGA292.c/.h</code>）：

| 通道 | TXD | TXEN | RXD | iLLD 符号 / RxSel | 实测 CUST1 |
| --- | --- | --- | --- | --- | --- |
| FR0A (ERAY0) | P02.0 alt6 | P02.4 alt6 | P02.1 | `IfxEray0_RXDA2_P02_1_IN` / `RxSel_c` | RISA=2 |
| FR0B (ERAY0) | P02.2 alt6 | P02.5 alt6 | P02.3 | `IfxEray0_RXDB2_P02_3_IN` / `RxSel_c` | RISB=2 |
| FR1A (ERAY1) | P14.10 alt7 | P14.9 alt7 | P14.8 | `IfxEray1_RXDA0_P14_8_IN` / `RxSel_a` | RISA=0 |
| FR1B (ERAY1) | P14.5 alt7 | P14.6 alt7 | P14.7 | `IfxEray1_RXDB0_P14_7_IN` / `RxSel_a` | RISB=0 |

* RX 选择：`IfxEray_initRxPinWithPadLevel()` 同时写 `CUST1.RISA/RISB`（A/B 各 2 bit，
  由 PinMap 的 `select` 决定：ERAY0=2，ERAY1=0），不是只配 IOCR。
* IOCR 实测（A+B 模式）：`P02_IOCR0=0x00B000B0`、`P02_IOCR4=0x0000B0B0`、
  `P14_IOCR4=0x00B8B800`、`P14_IOCR8=0x00B8B800`（输出 alt6=0xB0 / alt7=0xB8，
  RXD 输入 PC=0x00）；`fr pins` 采样 12 根线全部为高（sticky mask P02=0x3F、P14=0x7E0）。

### 14.2 驱动扩展（`Libraries/FlexRay/flexray_dual.{h,c}`）

* **通道模式**（默认 A+B）：`FRD_CH_MODE_AB/A/B`，`fr mode [ab|a|b]` 选择，下次
  `fr init`/`fr test` 生效；SUCC1.`CCHA/CCHB` 由模式决定（AB=1/1、A=1/0、B=0/1），
  B-only 时 `SUCC1.WUCS=1`（唤醒图案走 B）。
* **Message RAM 改为 5 buffer**（无 FIFO，`firstDynamicBuffer=5`）：

| buf | 用途 | 通道过滤 | 说明 |
| --- | --- | --- | --- |
| 0 | TX key slot（FR0=11 / FR1=12，startup+sync，continuous） | 按模式：AB 时 CHA=1,CHB=1 | 同一帧同时在 A+B 发送（CHA/CHB 对发送 buffer 是发送通道控制） |
| 1 | RX slot11 chA | CHA=1,CHB=0 | 收 FR0 帧的 A 通道副本 |
| 2 | RX slot11 chB | CHA=0,CHB=1 | 收 FR0 帧的 B 通道副本 |
| 3 | RX slot12 chA | CHA=1,CHB=0 | 收 FR1 帧的 A 通道副本 |
| 4 | RX slot12 chB | CHA=0,CHB=1 | 收 FR1 帧的 B 通道副本 |

  数据指针 0x30（TX）、0x40/0x50/0x60/0x70（RX 四个 buffer）。每路 RX 独立统计
  `rxOkA/rxOkB、rxErrA/rxErrB、rxNullA/rxNullB`，并记录每帧的
  `channelA(MBS.VFRA)/channelB(MBS.VFRB)/rcis(MBS.RCIS)` 与 `seq`（每 buffer 新数据序号）。
* **实测通道标志语义**（与旧假设不同，代码/测试按实测值判定）：
  * `MBS.VFRA=1` 表示 A 过滤 buffer 收到有效帧；`VFRB=1` 表示 B 过滤 buffer 收到有效帧，
    另一通道位恒 0。
  * `MBS.RCIS`：**1 = 通道 A，0 = 通道 B**（A buffer 实测 RCIS=1，B buffer 实测 RCIS=0）。
  * `MBS.NFIS`（bit27）与 `RDHS3.NFI` 同极性：**1=数据帧，0=空帧**
    （空 startup/sync 帧实测 NFIS=0，数据帧实测 NFIS=1）。§8.3 中"与 MBS.NFIS 相反"
    的表述有误，代码一直只用 iLLD 的 `header.nullFrameIndicator`，不受影响。
* **启动流程修正**：`frd_startup()` 先对所有节点发 FREEZE 等到 HALT，再做 Phase A
  （逐节点 CONFIG→READY→WAKEUP→COLDSTART→RUN）。原因：模式切换/重复 re-init 时若
  对端还在旧模式运行并持续发帧，第一个节点重新 CONFIG/WAKEUP 会在同一通道产生冲突，
  实测 `TEST1.CERA/CERB` 会残留 5 个 coding error（仅 FR0、仅切换后的首个 mode）；
  先全停后启动后本次启动期计数为 0（见 §14.4）。命令行仍兼容 `fr init`/`fr test N`。
* **TEST1.CERA/CERB 语义**：实测为**读后清零（read-clear）**——同名寄存器连续两次读，
  第一次 5、第二次 0（期间无任何写操作）。因此 `fr test` 在 bring-up 后先读一次记录
  **启动期**计数并清零，跑完 10 轮后再读一次作为**测试期**计数；判定只看测试期，
  启动期数值在日志/输出中单独打印，不掩盖数据帧错误。`fr status/regs/txact` 直接读
  TEST1 会消费当前计数（读后变 0），这是硬件行为。
* **TEST1 引脚回读位**：`RXA/RXB/TXA/TXB/TXENA/TXENB` 在本板实测恒读 0（即使 AOA/AOB=1、
  总线有帧）；Bus 活动的可靠证据用 `AOA/AOB`（12 ms 轮询累计，覆盖 ≥2 个 5 ms 周期）、
  peer 的 A/B 两路 RX 数据帧、TX buffer `MBS.FTA/FTB` 以及 GPIO `fr pins` 电平。

### 14.3 命令变化（保持旧命令兼容）

| 命令 | 说明 |
| --- | --- |
| `fr mode [ab|a|b]` | 查看/选择通道模式（默认 ab） |
| `fr init [ab|a|b]` | 双节点阻塞 bring-up（默认用当前模式） |
| `fr test [n] [ab|a|b]` | 自动双向回环（默认 n=5、ab）；每轮校验启用通道的 payload、slot、chA/chB/RCIS；统计测试期 CERA/CERB、rxErr、chMismatch；A-only 要求 rxOkB=0，B-only 要求 rxOkA=0 |
| `fr status` | 每节点 POC/CCSV/SUCC1/EIR/SIR + CCHA/CCHB/RISA/RISB/CERA/CERB + 收发/A-B 分通道计数 |
| `fr recv <0\|1> [A\|B]` | 显示最后有效帧：slot/cycle/len/**chA/chB/RCIS**/MBS/seq/data（默认 A、B 都显示） |
| `fr pins` | P02/P14 IOCR + 12 根 FlexRay 线粘滞高电平 + CUST1 RISA/RISB |
| `fr regs` | 增加 `CUST1`、`CCHA/CCHB/RISA/RISB/CERA/CERB/AOA/AOB/TXA/TXB/TXENA/TXENB` 解码 |
| `fr txact` | TEST1 累计 ≥12 ms：AOA/AOB/RXA/RXB/TXA/TXB/TXENA/TXENB + CERA/CERB 前后值 |
| `fr txview <0\|1> [0..4]` | OB VIEW 5 个 buffer，增加 MBS 全位解码（VFRA/VFRB/FTA/FTB/RCIS/NFIS/CCS…） |

节点名由 `FR0A(ERAY0)/FR1A(ERAY1)` 改为 `FR0(ERAY0)/FR1(ERAY1)`（现在每节点 A+B 两路）。

### 14.4 自动化测试 `tools/flexray_revb_test.py`

单次锁内完成 build(可选)→flash(可选)→20 s 启动风暴等待→全部串口测试→解析断言→总结。
脚本默认自锁 `/tmp/tc397_bench.lock`；也可在外部 `flock` 内运行（检测继承的锁 fd，不会二次加锁死锁）：

```bash
cd /home/z/temp/embedded/tc397
python3 tools/flexray_revb_test.py --build --flash --rounds 10      # 自锁
flock /tmp/tc397_bench.lock python3 tools/flexray_revb_test.py --build --flash --rounds 10  # 外部锁
```

日志：`temp/revb_fr_<ts>_{build,flash,boot,mcu,init_ab,status_ab,pins,regs,txact,
test_a,test_b,test_ab,recv,txview,final_status,final_regs,summary}.log`（每条命令有 `### CMD:`）。

**最终实测（2026-12-16 15:39:24–15:39:55，tag `20261216_153924`，一次锁内 build+flash+全测）：**
`revb_fr_20261216_153924_summary.log` = **Overall PASS，219/219 checks passed，0 failed**
（build 1/1、flash 1/1、init_ab 21/21、status_ab 15/15、pins 7/7、regs 5/5、txact 5/5、
test_a 34/34、test_b 34/34、test_ab 35/35、recv 11/11、txview 24/24、final_status 17/17、final_regs 7/7）。
板卡：`ChipID=0x8F239793 (CHREV=0x13)`（rev B），GCC Debug text=99360 B。

关键证据（节选自 `temp/revb_fr_20261216_153924_*.log`）：

* `fr init ab`（A+B）：
  ```
  FR0(ERAY0) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x0C004304 CCSV=0x00360302 EIR=0x00000016
  FR1(ERAY1) boot: rc=0@OK poc=2(NORMAL_ACTIVE) SUCC1=0x0C004304 CCSV=0x00410302 EIR=0x00000016
  FR0: CCHA=1 CCHB=1 RISA=2 RISB=2 CUST1=0x00002806 CERA=0 CERB=0 TEST1=0x00000000
  FR1: CCHA=1 CCHB=1 RISA=0 RISB=0 CUST1=0x00000006 CERA=0 CERB=0 TEST1=0x00000000
  ```
  `SUCC1=0x0C004305` 为 `ALLSLOTS` 后（bit26 CCHA=1、bit27 CCHB=1）；`EIR=0x16` 为启动期瞬态
  （CNA+SFBM+CCF），随后 `fr status` 读回 `EIR=0`、`SIR=0x0000CC1C`。
* `fr test 10 ab`（**10 轮 × 2 方向 × 2 通道 = 40 帧全 OK**）：40 条 OK 行均
  `chA=1 chB=0 RCIS=1`（chA，slot11/12 的 A 副本）或 `chA=0 chB=1 RCIS=0`（chB），
  payload 逐字节等于预期（FR0→FR1：`r*16+i`；FR1→FR0：按位取反），且同轮同向 A/B 数据完全一致。
  首末轮示例：
  ```
  [0] FR0->FR1 slot11 chA OK: chA=1 chB=0 RCIS=1 len=16 MBS=0x0F101001 data=000102030405060708090A0B0C0D0E0F
  [0] FR0->FR1 slot11 chB OK: chA=0 chB=1 RCIS=0 len=16 MBS=0x0E141002 data=000102030405060708090A0B0C0D0E0F
  [9] FR1->FR0 slot12 chA OK: chA=1 chB=0 RCIS=1 len=16 MBS=0x0F281001 data=6F6E6D6C6B6A69686766656463626160
  [9] FR1->FR0 slot12 chB OK: chA=0 chB=1 RCIS=0 len=16 MBS=0x0E2C1002 data=6F6E6D6C6B6A69686766656463626160
  FR selftest[A+B]: PASS (10 rounds, 0 fails, errFails=0)
  FR selftest: coding errors (TEST1 read-clear): startup FR0 CERA=0 CERB=0 FR1 CERA=0 CERB=0 | test-window FR0 CERA=0 CERB=0 FR1 CERA=0 CERB=0
    stats FR0(ERAY0): txOk=10 rxOkA=39 rxOkB=39 rxErr=0 CERA=0 CERB=0 chMismatch=0
    stats FR1(ERAY1): txOk=10 rxOkA=41 rxOkB=41 rxErr=0 CERA=0 CERB=0 chMismatch=0
  ```
* `fr test 10 a`（仅 A，**20/20 OK**，PASS）：`CCHA=1 CCHB=0`，
  FR0/FR1 `rxOkA=20/21、rxOkB=0`（B 隔离，无任何 B 数据帧），rxErr=0、CERA/CERB=0、chMismatch=0。
* `fr test 10 b`（仅 B，**20/20 OK**，PASS）：`CCHA=0 CCHB=1`，
  FR0/FR1 `rxOkB=20/21、rxOkA=0`（A 隔离），rxErr=0、CERA/CERB=0、chMismatch=0。
* `fr txview 0 0 / 1 0`（TX buffer）：`FID=11/12 CHA=1 CHB=1 CFG=1`，
  `MBS: FTA=1 FTB=1`（两节点各 10 次发送均在 A、B 两通道发出）。
* `fr txview 0 3/4`、`fr txview 1 1/2`（RX buffer）：A buffer `VFRA=1 VFRB=0 RCIS=1 NFIS=1`，
  B buffer `VFRA=0 VFRB=1 RCIS=0 NFIS=1`，同 slot 的 A/B buffer 数据字（D0）一致且等于末轮 payload。
* `fr recv 0 / 1`：
  ```
  FR0(ERAY0) last RX chA: slot=12 cycle=... len=16 chA=1 chB=0 RCIS=1 ... data=6f6e6d6c6b6a69686766656463626160
  FR0(ERAY0) last RX chB: slot=12 cycle=... len=16 chA=0 chB=1 RCIS=0 ... data=6f6e6d6c6b6a69686766656463626160
  FR1(ERAY1) last RX chA: slot=11 cycle=... len=16 chA=1 chB=0 RCIS=1 ... data=909192939495969798999a9b9c9d9e9f
  FR1(ERAY1) last RX chB: slot=11 cycle=... len=16 chA=0 chB=1 RCIS=0 ... data=909192939495969798999a9b9c9d9e9f
  ```
* `fr txact`：`FR0/FR1: AOA=1 AOB=1 ... CERA 0->0 CERB 0->0`（A、B 总线均有活动）。
* 最终 `fr status`（停在 A+B NORMAL_ACTIVE）：两节点 `POC=2`、`CCHA=1 CCHB=1`、
  `rxOkA=rxOkB=197/199`、`rxErr=0`、`chMismatch=0`、`EIR=0`；
  `fr regs` 复核 `SUCC1=0x0C004305`、`CCSV=0x00360302/0x00410302`、`EIR=0`、`TEST1=0`。

### 14.5 调试记录与未决项（如实说明）

* **模式切换 CERA/CERB=5 根因**：153409 那轮中 `test_a` 的 FR0 `CERA=5`、`test_ab` 的
  FR0 `CERB=5`（`test_b` 为 0，final status 首读后为 0）。定位为**模式切换瞬态**：
  `frd_startup()` 逐个节点启动时，FR1 仍在旧模式持续发帧，FR0 重新 CONFIG/WAKEUP 在
  同一通道与旧帧冲突产生 coding error。修复：`frd_startup()` 先全节点 FREEZE/HALT 再逐个
  启动（等同冷启动顺序）；同时把 TEST1.CERA/CERB 的启动期与测试期计数分开记录与判定。
  修复后 153924 轮三模式 startup/test-window 均为 0；但**若只冷启动后直接跑 A+B 不复位**
  仍建议以脚本日志为准。
* **未做/风险**：
  * 仅验证 GCC Debug 构建（TASKING/ADS 与 Release 未为 rev B 重编验证；改动为通用 C 代码）。
  * 每个模式 10 轮、单次自动化运行；未做长时间 soak/温度/EMC 测试。
  * TEST1 的引脚回读位 `RXA/RXB/TXA/TXB/TXENA/TXENB` 恒 0 原因未查（不影响结论，证据改用
    AOA/AOB + peer A/B RX + MBS.FTA/FTB + GPIO 电平）。
  * 模式切换瞬态（未 halt 对端时）CERA/CERB 会记到切换后首个 mode 的测试里；已通过驱动
    先全 halt 规避并在 selftest 中显式分离启动期/测试期计数。

---

## 13 许可

* iLLD/Libraries：Infineon Boost Software License 1.0
* Letter-Shell：MIT
* 其余移植代码内部许可
