# tc397_hss — TC397XX rev B + 双路 WSTD6020AN 高边开关（U30/U31 四路输出，2026-12-16 实测）

> **一句话结论（2026-12-16 rev B 实测）：U30（HSS0/HSS1）与 U31（HSS2/HSS3）共 8 根控制 IO
> 全部改为真 GPO 推挽输出后，`hss test` 差分矩阵连续 3 次均为 8/8 control pins PASS、
> 4/4 outputs PASS（0 MARGINAL / 0 FAIL）；4 路输出各自短脉冲带载均能开关，
> AN14/AN15 的 IS 检测与 DEN/DSEL 真值表、双通道 mux 均符合预期。**
> **待确认风险：U30 的 HSS0（1K 负载）用差分 delta 按 K0=1560 反算 Iout≈19~25mA，
> 而 11.76V/1K 理论仅≈11.8mA（约 1.6~2.1x 偏高）；同片 HSS1（500Ω）也偏高约 10~30%，
> 而 U31 的 HSS2（333Ω）/HSS3（250Ω）与理论吻合较好（0.86~1.04x）。
> 详见 §5.4；当前 Iout 数值只作量级参考，不能当作高精度标定结论。**

> **原版 Rev A 兼容性**：本工程按 rev B 引脚（U30=HSS0/HSS1，U31=HSS2/HSS3）编写。原版 Rev A
> 的 HSS0 控制脚在 P40.x 为 input-only 不可直接驱动（2026-11-27 飞线到 P34.3/P34.4/P33.14/P33.15 后
> HSS0 可用），HSS1 仍在 P40.4~7 不可驱动；原版 Rev A 需飞线/仅 HSS0 可用，不保证本工程测试通过。

本工程由 `tc397_adc` 拷贝而来（基线 commit `b63bea7`），在 **EVADC AN0~AN47
监测 + `adc`/`adcdbg` 命令** 之外提供 **两片稳先微 WSTD6020AN（U30/U31）四路高边开关的
`hss` Shell 命令**。其余（UART0 921600、P13.0 LED、心跳、`mcu/temp/sysinfo`）与 adc 基线一致。

* 工具链/下载：tricore-gcc 13.4.1（`/opt/tricore-gcc`）+ TAS/DAS 8.3.0 +
  `aurix_flasher`（`/home/z/lz/tc387/ref/aurix_flasher_linux-master/linux/aurix_flasher`）
* 串口：`/dev/ttyACM0`（1a86:55d3，921600-8N1，ASCLIN0 P14.0 TX / P14.1 RX）
* 电源域：VDDM/VREF 接 TLF35584 VREF 5V，ANx 满量程 5V，`Vpin = raw × 5.0 / 4096`（12bit）；
  rev B 实测 VBAT≈**11.76V**（AN10 raw≈578.7，ext≈11.773~11.776V）
* 板卡：SAL-TC397XXP-256F300S BD rev B，ChipID `0x8F239793`，CHREV `0x13`
* 固件版本串仍显示 `Build : Nov 27 2026 18:01:14`（`shell_port.c` 未重编，`Version/Build`
  取自该文件编译时刻）；判断新固件是否烧入看启动打印 `HSS init (rev B: ...)` 与 `hss` 首行。

---

## 0 rev B 硬件映射（2026-12-16）

原理图（`tc397_1_ref_sch.pdf` 第 11 页 HSS 页）与 rev B 网络表确认：

| 器件 | 输出 | 控制信号（网络名） | TC397 引脚 | 负载到 GND | IS 检测 |
| --- | --- | --- | --- | --- | --- |
| U30（dev 0） | HSS0（OUT0） | HSS0_IN0 / HSS0_DEN / HSS0_DSEL / HSS0_IN1 | **P34.3 / P34.4 / P33.14 / P33.15** | 1KΩ | IS→R249 4.7K→R253 1K→GND→ADC_HSS0→47K+3K→**AN14** |
| U30（dev 0） | HSS1（OUT1） | 同上（IN1 控制 OUT1） | 同上 | 500Ω | 同上 |
| U31（dev 1） | HSS2（OUT0） | HSS1_IN0 / HSS1_DEN / HSS1_DSEL / HSS1_IN1 | **P33.2 / P33.3 / P32.4 / P23.0** | 333Ω | IS→R257 4.7K→R254 1K→GND→ADC_HSS1→47K+3K→**AN15** |
| U31（dev 1） | HSS3（OUT1） | 同上（IN1 控制 OUT1） | 同上 | 250Ω | 同上 |

> 注：网络名沿用了原理图命名（U31 的控制网络仍叫 HSS1_*），但 U31 的两路**输出**是 HSS2/HSS3；
> 本工程统一用 dev 0=U30、dev 1=U31，输出编号 `HSSn = dev*2 + ch`（HSS0..HSS3）。

### 0.1 rev B 关键差异

* **U31 也已改成真 GPO**：旧 rev A 只有 U30 飞线到 P34.3/34.4/P33.14/33.15，U31 仍是 P40.4~7
  input-only 只能监测；rev B 上 U31 的四根控制线改为 P33.2/P33.3/P32.4/P23.0，**U30/U31 都可驱动**。
* **4 路负载**：HSS0=1K、HSS1=500Ω（U30），HSS2=333Ω、HSS3=250Ω（U31），全部对 GND；
  11.76V 下理论电流约 **11.8 / 23.5 / 35.4 / 47.1 mA**（忽略 RON≈18mΩ/ch 压降）。
* **IS 仍为 AN14（U30）/AN15（U31）**，47K+3K 分压通道；换算沿用旧工程口径（假设 A：`ext=Vis`）。
* **功率/安全**：11.76V 下 250Ω≈0.55W、333Ω≈0.42W、500Ω≈0.28W、1K≈0.14W；
  固件所有用例均为短脉冲（每用例 ON 约 69ms，单次只开一路，用例间与结束时 AllOff）。

### 0.2 引脚复用与 pad 配置核查

1. **iLLD PinMap**：`Libraries/iLLD/TC3xx/Tricore/_PinMap/TC39xB/IfxPort_PinMap_TC39xB_LFBGA292.{h,c}`
   中 8 个引脚均存在且为标准 `IfxPort_Pxx_y = {&MODULE_Pxx, y}`：
   `P34_3/P34_4`（MODULE_P34）、`P33_2/P33_3/P33_14/P33_15`（MODULE_P33）、
   `P32_4`（MODULE_P32）、`P23_0`（MODULE_P23）；与 P40.x input-only 不同，这些 ball 都有
   标准 GPIO 输出驱动器（Port 23/32/33/34 的 IOCR 等 SFR 也都在 `IfxPort_reg.h` 中）。
2. **复用冲突**：这些引脚的复用功能（P33.2: ASCLIN3_SCLK/QSPI2_SLSO10/EMUX01/FC5/G10CH5/SENT8C/PSI5_TX0；
   P33.3: ASCLIN5_SCLK/QSPI4_SLSO2/EMUX00/FC4/G10CH4/SENT7C/PSI5_RX1C；
   P32.4: PMS DCDCSYNC/ASCLIN1_CTSB/MSC1_EN0/SDI2/SCU_EXTCLK1；P23.0: CAN10_RXD；
   P33.14/15、P34.3/4 的 ASCLIN/QSPI/SENT/EVADC G10 等）在本工程中**均未使用**
   （本工程只用 UART0=ASCLIN0 P14.0/1、EVADC AN0..47、P13.0 LED 及旧 `hss dbg` 的 P40 调试口）。
3. **板级复用**：rev B 原理图页 1 引脚表确认 P33.2=HSS1_IN0、P33.3=HSS1_DEN、P32.4=HSS1_DSEL、
   P23.0=HSS1_IN1、P34.3/4/P33.14/15=HSS0_*；P32.4 与 CAN3/CAN7 等无关。
   页 11 备注提到 P33/P34 控制网络有外部下拉防上下电抬压（推挽驱动可覆盖）。
4. **pad 配置**：`Hss_Init()` 先把 8 脚 latch 预置低，再统一配
   `IfxPort_Mode_outputPushPullGeneral`（IOCR PC=0x10）+
   `IfxPort_PadDriver_cmosAutomotiveSpeed1`（PDR nibble=0，静态控制信号取最慢边沿）。
   复位后各引脚先保持默认输入，由板级下拉/外部电阻定低电平，不会产生上电高脉冲。

### 0.3 IS 换算口径（沿用旧工程）

```
AN14/AN15: 47K+3K 分压，ext = pin × 50/3 = Vis（IS 节点电压）
Vis = Iis × 1K（R253/R254；R249/R257 4.7K 为 IS 串联电阻）
Iis = Vis / 1K；Iout = K × Iis，K0=1560（datasheet IOUT=50mA，±15%）
每 1 raw（AN14/15）= pin 5/4096V × 50/3 / 1K × 1560 ≈ 31.74mA 等效（K0=1560 时）
```

原理图备注写 `K=715 @50mA / 2080 @0.5A / 2485 @2A`；旧 rev A 板在 52mA（500Ω@25.85V）
差分实测 delta≈1.62 raw，反算 K≈1560，支持 datasheet K0=1560。
但 rev B 的 HSS0（约 12mA）出现 2x 偏差，低电流段 K 是否偏离 1560 仍需标定（见 §5.4）。
`hss` 仍同时打印 K0=1560 与 715 两列供对照。

---

## 1 原理说明

### 1.1 WSTD6020AN 主要特性（数据手册 `WSTD6020ANDatasheet_A1_EN-*.pdf`）

* 双通道智能高边开关，DFN9×6-14L，AEC-Q100，RON=18mΩ/ch（Tj=25℃），
  单通道标称 9A、双通道 7A/ch，限流约 40A，工作电压 8~36V。
* 逻辑输入 3.3V/5V CMOS 兼容：`VLOW≤0.9V`、`VHIGH≥2.1V`，上限 ≤6.0V；本工程 GPIO 3.3V 满足。
* 引脚：`GND(1)`、`IN0(2)`、`DEN(3)`、`IS(4)`、`DSEL(5)`、`IN1(6)`、`NC(7)`、
  `OUT1(8/9/10)`、`OUT0(12/13/14)`、`VS(EPAD=15)`。
* `IN0/IN1`：高=对应 OUT 开；`DEN`：高=IS 有效，低=IS 高阻；`DSEL`：低=ch0、高=ch1（DEN=1 时有效）。
* `IS`：与选中通道负载电流成比例的模拟电流，`IIS = IOUT/K`；板上 1K 下拉做 I-V：`Vis = IIS×1K`。
* 真值表要点：`IN=L,DEN=L → OUT=L,IS=0`；`IN=L,DEN=H → OUT=L,IS=0`；
  `IN=H,DEN=H → OUT=H,IIS=IOUT/K`；`DEN=L → IS=Hi-Z`（与 IN 无关）。
* 诊断时序：DEN↑→有效 ≤100us；IN↑→有效 80~250us；固件统一等 3~5ms 裕量。
* 保护：欠压关断、过压钳位（~64V）、限流、丢地/丢 VS 保护、过温锁存（~175℃）。
* IS 关断漏电流：datasheet 给出的 `IIS0` 在 DEN=0 时 0~1µA、DEN=1 且无负载电流时最大约 15µA；
  加上 ADC 零点/量化，本板关断态平均 raw≈0.5（≈10mV ext，K0 等效约 15mA），必须在差分中扣除。

### 1.2 历史结论：P40.x 在 TC397 LFBGA292 上是 input-only（2026-09-16）

任务书最初把 HSS 控制脚接在 P40.0~7（复用 AN24~27/32/33/36/37）。三重证据确认
这 8 个 ball 没有数字输出驱动：

1. Datasheet 引脚表：8 脚类型均为 `I`、缓冲 `S/HighZ`，复用功能全是输入
   （SENT/EVADC/CCU/EDSADC），无 `O` 行；
2. User Manual Part-1 §14：`Not available for P40.x and P41.x`；
3. 板测：IOCR 写输出、OUT 锁存置位、PDISC 关模拟均成功，但 ball 不动（AN24 高低锁存同为 ~12mV）。

因此 rev A 对 U30 飞线，rev B 进一步把 U31 也接到真 GPO。
本工程 `App/hss.c` 的引脚表已完全不再把 P40 作为 HSS 控制脚；`hss dbg` 仅作为旧 P40 调试探针保留。

### 1.3 固件实现（`App/hss.{h,c}` + `Shell/shell_hss.c` + `Cpu0_Main.c`）

* `App/hss.h/.c`
  * 引脚表（每项 `{port,pin,outputCapable}`，rev B 八脚均为 1）：

    ```
    U30(dev0): IN0=P34.3  IN1=P33.15  DEN=P34.4  DSEL=P33.14
    U31(dev1): IN0=P33.2  IN1=P23.0   DEN=P33.3  DSEL=P32.4
    ```

  * 负载表：`{ {1000, 500}, {333, 250} }` Ω（`Hss_GetLoadOhm(dev,ch)`）；
    `Hss_OutIndex(dev,ch)=dev*2+ch`（0..3 ↔ HSS0..HSS3）；`Hss_PortNo()` 支持 P23/P32/P33/P34；
  * `Hss_Init()`：latch 预置低 → 8 脚 `outputPushPullGeneral` + `cmosAutomotiveSpeed1`；
  * `Hss_DelayUs()`：基于 STM0 自由计数（100MHz，100 ticks/µs）的微秒忙等，供 ADC 快速平均；
  * `Hss_DelayMs()` 保留 1ms tick 忙等，用于开关稳定等待。
* `Shell/shell_hss.c`
  * `hss`/`status`：显示 U30/U31 映射、负载、GPIO 回读、AN14/15 平均 8 次、双假设 Iout；
  * `hss on/off <dev> <ch>`、`hss den/dsel <dev> <0|1>`、`hss pin <dev> <sig> <0|1>`；
  * `hss diag [dev [ch]]`：置 IN=1 + DEN=1/DSEL=ch，等 3ms，按 avg32 读 IS，**读完自动 AllOff**
    （旧版 diag 会把最后一路留在 ON，rev B 已改为安全收尾）；
  * `hss sense [dev [avg]]`（新增）：不改变任何输出，按当前引脚状态平均读 IS（基线/对照用）；
  * `hss offall`：两器件 IN0/IN1/DEN 拉低、DSEL=ch0；
  * `hss regs`：只读存在的 SFR：P34（OUT/IN/IOCR0/IOCR4/PDR0）、P33（OUT/IN/IOCR0/IOCR4/IOCR12/PDR0/PDR1）、
    P32（OUT/IN/IOCR0/IOCR4/PDR0）、P23（OUT/IN/IOCR0/PDR0）；**绝不读 P34.PDR1**；
  * `hss test [avg]`：见 §3.2；
  * `hss dbg [0..7]`：旧 P40 settled 探针（P40.0 仍可用 `Adc_ReadAn24` 监测）。
* `Cpu0_Main.c`：启动打印更新为
  `HSS init (rev B: U30 P34.3/34.4/33.14/33.15, U31 P33.2/33.3/32.4/23.0 outputs)...` /
  `HSS ready (HSS0..HSS3 = U30/U31 all GPO, try 'hss')`。
* `App/adc.c` 沿用 adc 基线：AN14 名 `HSS0`、AN15 名 `HSS1`（对应 U30/U31 IS 的 47K+3K 通道）。

---

## 2 目录结构与改动

```
tc397_hss/
├── App/hss.h / hss.c          # rev B 双器件引脚表 + 负载表 + 推挽初始化 + 薄封装 + DelayUs
├── Shell/shell_hss.c          # hss 命令、sense、diag、test 矩阵、regs（P34/P33/P32/P23）
├── Cpu0_Main.c                # 启动打印更新
├── README.md                  # 本文件
└── build/gcc/tc397_hss.{elf,hex,map}
```

仓库级脚本：

* `tc397/tools/hss_revb_test.py`（本次新增）—— 单次 flock 内完成复位采样、基线、
  `hss test` 重复矩阵、`hss diag` 四通道逐路点测、offall，并解析 PASS；
  日志写 `tc397/temp/revb_hss_<ts>.log`。
* `tc397/tools/hss_io_test.py` 为 rev A 历史脚本（解析 `4/4 HSS0` 旧格式，未改动）。

---

## 3 构建、下载与测试方法

### 3.1 构建与下载（Ubuntu 26.04）

```bash
cd /home/z/temp/embedded/tc397/tc397_hss
./build.sh build                        # Debug，text 103524 字节（本次最终）
./build.sh download                     # 需 TAS: systemctl status tas-server
./build.sh reset                        # 经 flasher -read 触发复位并运行
```

**重要**：板上同一时间只允许一个流程碰 DAP/串口；烧录与串口测试必须放在**同一个**
`flock /tmp/tc397_bench.lock` 内完成，避免烧完被其他 agent 的固件覆盖。
本地 Windows 侧推荐：

```powershell
python scripts\rb.py lock 'set -o pipefail; cd /home/z/temp/embedded/tc397/tc397_hss && export PATH=/opt/tricore-gcc/bin:$PATH && ./build.sh download 2>&1 | tee /home/z/temp/embedded/tc397/temp/revb_hss_flash_$(date +%Y%m%d_%H%M%S).log && cd /home/z/temp/embedded/tc397 && python3 tools/hss_revb_test.py --reset-boot --avg 256 --repeats 3 --log /home/z/temp/embedded/tc397/temp/revb_hss_$(date +%Y%m%d_%H%M%S).log'
```

本次最终执行记录：

* 编译：`cd /home/z/temp/embedded/tc397/tc397_hss && export PATH=/opt/tricore-gcc/bin:$PATH && ./build.sh build`
  → 日志 `temp/revb_hss_build_20261216_152702.log`，text=103524 bytes；
* 烧录+测试（同一 lock）：`./build.sh download` + `python3 tools/hss_revb_test.py --reset-boot --avg 256 --repeats 3`
  → 日志 `temp/revb_hss_flash_20261216_153025.log`、`temp/revb_hss_20261216_153031.log`；
* 更早一次完整通过（相同固件逻辑，未加 `sense` 前）：`temp/revb_hss_20261216_151544.log`。

### 3.2 自动差分矩阵 `hss test [avg]`

目的：每个控制信号单独变化、其余不变，用对应 IS 通道（U30=AN14，U31=AN15）的 avg 次平均 raw
差分判定；每个用例只开一路输出，避免同时带载与电源/K 误差干扰。`avg` 范围 4..512，默认 **256**；
相邻采样间隔 **250µs**（G1 的 8 通道扫描轮次只有几十 µs，每次仍是新转换），
因此单用例 ON 时间 ≈ 5ms 稳定 + 256×250µs ≈ **69ms**，用例间 `AllOff` 并等 2/3ms。

| 用例 | DEN | DSEL | IN0 | IN1 | 含义 |
| --- | --- | --- | --- | --- | --- |
| A | 1 | 0 | 0 | 0 | ch0 关，mux 选 ch0（基线） |
| B | 1 | 0 | 1 | 0 | ch0 开，mux 选 ch0 |
| C | 0 | 1 | 0 | 1 | ch1 开但 DEN=0 → IS Hi-Z |
| D | 1 | 1 | 0 | 1 | ch1 开，mux 选 ch1 |
| E | 1 | 0 | 0 | 1 | ch1 开，但 mux 选 ch0（错通道，应≈基线） |
| F | 1 | 1 | 0 | 0 | ch1 关，mux 选 ch1（基线） |

差分定义（每器件独立做 6 用例）：

```
DEN  = D - C   （ch1 开、DSEL=1；DEN 0→1 使 IS 有效）
IN0  = B - A   （DEN=1、DSEL=0；IN0 0→1）
IN1  = D - F   （DEN=1、DSEL=1；IN1 0→1）
DSEL = D - E   （ch1 开、DEN=1；DSEL 0→1 选中 ch1 而非 ch0）
```

DEN/DSEL 故意用 ch1 作被测通道（U30=HSS1 500Ω / U31=HSS3 250Ω，信号更强）；
IN0/IN1 测实际输出通道（HSS0=1K、HSS1=500Ω、HSS2=333Ω、HSS3=250Ω）。

### 3.3 判据（按负载电流归一化 + 噪声下限）

```
每 raw 等效电流（假设 A，K0=1560） = 31.738 mA/raw
理论 delta_expected = (VBAT_AN10 / Rload) / 31.738   （VBAT 用本用例前 AN10 ext 实测值）
PASS     : delta >= max(0.15 raw, 0.25 × delta_expected)
MARGINAL : delta >= max(0.08 raw, 0.12 × delta_expected)
FAIL     : 其他
```

阈值按各通道负载缩放：1K 通道 PASS≥0.15 raw（约 4.8mA 等效），500Ω ≥0.19 raw，333Ω ≥0.28 raw，
250Ω ≥0.37 raw；0.15/0.08 raw 的下限确保 1K 通道与 avg=256 的噪声（差值的 σ 约 0.03~0.05 raw）
仍有足够裕量；同时 `hss_revb_test.py` 默认做 **3 次独立重复**，要求每次都 8/8 pins + 4/4 outputs PASS。

### 3.4 一键脚本 `tools/hss_revb_test.py`

```bash
# 必须持 /tmp/tc397_bench.lock；例如：
flock /tmp/tc397_bench.lock python3 /home/z/temp/embedded/tc397/tools/hss_revb_test.py \
    --reset-boot --avg 256 --repeats 3 \
    --log /home/z/temp/embedded/tc397/temp/revb_hss_$(date +%Y%m%d_%H%M%S).log
```

脚本流程：`reset` 捕获启动日志 → `version`/`hss`/`hss regs`/`adc 10,14,15` → 基线对照
（`hss sense` 在 DEN=0 全关、DEN=1 关断、DEN=0 且输出 ON 三种状态下各平均 256 次）→
`hss test <avg>` × repeats → `hss diag` 逐通道 4 次（每次自动 AllOff）→ `hss offall` → `hss` 复核；
末尾解析每条 `RESULT`/`SUMMARY`、基线、逐通道 diag（raw - 矩阵基线）并打印 `OVERALL: PASS/FAIL`。

### 3.5 手动单步（短脉冲，注意收尾 AllOff）

```
hss offall
hss den 0 1              # U30 DEN=1
hss dsel 0 0             # 选 ch0
hss on 0 0               # IN0=1 → HSS0（1K）带载
hss sense 0 256          # 读 AN14 平均（或 hss diag 0 0，自动收尾）
hss offall               # 安全状态
```

---

## 4 寄存器与引脚证据（rev B 实测）

`hss regs` 实测（最终日志 `temp/revb_hss_20261216_153031.log`；两次运行一致）：

```
P34 OUT=0x00000000 IN=0x00000006
P34 IOCR0=0x80000000 IOCR4=0x00000080 PDR0=0x22200222
P33 OUT=0x00000000 IN=0x000016F1
P33 IOCR0=0x80800000 IOCR4=0x00000000 IOCR12=0x80800000
P33 PDR0=0x22220022 PDR1=0x00222222
P32 OUT=0x00000000 IN=0x000000EC
P32 IOCR0=0x00000000 IOCR4=0x00000080 PDR0=0x22202222
P23 OUT=0x00000000 IN=0x000000DE
P23 IOCR0=0x00000080 PDR0=0x22222220
```

解读（IOCR 每 PC 字段 5bit，始于每字节 [7:3]；PC=0x10=推挽 general，寄存器字节为 0x80；
PDR 每 pin 4bit，nibble=0 表示 `cmosAutomotiveSpeed1`）：

| 引脚 | IOCR 字段证据 | PDR 证据 | 结论 |
| --- | --- | --- | --- |
| P34.3（U30 IN0） | P34 IOCR0 top byte=0x80 → PC3=0x10 | P34 PDR0 nibble3=0 | 推挽输出/speed1 |
| P34.4（U30 DEN） | P34 IOCR4 byte0=0x80 → PC4=0x10 | P34 PDR0 nibble4=0 | 推挽输出/speed1 |
| P33.14（U30 DSEL） | P33 IOCR12 byte2=0x80 → PC14=0x10 | P33 PDR1 nibble6=0 | 推挽输出/speed1 |
| P33.15（U30 IN1） | P33 IOCR12 byte3=0x80 → PC15=0x10 | P33 PDR1 nibble7=0 | 推挽输出/speed1 |
| P33.2（U31 IN0） | P33 IOCR0 byte2=0x80 → PC2=0x10 | P33 PDR0 nibble2=0 | 推挽输出/speed1 |
| P33.3（U31 DEN） | P33 IOCR0 byte3=0x80 → PC3=0x10 | P33 PDR0 nibble3=0 | 推挽输出/speed1 |
| P32.4（U31 DSEL） | P32 IOCR4 byte0=0x80 → PC4=0x10 | P32 PDR0 nibble4=0 | 推挽输出/speed1 |
| P23.0（U31 IN1） | P23 IOCR0 byte0=0x80 → PC0=0x10 | P23 PDR0 nibble0=0 | 推挽输出/speed1 |

启动日志证据（`--reset-boot` 捕获，ChipID `0x8F239793` CHREV `0x13`）：

```
HSS init (rev B: U30 P34.3/34.4/33.14/33.15, U31 P33.2/33.3/32.4/23.0 outputs)...
HSS ready (HSS0..HSS3 = U30/U31 all GPO, try 'hss')
```

`hss` 状态输出确认映射：

```
HSS rev B: U30=HSS0(1K)/HSS1(500R) IS=AN14, U31=HSS2(333R)/HSS3(250R) IS=AN15
U30 (HSS0/HSS1, IS=AN14):   IN0=P34.3   DEN=P34.4   DSEL=P33.14   IN1=P33.15  [GPO driven]
U31 (HSS2/HSS3, IS=AN15):   IN0=P33.2   DEN=P33.3   DSEL=P32.4   IN1=P23.0  [GPO driven]
```

---

## 5 实测结果（2026-12-16，rev B，Debug text=103524，VBAT 11.773~11.776V）

数据来源：`temp/revb_hss_20261216_153031.log`（avg=256，3 次重复，最终固件）与
`temp/revb_hss_20261216_151544.log`（avg=256，3 次重复，同一测试逻辑的初次验证）。
共 6 次独立运行全部 8/8 pins PASS、4/4 outputs PASS、0 MARGINAL/FAIL。

### 5.1 差分矩阵结果（6 次运行范围）

| 信号 | 引脚 | 被测通道/负载 | delta（raw，6 次范围） | Iout(K0=1560) | 理论电流 | 判定 |
| --- | --- | --- | --- | --- | --- | --- |
| U30_DEN  | P34.4  | HSS1 / 500Ω  | 0.83 ~ 0.91 | 26.3 ~ 29.0 mA | 23.5 ~ 23.6 mA | **PASS** |
| U30_IN0  | P34.3  | HSS0 / 1KΩ   | 0.61 ~ 0.79 | 19.4 ~ 25.0 mA | 11.8 mA | **PASS**（Iout 偏高待确认） |
| U30_IN1  | P33.15 | HSS1 / 500Ω  | 0.81 ~ 0.99 | 25.7 ~ 31.4 mA | 23.5 ~ 23.6 mA | **PASS** |
| U30_DSEL | P33.14 | HSS1 / 500Ω  | 0.79 ~ 0.94 | 25.1 ~ 29.8 mA | 23.5 ~ 23.6 mA | **PASS** |
| U31_DEN  | P33.3  | HSS3 / 250Ω  | 1.30 ~ 1.43 | 41.2 ~ 45.4 mA | 47.1 mA | **PASS** |
| U31_IN0  | P33.2  | HSS2 / 333Ω  | 1.07 ~ 1.16 | 34.1 ~ 36.9 mA | 35.4 mA | **PASS** |
| U31_IN1  | P23.0  | HSS3 / 250Ω  | 1.28 ~ 1.45 | 40.5 ~ 46.0 mA | 47.1 mA | **PASS** |
| U31_DSEL | P32.4  | HSS3 / 250Ω  | 1.30 ~ 1.40 | 41.4 ~ 44.4 mA | 47.1 mA | **PASS** |

最终 run 的原始用例值（avg=256；`A/F` 为关断基线）：

| 用例 | U30 AN14 raw（3 次） | U31 AN15 raw（3 次） | 含义 |
| --- | --- | --- | --- |
| A | 0.47 / 0.57 / 0.50 | 0.49 / 0.55 / 0.51 | ch0 关，mux ch0 |
| B | 1.26 / 1.18 / 1.19 | 1.64 / 1.61 / 1.65 | ch0 开，mux ch0 |
| C | 0.53 / 0.50 / 0.54 | 0.54 / 0.54 / 0.52 | ch1 开，DEN=0 |
| D | 1.45 / 1.37 / 1.38 | 1.91 / 1.86 / 1.92 | ch1 开，mux ch1 |
| E | 0.56 / 0.58 / 0.49 | 0.51 / 0.53 / 0.55 | ch1 开，mux ch0（错通道） |
| F | 0.46 / 0.56 / 0.54 | 0.56 / 0.58 / 0.47 | ch1 关，mux ch1 |

结论：

1. **8 根控制线全部有效**：IN0/IN1 分别能开对应通道，DEN 能门控 IS，DSEL 能正确选 ch0/ch1；
2. **真值表符合**：DEN=0 且 ch1 开（用例 C）读数回落到基线；DSEL=0 时 ch1 开（用例 E）读数回落到基线；
   只有“被 DSEL 选中且对应 IN=1”的通道才有 IS 抬升；
3. **4 路输出（HSS0..HSS3）均能带载开关**；每个用例只开一路，ON 约 69ms，结束后 AllOff。

### 5.2 关断基线 / IS 零点对照（最终运行，`hss sense` avg=256）

```
BASELINE AN14: DEN=0 off=0.54 raw, DEN=1 ch0off=0.49 raw, DEN=0+IN0=1(IS Hi-Z)=0.52 raw
BASELINE AN15: DEN=0 off=0.54 raw, DEN=1 ch1off=0.57 raw, DEN=0+IN1=1(IS Hi-Z)=0.48 raw
```

* 关断态基线约 **0.5 raw**（≈10mV ext；按 K0=1560 等效约 15mA）且与 DEN/IN 状态基本无关；
  差分矩阵已扣除基线，因此差分 delta 才是真实电流增量。
* 注意：`hss`/`hss diag` 打印的绝对 `raw/ext/Iout` **包含**这 ~0.5 raw 零点；
  单看绝对 Iout 会额外高估约 15mA（K0=1560 口径），只能作辅助参考；定量请用 `hss test` 差分。

### 5.3 单通道 ON 短脉冲点测（`hss diag`，avg=32，测完自动 AllOff）

| 输出 | 器件/通道 | IS 通道 | ON 时绝对 raw | pin/ext | 绝对 Iout(K1560) | 扣基线 delta | 估 Iout(K1560) | 理论 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| HSS0 | U30 ch0，1K | AN14 | 1.41 | 0.002V / 0.029V | 44.63mA | 1.41−0.52=0.89 | 28.4mA | 11.8mA |
| HSS1 | U30 ch1，500Ω | AN14 | 1.41 | 0.002V / 0.029V | 44.63mA | 1.41−0.52=0.89 | 28.4mA | 23.6mA |
| HSS2 | U31 ch0，333Ω | AN15 | 1.47 | 0.002V / 0.030V | 46.62mA | 1.47−0.55=0.92 | 29.0mA | 35.4mA |
| HSS3 | U31 ch1，250Ω | AN15 | 1.94 | 0.002V / 0.039V | 61.49mA | 1.94−0.55=1.39 | 44.0mA | 47.1mA |

说明：`hss diag` 是 avg=32 的单点短脉冲读数，受量化/噪声影响比矩阵（avg=256×3 次）大
（例如 HSS2 diag 扣基线 0.92 raw vs 矩阵 1.07~1.16 raw；HSS0 diag 0.89 vs 矩阵 0.61~0.79 raw）；
逐通道电流以 §5.1 矩阵差分范围为准。

### 5.4 待确认异常：U30 HSS0（1K）Iout 偏高约 1.6~2.2x

按负载标称与 K0=1560：

* **U30 HSS0（1K，理论 11.8mA）**：矩阵 delta 0.61~0.79 raw → Iis≈12.4~16.1µA → Iout≈19.4~25.0mA，
  为理论的 **1.6~2.2x**；diag 扣基线后 0.89 raw → 28.4mA（2.4x）。
* **U30 HSS1（500Ω，理论 23.6mA）**：delta 0.81~0.99 → 25.7~31.4mA，约 **1.09~1.33x**（偏高 10~30%）。
* **U31 HSS2（333Ω，理论 35.4mA）**：1.07~1.16 → 34.1~36.9mA（**0.96~1.04x**，吻合）。
* **U31 HSS3（250Ω，理论 47.1mA）**：1.28~1.45 → 40.5~46.0mA（**0.86~0.98x**，略低）。

已做的排查/对照：

1. **基线对照**（§5.2）：DEN=0、DEN=1 关断、DEN=0+IN=1 三种状态基线均 ~0.5 raw；
   差分已扣除基线，故不是零点/偏置没扣造成；旧 rev A 的关断基线也在 0.16~0.47 raw 量级。
2. **同片通道比例**：若 U30 两路负载确为 1K:500Ω=2:1 且同片 K 接近，HSS1/HSS0 的 delta 应≈2.0；
   实测仅约 1.15~1.33（例如最终 run 0.85/0.64≈1.33，早先 run 0.90/0.78≈1.15）。
   若 HSS1 负载 500Ω 且 K≈1560，则 HSS0 实际负载更像 ~500~600Ω（或等效并联了额外负载）；
   若 HSS0 确为 1K，则反算 K≈740（接近原理图备注 715），但这又与同片 HSS1 的 K≈1290~1400 不一致。
3. **K 非线性/器件差异**：datasheet 只规定 IOUT=50mA 时 K0=1560±15%，未给 12mA 点指标；
   低电流下 K 可能明显偏离；但 U31 在 35/47mA 与理论吻合，说明 K 在 35~50mA 接近 1560。
4. **无法远程换负载验证**：4 路负载接在 J4 外部插针（原理图页 1，HSS0/1/2/3 各占两脚到外部，板内无负载电阻），
   本 bench 无远程可控电阻/万用表，无法在 1K 通道上加/换已知负载或直接量电流来定案。

**结论/风险**：8 根 IO 与 4 路开关功能已确认 PASS；但 **HSS0（1K）电流估算 2x 偏差原因未定**，
可能是 (a) 实际外部负载与标称 1K 不符（或 HSS0 有并联通路），(b) 低电流段 K 非线性/该通道 K 偏低，
(c) 1K 负载下 IS 偏置/漏电占比大等。**在物理确认负载阻值/量流并做完多点 K 标定前，
不要将打印的 Iout 当作高精度电流结论；U30 两路尤其 HSS0 的 Iout 仅供量级参考。**
若后续拿到万用表/可换负载，建议：

* 万用表实测 HSS0..HSS3 对地阻值与 11.76V 下实际负载电流；
* 同一通道依次接 1K/500Ω/250Ω（注意功率）记录 delta，拟合各电流点 K；
* 对比 U30/U31 通道间 K 差异，确认是否存在单通道异常。

---

## 6 注意事项 / 已知问题

1. **P34.PDR1 未实现，读它会 bus-error trap 挂死 CPU**（2026-11-27 踩到）：P34 只有 pin0~5，
   `hss regs` 只读 `P34.OUT/IN/IOCR0/IOCR4/PDR0`；同理 P32/P23 只有 pin0~7，只读 PDR0；
   `P33` 只有 pin0~15，可读 PDR0/PDR1。**以后不要在 P34 上访问不存在的 SFR**。
2. **烧录+串口必须同一 flock**：2026-12-16 15:10 曾因烧完 `tc397_hss` 后锁释放、
   另一个 agent 在 9 秒后烧入 LIN 固件，导致串口看到 `hss/adc Command not Found`（日志 `revb_hss_boot.log`）。
   之后改为一次 `rb.py lock` 内完成 `build.sh download` + `hss_revb_test.py --reset-boot`，
   启动日志确认 `HSS init (rev B...` 后才进入测试，结果有效。
3. **固件 version 时间不更新**：`Version/Build` 来自 `shell_port.c` 编译时刻（本次仍显示 Nov 27），
   判断是否新固件看启动打印 `HSS init (rev B: ...)`、`hss` 首行 `HSS rev B:` 或 `hss test` 是否存在。
4. **功率与短脉冲**：11.76V 下 250Ω≈0.55W、333Ω≈0.42W（比 ~10V 估算的 0.4/0.3W 更高），
   本测试每用例 ON≈69ms、单路、间隔 AllOff；若要长时间点亮，需确认负载电阻额定功率与板/器件温升。
   禁止同时长时间点亮多路（4 路同时约 1.38W）。
5. **IS 零点与绝对读数**：关断基线约 0.5 raw（≈10mV ext）；`hss`/`hss diag` 的绝对 Iout 含零点，
   定量对比请用 `hss test` 差分；`hss test` 默认 avg=256（改 `--avg` 可 4..512），单用例 ON ≈ 5ms+avg×250µs。
6. **IS 量程/噪声**：1K 通道 11.8mA 时理论 delta 仅 ~0.37 raw；本实现用 avg=256、3 次重复和
   按负载归一化阈值来保证区分真 ON 与噪声；1K 通道实测 delta 0.61~0.79 raw，远高于 PASS 下限 0.15 raw。
7. **K0 两套数字**：datasheet 1560、原理图备注 715；rev B 的 U31 50mA 档与 1560 吻合，但 HSS0 低电流异常
   提示 715 备注/低电流非线性不能完全排除，需多点标定（见 §5.4）。
8. **P40 历史结论不变**：P40.x input-only；rev B 已不再把 P40 用于 HSS，`hss dbg` 仅作旧调试探针。
9. **git**：按要求未 commit/push；工作区其它项目的未提交改动（LIN/lwip/selftest/adc 等）未触碰。
10. **串口/日志**：`tc397/temp/` 可写（已 chown z:z）；日志文件名 `revb_hss_*.log`。

---

## 7 许可

* iLLD/Libraries：Infineon Boost Software License 1.0
* Letter-Shell：MIT
* 其余移植代码内部许可
