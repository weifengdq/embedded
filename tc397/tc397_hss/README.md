# tc397_hss — TC397XX + 双路 WSTD6020AN 高边开关（HSS0 飞线修复后，2026-11-27 实测）

> **一句话结论（2026-11-27 实测）：用户把 HSS0 的 IN0/DEN/DSEL/IN1 从只能输入的
> P40 飞线到真 GPO（P34.3 / P34.4 / P33.14 / P33.15）后，四根控制 IO 全部可用：
> `hss test` 差分矩阵 4/4 PASS（4 次重复稳定），HSS0 两路输出各带 500Ω@26V
> 负载都能开关，IS 电流检测链路同步验证（Iout≈52mA 量级，AN14 raw≈1.9）。**
> HSS1 仍接 P40.4~7（输入-only），只能监测、不能驱动（历史结论不变）。

本工程由 `tc397_adc` 拷贝而来（基线 commit `b63bea7`），在 **EVADC AN0~AN47
监测 + `adc`/`adcdbg` 命令** 之外提供 **双片稳先微 WSTD6020AN 高边开关的
`hss` Shell 命令**。其余（UART0 921600、P13.0 LED、心跳、`mcu/temp/sysinfo`）
与 adc 基线一致。

* 工具链/下载：tricore-gcc 13.4.1（`/opt/tricore-gcc`）+ TAS/DAS 8.3.0 +
  `aurix_flasher`（`/home/z/lz/tc387/ref/aurix_flasher_linux-master/linux/aurix_flasher`）
* 串口：`/dev/ttyACM0`（1a86:55d3，921600-8N1，ASCLIN0 P14.0 TX / P14.1 RX）
* 调试器：DAP MiniWiggler `058b:0043`，`aurix_flasher -id list` →
  `TC39x T9THPX (TriBoard TCXXX V3.5 TBBW842D)`
* 电源域：VDDM/VREF 接 TLF35584 VREF 5V，ANx 满量程 5V，
  `Vpin = raw × 5.0 / 4096`（12bit）；HSS 负载供电 VBAT≈25.8V（实测 `adc 10`）

---

## 0 2026-11-27 飞线改动（本次）

| HSS0 信号 | 旧引脚（不可用） | **新飞线引脚** | 引脚类型（TC397 LFBGA292） |
| --- | --- | --- | --- |
| HSS0_IN0  | P40.0 / AN24 | **P34.3**  | 普通 GPIO，O0 推挽（SLOW pad） |
| HSS0_DEN  | P40.1 / AN25 | **P34.4**  | 普通 GPIO，O0 推挽（SLOW pad） |
| HSS0_DSEL | P40.2 / AN26 | **P33.14** | 普通 GPIO，O0 推挽（FAST pad） |
| HSS0_IN1  | P40.3 / AN27 | **P33.15** | 普通 GPIO，O0 推挽（SLOW pad） |

* HSS0 两路输出各接 **500Ω 到地**，VBAT≈**26V** → 每路 Iout≈**52mA**。
* HSS1 未改线：IN0=P40.4、DEN=P40.5、DSEL=P40.6、IN1=P40.7（仍 input-only）。
* HSS0_IS → 1K 到地 → 47K+3K 分压 → **AN14**（EVADC G1CH6）；
  HSS1_IS → **AN15**（G1CH7）。

原理图（`tc397_1_ref_sch.pdf`，第 11 页 HSS 页）确认：
R247/R248/R250/R251 = 0Ω（HSS IN0/DEN/DSEL/IN1 串联），R253=1K（IS→GND），
R252=NC，U30/U31=wstd6020an；页面还标注了“P40.x 只能输入，高边开关实际不可用”。

---

## 1 原理说明

### 1.1 WSTD6020AN 主要特性（数据手册 `ref/WSTD6020ANDatasheet_A1_EN-*.pdf`）

* 双通道智能高边开关，DFN9×6-14L，AEC-Q100，RON=18mΩ/ch（Tj=25℃），
  单通道标称 9A、双通道 7A/ch，限流约 40A，工作电压 8~36V。
* 逻辑输入 3.3V/5V CMOS 兼容：`VLOW≤0.9V`、`VHIGH≥2.1V`，上限 ≤6.0V。
  本工程 GPIO 输出 3.3V，满足 VHIGH。
* 引脚：`GND(1)`、`IN0(2)`、`DEN(3)`、`IS(4)`、`DSEL(5)`、`IN1(6)`、
  `NC(7)`、`OUT1(8/9/10)`、`OUT0(12/13/14)`、`VS(EPAD=15)`。
* `IN0/IN1`：高=对应 OUT 开；`DEN`：高=IS 有效，低=IS 高阻；
  `DSEL`：低=ch0、高=ch1（DEN=1 时有效）。
* `IS`：与选中通道负载电流成比例的模拟电流，`IIS = IOUT/K`；
  板上 1K 下拉做 I-V：`Vis = IIS × 1K`。
* 真值表要点：`IN=L,DEN=L → OUT=L,IS=0`；`IN=L,DEN=H → OUT=L,IS=0`；
  `IN=H,DEN=H → OUT=H,IIS=IOUT/K`；`DEN=L → IS=Hi-Z`（与 IN 无关）。
* 诊断时序：DEN↑→有效 ≤100us；IN↑→有效 80~250us。固件统一等 3~5ms 裕量。
* 保护：欠压关断、过压钳位（~64V）、限流、丢地/丢 VS 保护、过温锁存（~175℃）。
* 未用脚：IS 不允许悬空（本板 1K 到地）；OUT 不允许对地；IN/DEN/DSEL
  不用时经 15K 到地（焊在 HSS 模块附近）。

### 1.2 历史结论：P40.x 在 TC397 LFBGA292 上是 input-only（2026-09-16）

任务书最初把 HSS 控制脚接在 P40.0~7（复用 AN24~27/32/33/36/37）。三重证据确认
这 8 个 ball 没有数字输出驱动：

1. Datasheet 引脚表：8 脚类型均为 `I`、缓冲 `S/HighZ`，复用功能全是输入
   （SENT/EVADC/CCU/EDSADC），无 `O` 行；对照 P13.0/P14.0 有 `I`+`O0` 两行。
2. User Manual Part-1 §14：`Not available for P40.x and P41.x`
   （analog input ANx overlayed with GPI）。
3. 板测：IOCR 写输出、OUT 锁存置位、PDISC 关模拟均成功，但 ball 不动
   （AN24 高低锁存同为 ~12mV raw=10）；内部上/下拉正常（排除硬短路）。

因此 HSS 开关动作必须改硬件——→ 2026-11-27 用户完成 HSS0 飞线（见 §0）。
本工程 `App/hss.c` 的引脚表随之改为“每路控制信号一个 (port,pin,outputCapable)”，
HSS0 走推挽输出、HSS1 保持输入监测。

### 1.3 负载与预期电流（本次飞线后）

每路 `HS_OUTx` 与 GND 之间接 500Ω（x=0/1 各一路），VBAT≈25.8V：

```
Iout ≈ VBAT / 500Ω = 25.8V / 500Ω ≈ 51.6mA
Iis  = Iout / K0 ≈ 51.6mA / 1560 ≈ 33µA
Vis  = Iis × 1K ≈ 33mV
AN14（47K+3K）pin = Vis × 3/50 ≈ 2.0mV -> raw ≈ 1.6~1.9
```

实测 AN14 raw≈1.84~1.88（ON），与上面一致（详见 §5）。**500Ω 上耗散
≈1.35W**，长时间点亮需要 ≥2W 电阻；本次测试均为几十 ms 短脉冲。

### 1.4 IS 读数换算（本次实测定案）

`adc` 对 G1 通道（含 AN14/15）按 47K+3K 打印 `pin` 与 `ext=pin×50/3`。
固件 `hss` 同时打印两种布线假设以避免选错：

* A) `ext = Vis`（IS 节点经 47K+3K 到 ADC）：`Iis = ext/1K`；
* B) `pin = Vis`（IS 节点直连 ADC）：`Iis = pin/1K`。

**2026-11-27 实测：A 成立**。ON 时 AN14 `pin≈2.2mV / ext≈38mV`，按 A 得
`Iis≈38µA`，与 `Iout≈52mA` 吻合（隐含 K≈1350）；按 B 只有 ~2mA，明显错误。

**K0 取值**：数据手册 50mA 档 `K0=1560 (±15%)`；板上原理图备注写 `715`
（还有 2080/2485/2560/2630），本次实测隐含 K≈1350，落在 1560±15% 内，
说明**应以数据手册 K0=1560 为准，原理图 715 备注不适用于本批器件**。
`hss` 仍同时打印 K0=1560 与 715 两列以便交叉核对。

### 1.5 固件实现（`App/hss.{h,c}` + `Shell/shell_hss.c` + `App/adc.c`）

* 引脚表（`App/hss.c`，每项 `{port,pin,outputCapable}`）：

  ```
  HSS0: IN0 P34.3  DEN P34.4  DSEL P33.14  IN1 P33.15   (outputCapable=1)
  HSS1: IN0 P40.4  DEN P40.5  DSEL P40.6   IN1 P40.7    (outputCapable=0)
  ```

* `Hss_Init()`：先写 latch=0，再把 HSS0 四脚配
  `outputPushPullGeneral` + `PadDriver_cmosAutomotiveSpeed1`（静态控制信号，
  最慢边沿、最少振铃）；HSS1 四脚 `inputNoPullDevice`（板级下拉定电平）。
  `Cpu0_Main.c` 在 `Adc_Init()` 之后调用。
* 读写均为 iLLD 薄封装（`IfxPort_setPinState` 写 OMR，`IfxPort_getPinState`
  读 IN）；`Hss_GetPinInfo()` 给 Shell 提供端口号/pin/是否可驱动，
  `Hss_IsOutputCapable()` 供打印告警。
* `Shell/shell_hss.c` 命令：
  - `hss`/`status`：映射表 + 回读 + AN14/15 平均 8 次 + 双假设 Iout；
  - `on/off/den/dsel/pin <dev> <sig> <0|1>/offall/diag`：单步控制；
  - **`hss test [avg]`**：自动差分矩阵（见 §4.2）；
  - `hss regs`：P34/P33/P40 的 OUT/IN/IOCR/PDR 转储；
  - `hss dbg [0..7]`：P40 电气 settled 探测（历史调试用）。
* `Adc_ReadAn24()`（`App/adc.c`）保留：P40.0 ball 经 EVADC G3CH0/RES0 采样，
  仅 `hss dbg` 使用。

---

## 2 目录结构与本次改动

```
tc397_hss/
├── App/hss.h / hss.c          # 新引脚表 + 输出初始化 + 薄封装 + K 换算（本次改）
├── App/adc.h / adc.c          # 沿用 adc 基线（Adc_ReadAn24 调试口）
├── Shell/shell_hss.c          # hss 命令 + test 矩阵 + regs（本次改）
├── Cpu0_Main.c                # Hss_Init 调用 + 启动打印（本次改）
├── README.md                  # 本文件（本次重写）
└── build/gcc/tc397_hss.{elf,hex,map}
```

仓库级脚本（不在本工程目录）：

* `tc397/tools/hss_io_test.py`（本次新增）——串口驱动 `hss test` 并保存日志。

---

## 3 构建与下载（Ubuntu 26.04）

```bash
cd /home/z/temp/embedded/tc397/tc397_hss
./build.sh build                        # Debug，text ~100952 字节
./build.sh download                     # 需 TAS: systemctl status tas-server（本 bench 常驻）
./build.sh reset                        # 经 flasher -read 触发复位并运行
```

TAS 验证：`/home/z/lz/tc387/ref/aurix_flasher_linux-master/linux/aurix_flasher -id list`
→ `TC39x T9THPX (TriBoard TCXXX V3.5 TBBW842D)`；
USB：DAP `058b:0043` + CH343 `1a86:55d3`（`/dev/ttyACM0`）。

---

## 4 测试方法

### 4.1 上电基线

1. 烧录复位后串口应出现：
   `HSS init (HSS0 P34.3/34.4/33.14/33.15 outputs, HSS1 P40 inputs)...`
   → `HSS ready (HSS0 fly-wire GPO, HSS1 monitor-only, try 'hss')` → `letter:/$`。
2. `hss`：应显示 HSS0 四脚为 `[GPO driven]`、HSS1 为 `[P40 input-only...]`，
   全 0，AN14 raw≈0.2~0.6（关断态零点/量化噪声）。
3. `hss regs`：HSS0 四脚 IOCR 应为推挽（PC=0x10→寄存器 nibble 0x8），
   PDR speed1；实测值见 §5.1。
4. `adc 10`：确认 VBAT（本次 25.8V）；`adc 14` 关断态 raw 0~1。

### 4.2 自动差分矩阵 `hss test [avg]`

目的：**每根控制线单独变化、其余保持不变**，用 AN14（HSS0 IS）差分判定，
避免电源/负载/K 误差干扰。用例（`avg` 为每点 ADC 平均次数，默认 32）：

| 用例 | DEN | DSEL | IN0 | IN1 | 预期 |
| --- | --- | --- | --- | --- | --- |
| A | 0 | 0 | 1 | 0 | IS Hi-Z ≈0 |
| B | 1 | 0 | 1 | 0 | ch0 带载 → AN14↑ |
| C | 1 | 0 | 0 | 0 | 无电流 ≈0 |
| D | 1 | 1 | 0 | 1 | ch1 带载 → AN14↑ |
| E | 1 | 1 | 0 | 0 | 无电流 ≈0 |
| F | 1 | 1 | 1 | 0 | mux 选 ch1（IN1=0）≈0 |

判据（AN14 raw 差分，1LSB≈1.22mV pin）：

```
DEN  = B - A    IN0 = B - C    IN1 = D - E    DSEL = B - F
PASS: delta >= 1.0 raw；MARGINAL: 0.5~1.0；FAIL: < 0.5
```

每个用例 ON 时间只有“5ms settle + avg×1ms”≈几十 ms，最后自动 `AllOff`，
对 500Ω/1.35W 负载安全（不要长时间持续点亮）。

### 4.3 一键脚本

```bash
cd /home/z/temp/embedded/tc397
python3 tools/hss_io_test.py --avg 64      # 全流程 + 日志 temp/hss_io_test_<ts>.log
python3 tools/hss_io_test.py --no-test     # 只看 version/hss/regs/adc
```

期望最后输出：`RESULT: 4/4 pins PASS`。

### 4.4 手动单步（点灯/对照）

```
hss offall
hss den 0 1          # DEN=1
hss dsel 0 0         # 选 ch0
hss on 0 0           # IN0=1 -> OUT0 带 500Ω 负载
adc 14               # 应 pin≈0.002V ext≈0.04V raw≈2
hss                  # A(ext=Vis) Iout(K0=1560)≈52~60mA
hss off 0 0
hss offall           # 收尾安全状态
```

---

## 5 实测结果（2026-11-27，Debug，text 100952，VBAT 25.84V）

### 5.1 寄存器证据（`hss regs`）

```
P34 OUT=0x00000000 IN=0x00000006
P34 IOCR0=0x80000000 IOCR4=0x00000080      # PC3 / PC4 = 0x10 = 推挽输出
P33 OUT=0x00000000 IN=0x00001431
P33 IOCR12=0x80800000                     # PC14 / PC15 = 0x10 = 推挽输出
P40 OUT=0x00000000 IN=0x0000FF0F          # HSS1 仍输入
P34 PDR0=0x22200222                       # P34.3/P34.4 pad nibble=0 -> speed1
P33 PDR0=0x22222222 PDR1=0x00222222       # P33.14/P33.15 pad nibble=0 -> speed1
```

注：TC3xx 的 IOCR 每个 PC 字段是 **5bit、在位上以 [7:3] 起、每 8bit 一个 pin**
（不是 4bit nibble），所以“值 0x10”对应 push-pull general。

### 5.2 差分矩阵（avg=64，4 次重复一致）

| 用例 | AN14 raw（4 次范围） |
| --- | --- |
| A（DEN=0，IN0=1） | 0.27 ~ 0.34 |
| B（DEN=1，IN0=1，DSEL=0） | **1.81 ~ 1.86** |
| C（DEN=1，IN0=0） | 0.16 ~ 0.27 |
| D（DEN=1，IN1=1，DSEL=1） | **1.73 ~ 1.86** |
| E（DEN=1，IN1=0） | 0.22 ~ 0.34 |
| F（DEN=1，IN0=1，DSEL=1） | 0.17 ~ 0.28 |

| 结论项 | delta（raw） | 判定 |
| --- | --- | --- |
| HSS0_DEN  P34.4 | 1.47 ~ 1.59 | **PASS** |
| HSS0_IN0  P34.3 | 1.50 ~ 1.62 | **PASS** |
| HSS0_IN1  P33.15 | 1.38 ~ 1.64 | **PASS** |
| HSS0_DSEL P33.14 | 1.38 ~ 1.69 | **PASS** |

4 次独立运行均 `SUMMARY: 4/4 HSS0 control pins PASS`，无一次 MARGINAL/FAIL。

### 5.3 单步点灯 + 电流核对（短脉冲）

```
hss offall; hss den 0 1; hss dsel 0 0; adc 14  -> raw=0, ext=0.000V
hss on 0 0; adc 14                             -> pin=0.002V ext=0.041V raw=2
hss                                            -> A(ext=Vis): Iis=0.038mA
                                                  Iout(K1560/K715)=59.51/27.28 mA
hss off 0 0; adc 14                            -> raw=1, ext=0.020V（回到零点）
```

* 由 `ext≈38mV` → `Iis≈38µA` → 按 K0=1560 得 **Iout≈59.5mA**；
  负载理论值 `25.84V/500Ω≈51.7mA`，落在 K0 ±15% 内（隐含 K≈1350）。
* 若按原理图 715 换算只有 ~27mA，与负载电流矛盾 → 确认应以 **K0=1560** 为准。
* 两路输出都验证到：ch0 由 IN0 打开（用例 B），ch1 由 IN1 打开（用例 D）。

### 5.4 结论

1. **HSS0 的四根飞线 IO（P34.3/P34.4/P33.14/P33.15）全部可用**：推挽输出配置
   成功（IOCR/PDR 证据）、对 HSS 输入控制有效（IS 差分响应）、HSS0 两路
   输出均能带 500Ω@26V 负载开关。
2. **DEN/DSEL 行为符合真值表**：DEN=0 时即使 IN0=1 也无 IS（Hi-Z）；
   DSEL 切换能选中 ch0/ch1。
3. **IS 检测链路成立且为 47K+3K（假设 A）**，K0 应用 1560（±15%），
   AN14 ON 时 raw≈1.8~1.9，与 52mA 负载一致。
4. HSS1（P40.4~7）维持历史结论：input-only，只能监测。

---

## 6 注意事项 / 已知问题

1. **P34.PDR1 未实现，读它会 bus-error trap 挂死 CPU（本次踩到）**：
   P34 只有 pin0~5，`hss regs` 最初读 `MODULE_P34.PDR1`（0xF003C244）导致
   命令打印到一半整机静默（DAP 直接读该地址也报 Read failed）。
   已改为只读 `P34.PDR0` + `P33.PDR0/PDR1`。**以后不要在 P33/P34 上
   访问不存在的 SFR**（尤其 PDR1/PDISC 等），CPU 侧访问会 trap，DAS 侧读
   只会报错，两者行为不同。
2. **500Ω 负载功率**：26V 下每路 ≈1.35W。本次全部是几十 ms 脉冲；
   若要长时间点亮，电阻必须 ≥2W，且注意 HSS/PCB 温升。
3. **K0 两套数字**：数据手册 1560、原理图备注 715；实测支持 1560。
   `hss` 同时打印两列，别被 715 那列误导。
4. **IS 量程小**：52mA 时 AN14 只有 ~1.9 raw（1LSB≈32mA 等效），
   单次读数噪声 ±1LSB，所以 `hss`/`hss test` 必须用多次平均（默认 8/32）。
   以后换更大负载（如 100Ω/260mA）信噪比会好很多。
5. **P40 input-only（历史）**：HSS1 的 IN/DEN/DSEL 仍无法驱动；
   不要再对 P40 写“输出模式”期待 ball 动作。
6. **HSS1 未验证带载**：本次只动 HSS0；HSS1 要测需同样飞线。
7. **temp/ 目录属主**：原为 root，本次已 `sudo chown -R z:z tc397/temp`，
   新日志（`temp/hss_io_test_*.log`）可写。
8. **固件 version 时间**：`Version/Build` 来自 `shell_port.c` 的编译时间，
   只改 `shell_hss.c` 不会更新；判断新固件是否烧进去看 `hss test` 是否存在。
9. **USB/串口历史坑**：bench 曾出现 hub 掉线、CH343 RX 接触不良
   （表现为“命令到了板子但 host 收不到输出”），先重插/换线再怀疑固件。
10. **git**：改动未推送（按要求）。工作区另有 LIN/lwip 的历史改动，提交时
    只 add 本工程相关文件。

---

## 7 许可

* iLLD/Libraries：Infineon Boost Software License 1.0
* Letter-Shell：MIT
* 其余移植代码内部许可
