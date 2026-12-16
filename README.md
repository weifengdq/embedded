# embedded
weifengdq's embedded

所有板子都可到闲鱼搜索用户 weifengdq , 在主页中找到购买链接, 或直接点击以下链接: 【闲鱼】https://m.tb.cn/h.jlQ3oWZ?tk=ezdg6Uovrqf 

QQ 群(`嵌入式_机器人_自动驾驶交流群`): 1040239879, 所有板子资料在群公告网盘链接中免费下载, 欢迎进群潜水, 无需发言或购买板子.

TC397 (YT8011AN_1000BASET1 + 12xCANFD + 10BASET1S + FlexRay + SD + TLF35584)，原版 Rev A 与新版 Rev B 均支持，详见 [tc397](tc397/README.md):

原版 Rev A (4 层板, FlexRay 仅 A 通道, ChipID `0xAF239793`):

![PixPin_2026-09-23_10-37-41](README.assets/PixPin_2026-09-23_10-37-41.jpg)

新版 Rev B (6 层板, FlexRay A+B, LIN×11, HSS×4, ChipID `0x8F239793`):

![TC397 Rev B 正面](tc397/README.assets/PixPin_2026-12-16_16-27-11.jpg)

![TC397 Rev B 背面](tc397/README.assets/PixPin_2026-12-16_16-25-47.jpg)

原版/新版差异、原理图（[Rev A](tc397/tc397_1_ref_sch.pdf) / [Rev B](tc397/tc397_rev_b_refsch.pdf)）与预编译自测固件 [tc397/hex/tc397_selftest.hex](tc397/hex/tc397_selftest.hex) 见 [tc397/README.md](tc397/README.md)。

TC387 (RTL8211FI 千兆以太网 + 12xCANFD):

![image-20260623112218257](README.assets/image-20260623112218257.png)

TC364 (百兆以太网 + 8xCANFD):

![image-20250924163350319](README.assets/image-20250924163350319.png)

S32K312 (6xCANFD):

![image-20260623112607407](README.assets/image-20260623112607407.png)

CYT2B95 (8xCANFD):

![image-20260623112121967](README.assets/image-20260623112121967.png)

GD32A503 (CANFD + LIN):

![image-20260623114532196](README.assets/image-20260623114532196.png)

HPM5E31 (4×CANFD + LAN8651 10BASE-T1S + YT8011AN 千兆以太网, 详见 [hpm5e31_1](hpm5e31_1/README.md)):

![hpm5e31_1 斜视图](hpm5e31_1/README.assets/hpm5e31_1-oblique.jpg)

LAN9370, 5-Port 100BASE-T1 Gigabit Ethernet Switch:

![image-20260630152255871](README.assets/image-20260630152255871.png)

TJA1103, RMII-100BASE-T1:

![image-20260623114356526](README.assets/image-20260623114356526.png)

YT8010A, RMII-100BASE-T1 (裕太微 YT8010A, 详见 [yt8010a](yt8010a/README.md)):

![yt8010a](README.assets/yt8010a-1.jpg)

LAN8651, SPI-10BASE-T1S:

![image-20260623113052528](README.assets/image-20260623113052528.png)

LAN8671, RMII-10BASE-T1S:

![image-20260623113241205](README.assets/image-20260623113241205.png)

T30HM1TS2500, 5 平台 10BASE-T1S (STM32H723 / HPM5361 / S32K312 / TC387 / RK3506), 详见 [t30hm1ts2500](t30hm1ts2500/README.md):

![PixPin_2026-11-20_18-01-53](README.assets/PixPin_2026-11-20_18-01-53.jpg)

P3T1755, I3C:

![image-20260623113145931](README.assets/image-20260623113145931.png)

TCAN4550, SPI-CANFD:

![image-20260623114154950](README.assets/image-20260623114154950.png)

MCP251863, SPI-CANFD:

![image-20260623113323208](README.assets/image-20260623113323208.png)

SJA1124, SPI-4xLIN:

![image-20260623113456205](README.assets/image-20260623113456205.png)

SlcanX (HPM5321 4路CANFD分析仪, 开放原理图方便自行开发) 标准版和隔离版, 详见 [weifengdq/SlcanX: Four-channel CANFD Analyzer](https://github.com/weifengdq/SlcanX):

![image-20251204180721207](README.assets/image-20251204180721207.png)

![image-20260106142414293](README.assets/image-20260106142414293.png)

GS_USB_X (N32H765, 8路CANFD分析仪, 开放原理图和HEX固件方便自行开发), 详见 [weifengdq/gs_usb_x](https://github.com/weifengdq/gs_usb_x:

![image-20260401132717336](README.assets/image-20260401132717336.png)







