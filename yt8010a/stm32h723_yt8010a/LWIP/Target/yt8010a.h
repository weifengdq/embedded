/**
  ******************************************************************************
  * @file    yt8010a.h
  * @brief   Motorcomm YT8010A 100BASE-T1 PHY driver (Clause22 + extended regs)
  ******************************************************************************
  * Register terminology (see YT8010A datasheet / app note):
  *  - mii_reg : IEEE 802.3 Clause 22 registers 0x00..0x1F (MDIO frame, direct)
  *  - ext_reg : 16bit "extended" registers, indirect via mii_reg 0x1E(addr)/0x1F(data)
  *  - mmd_reg : IEEE 802.3 Clause 45 MMD registers, indirect via mii_reg 0x0D/0x0E
  ******************************************************************************
  */
#ifndef YT8010A_H
#define YT8010A_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* ------------------------------ PHY address ------------------------------- */
/* PHY address = strapping[4] + 1. The minimum system board ships with 2. */
#define YT8010A_DEFAULT_ADDR          2U
#define YT8010A_BROADCAST_ADDR        0U

/* ----------------------------- MII registers ------------------------------ */
#define YT_MII_BMCR                   0x00U
#define YT_MII_BMSR                   0x01U
#define YT_MII_PHYID1                 0x02U
#define YT_MII_PHYID2                 0x03U
#define YT_MII_ANAR                   0x04U
#define YT_MII_ANLPAR                 0x05U
#define YT_MII_MMD_CTRL               0x0DU
#define YT_MII_MMD_DATA               0x0EU
#define YT_MII_ESTATUS                0x0FU
#define YT_MII_INT_MASK0              0x12U
#define YT_MII_INT_STATUS0            0x13U
#define YT_MII_INT_MASK1              0x16U
#define YT_MII_INT_STATUS1            0x17U
#define YT_MII_EXT_ADDR               0x1EU
#define YT_MII_EXT_DATA               0x1FU

/* BMCR bits */
#define YT_BMCR_RESET                 0x8000U
#define YT_BMCR_LOOPBACK              0x4000U
#define YT_BMCR_POWER_DOWN            0x0800U
#define YT_BMCR_ISOLATE               0x0400U

/* BMSR bits */
#define YT_BMSR_LINK_STATUS           0x0004U
#define YT_BMSR_JABBER                0x0002U

/* int mask0 / status0 (mii 0x12 / 0x13) */
#define YT_INT0_LINK_FAILED           (1U << 11)
#define YT_INT0_LINK_SUCCEED          (1U << 10)
#define YT_INT0_1588_MISC             (1U << 9)
#define YT_INT0_1588_RX_PTP           (1U << 8)
#define YT_INT0_1588_TX_PTP           (1U << 7)
#define YT_INT0_JABBER                (1U << 0)

/* int mask1 / status1 (mii 0x16 / 0x17) */
#define YT_INT1_LINK_STATUS_CHANGE    (1U << 7)
#define YT_INT1_LOC_RCVR_CHANGE       (1U << 6)
#define YT_INT1_REM_RCVR_CHANGE       (1U << 5)
#define YT_INT1_TRAINING_FAILED       (1U << 4)
#define YT_INT1_LPS_RECV              (1U << 3)
#define YT_INT1_WAKE_RECV             (1U << 2)
#define YT_INT1_SLEEP_FAIL            (1U << 1)

/* --------------------------- extended registers --------------------------- */
#define YT_EXT_ADDR                   0x0000U  /* bit5 en, bit4:0 broadcast addr */
#define YT_EXT_ACCESSCFG              0x0000U
#define YT_EXT_AUTO100_CTRL1          0x1000U
#define YT_EXT_SYM_ERR_CNT            0x1003U
#define YT_EXT_AUTO100_STATUS2        0x1004U
#define YT_EXT_MSE                    0x1005U
#define YT_EXT_RCVR_CNT               0x1006U
#define YT_EXT_LOW_POWER_CTRL         0x1007U
#define YT_EXT_PHY_CTRL               0x4000U
#define YT_EXT_PAD_CTRL               0x4001U
#define YT_EXT_CLK_DELAY              0x4002U
#define YT_EXT_CSD_CTRL               0x4080U
#define YT_EXT_CSD_CFG                0x4082U
#define YT_EXT_CSD_CFG2               0x4083U
#define YT_EXT_CSD_RESULT             0x4084U
#define YT_EXT_CSD_LOCATION           0x4085U
#define YT_EXT_PKT_CTRL               0x40A0U
/* ext 0x40A0 bit field (app note Table 16): bit15 Pkg_chk_en, bit14 Pkg_en_gate,
   bit13 Bp_pkg_gen, bit12 Pkg_gen_en. */
#define YT_PKT_CTRL_CHK_EN            0x8000U
#define YT_PKT_CTRL_EN_GATE           0x4000U
#define YT_PKT_CTRL_BYPASS_GEN        0x2000U
#define YT_PKT_CTRL_GEN_EN            0x1000U
#define YT_EXT_PKT_LENGTH             0x40A1U
#define YT_EXT_PKT_COUNT              0x40A2U
#define YT_EXT_PKT_MDI_GOOD_H         0x40A3U
#define YT_EXT_PKT_MDI_GOOD_L         0x40A4U
#define YT_EXT_PKT_MDI_BIG_H          0x40A5U
#define YT_EXT_PKT_MDI_BIG_L          0x40A6U
#define YT_EXT_PKT_MDI_SMALL_H        0x40A7U
#define YT_EXT_PKT_MDI_SMALL_L        0x40A8U
#define YT_EXT_PKT_MDI_CRC            0x40A9U
#define YT_EXT_PKT_MDI_CRC_BIG        0x40AAU
#define YT_EXT_PKT_MDI_CRC_SMALL      0x40ABU
#define YT_EXT_PKT_MDI_NOSFD          0x40ACU
#define YT_EXT_PKT_XMII_GOOD_H        0x40ADU
#define YT_EXT_PKT_XMII_GOOD_L        0x40AEU
#define YT_EXT_PKT_XMII_BIG_H         0x40AFU
#define YT_EXT_PKT_XMII_BIG_L         0x40B0U
#define YT_EXT_PKT_XMII_SMALL_H       0x40B1U
#define YT_EXT_PKT_XMII_SMALL_L       0x40B2U
#define YT_EXT_PKT_XMII_CRC           0x40B3U
#define YT_EXT_PKT_XMII_CRC_BIG       0x40B4U
#define YT_EXT_PKT_XMII_CRC_SMALL     0x40B5U
#define YT_EXT_PKT_XMII_NOSFD         0x40B6U

/* ext 0x1000 AUTO100 control1 */
#define YT_A100_LINK_CONTROL          (1U << 15)
#define YT_A100_TX_DISABLE            (1U << 14)
#define YT_A100_TEST_MODE_EN          (1U << 13)
#define YT_A100_TEST_MODE_SEL_SHIFT   10U
#define YT_A100_TEST_MODE_SEL_MASK    (7U << YT_A100_TEST_MODE_SEL_SHIFT)
#define YT_A100_PMA_CONFIG_MASTER     (1U << 9)   /* 0 = slave, 1 = master */
#define YT_A100_SCR_SYNC_ERR_EN       (1U << 7)
#define YT_A100_ULDATA_RLOOPBACK      (1U << 6)
#define YT_A100_SUPER_ISOLATE         (1U << 4)
#define YT_A100_POLAR_DET_EN          (1U << 3)

/* ext 0x1004 AUTO100 status2 */
#define YT_A100_LOC_RCVR_STATUS       (1U << 15)
#define YT_A100_REM_RCVR_STATUS       (1U << 14)
#define YT_A100_SCR_LOCKED            (1U << 13)
#define YT_A100_POLARITY_INV          (1U << 12)
#define YT_A100_INTERLEAVE_DETECT     (1U << 11)
#define YT_A100_LINKFAIL_CNT_SHIFT    6U
#define YT_A100_LINKFAIL_CNT_MASK     (0x1FU << YT_A100_LINKFAIL_CNT_SHIFT)
#define YT_A100_SSD_ERR               (1U << 5)
#define YT_A100_ESD_ERR               (1U << 4)
#define YT_A100_RECEIVE_ERR           (1U << 3)
#define YT_A100_TRANSMIT_ERR          (1U << 2)
#define YT_A100_SCR_LOCKED_ERR        (1U << 1)
#define YT_A100_SYM_ERR               (1U << 0)

/* ext 0x1007 low power control */
#define YT_LP_LOC_WAKE_REQ            (1U << 15)
#define YT_LP_LOC_SLEEP_REQ           (1U << 14)
#define YT_LP_LOC_SLEEP_ABORT         (1U << 13)
#define YT_LP_SLEEP_MODE_EN           (1U << 12)
#define YT_LP_EN_SLEEP_CAP            (1U << 11)
#define YT_LP_BYPASS_POWER_CTRL       (1U << 10)

/* ext 0x4000 extended combo control1 */
#define YT_COMBO_MII_MODE_SHIFT       13U
#define YT_COMBO_MII_MODE_MASK        (7U << YT_COMBO_MII_MODE_SHIFT)
#define YT_COMBO_MII_MODE_MII         (0U << YT_COMBO_MII_MODE_SHIFT)
#define YT_COMBO_MII_MODE_RMII1       (2U << YT_COMBO_MII_MODE_SHIFT) /* refclk in  */
#define YT_COMBO_MII_MODE_RMII2       (1U << YT_COMBO_MII_MODE_SHIFT) /* refclk out */
#define YT_COMBO_MII_MODE_RGMII       (6U << YT_COMBO_MII_MODE_SHIFT)
#define YT_COMBO_MII_MODE_REMII       (4U << YT_COMBO_MII_MODE_SHIFT)
#define YT_COMBO_EXT_LOOPBACK         (1U << 12)
#define YT_COMBO_REMOTE_LOOPBACK      (1U << 11)
#define YT_COMBO_JUMBO_EN             (1U << 5)

/* ext 0x4001 pad control */
#define YT_PAD_INT_LED_SEL            (1U << 14)  /* 0 = LED, 1 = nINT */
#define YT_PAD_INT_N_LED_DR_SHIFT     6U
#define YT_PAD_XMII_DR_SHIFT          4U
#define YT_PAD_MDIO_DR_SHIFT          2U

/* ext 0x4002 clock delay control */
#define YT_CLKDLY_MII_RXC_SHIFT       12U
#define YT_CLKDLY_MII_TXC_SHIFT       8U
#define YT_CLKDLY_RGMII_RXC_SHIFT     4U
#define YT_CLKDLY_RGMII_TXC_SHIFT     0U

/* CSD (cable status diagnostics) results, ext 0x4084[1:0] */
#define YT_CSD_RESULT_MASK            0x0003U
#define YT_CSD_RESULT_NORMAL          0x0000U
#define YT_CSD_RESULT_SHORT           0x0002U
#define YT_CSD_RESULT_OPEN            0x0003U

/* ------------------------------- API types -------------------------------- */
typedef struct
{
  int32_t (*ReadReg)(uint32_t dev_addr, uint32_t reg_addr, uint32_t *value);
  int32_t (*WriteReg)(uint32_t dev_addr, uint32_t reg_addr, uint32_t value);
  void    (*DelayMs)(uint32_t ms);
  void    (*ResetPin)(uint32_t level); /* 0 = assert reset (low), 1 = release */
} yt8010a_io_t;

typedef struct
{
  uint32_t DevAddr;
  uint32_t PhyId1;
  uint32_t PhyId2;
  uint32_t IsInitialized;
} yt8010a_t;

/* Diagnostics snapshot used by the shell and by the link monitor. */
typedef struct
{
  uint32_t bmsr;
  uint32_t bmcr;
  uint32_t ext_ctrl1;
  uint32_t status2;
  uint32_t mse_raw;
  uint32_t sqi_x10;      /* SNR*10 (average of N samples) */
  uint32_t sym_err_cnt;
  uint32_t linkfail_cnt;
  uint32_t loc_rcvr_cnt;
  uint32_t rem_rcvr_cnt;
  uint32_t combo;
  uint32_t pad;
  uint32_t clk_delay;
  uint32_t low_power_ctrl;
} yt8010a_diag_t;

typedef struct
{
  uint32_t master;            /* 0 = slave, 1 = master */
  uint32_t link_up;
  uint32_t loc_rcvr_status;
  uint32_t rem_rcvr_status;
  uint32_t scrambler_locked;
  uint32_t polarity_inverted;
  uint32_t interleave_detected;
} yt8010a_link_t;

/* ------------------------------- functions -------------------------------- */
int32_t yt8010a_bind(const yt8010a_io_t *io);
yt8010a_t *yt8010a_object(void);

/* register access */
int32_t yt8010a_mii_read(uint16_t reg, uint16_t *value);
int32_t yt8010a_mii_write(uint16_t reg, uint16_t value);
int32_t yt8010a_ext_read(uint16_t reg, uint16_t *value);
int32_t yt8010a_ext_write(uint16_t reg, uint16_t value);
int32_t yt8010a_ext_modify(uint16_t reg, uint16_t clear_mask, uint16_t set_mask);
int32_t yt8010a_mmd_read(uint8_t devad, uint16_t reg, uint16_t *value);
int32_t yt8010a_mmd_write(uint8_t devad, uint16_t reg, uint16_t value);

/* lifecycle */
int32_t yt8010a_hw_reset(void);
int32_t yt8010a_soft_reset(void);
int32_t yt8010a_probe(uint32_t dev_addr);
int32_t yt8010a_apply_vendor_init(void);
int32_t yt8010a_init(uint32_t dev_addr);

/* configuration */
int32_t yt8010a_set_master(uint32_t master);
int32_t yt8010a_set_mii_mode(uint32_t mode);
int32_t yt8010a_set_polarity_detect(uint32_t enable);
int32_t yt8010a_set_int_pin(uint32_t interrupt_mode);
int32_t yt8010a_set_irq_masks(uint16_t mask0, uint16_t mask1);

/* status */
int32_t yt8010a_get_link(yt8010a_link_t *link);
int32_t yt8010a_read_diag(yt8010a_diag_t *diag);
int32_t yt8010a_sqi(uint32_t samples, uint32_t *sqi, uint32_t *snr_x10, uint32_t *mse_avg);

/* diagnostics / test */
int32_t yt8010a_cable_diag(uint32_t *result, uint32_t *location_cm, uint16_t *raw_ctrl);
int32_t yt8010a_loopback_off(void);
int32_t yt8010a_loopback_internal(uint32_t enable);
int32_t yt8010a_loopback_external(uint32_t enable);
int32_t yt8010a_loopback_remote(uint32_t enable);

int32_t yt8010a_pktgen_start(uint16_t length, uint16_t count);
int32_t yt8010a_pktgen_stop(void);
int32_t yt8010a_pktgen_busy(uint32_t *busy);
int32_t yt8010a_pkt_checker_enable(uint32_t enable);
int32_t yt8010a_pkt_checker_read(uint32_t *mdi_good, uint32_t *mdi_big, uint32_t *mdi_small,
                                 uint32_t *mdi_crc, uint32_t *mdi_crc_big, uint32_t *mdi_crc_small,
                                 uint32_t *mdi_nosfd, uint32_t *xmii_good, uint32_t *xmii_big,
                                 uint32_t *xmii_small, uint32_t *xmii_crc, uint32_t *xmii_crc_big,
                                 uint32_t *xmii_crc_small, uint32_t *xmii_nosfd);

/* helper */
const char *yt8010a_mii_mode_name(uint32_t combo_reg);
const char *yt8010a_csd_result_name(uint32_t result);

#ifdef __cplusplus
}
#endif
#endif /* YT8010A_H */