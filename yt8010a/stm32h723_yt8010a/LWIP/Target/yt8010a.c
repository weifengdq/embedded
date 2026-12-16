/**
  ******************************************************************************
  * @file    yt8010a.c
  * @brief   Motorcomm YT8010A 100BASE-T1 PHY driver
  ******************************************************************************
  * All register semantics follow the YT8010A datasheet Rev1.10 and the
  * "YT8010A 应用说明 V1.3" (app note).  The vendor initialization sequence of
  * app note chapter 3 is applied by yt8010a_apply_vendor_init().
  ******************************************************************************
  */
#include "yt8010a.h"

#include <math.h>
#include <string.h>

#define YT_RESET_LOW_MS       2U
#define YT_RESET_SETTLE_MS    20U
#define YT_INIT_DELAY_MS      12U
#define YT_SOFT_RESET_POLL    100U

static yt8010a_io_t g_io;
static yt8010a_t g_phy;
static uint8_t g_bound;

static int32_t yt_delay(uint32_t ms)
{
  if ((g_bound != 0U) && (g_io.DelayMs != NULL))
  {
    g_io.DelayMs(ms);
    return 0;
  }
  return -1;
}

int32_t yt8010a_bind(const yt8010a_io_t *io)
{
  if ((io == NULL) || (io->ReadReg == NULL) || (io->WriteReg == NULL))
  {
    return -1;
  }

  g_io = *io;
  g_bound = 1U;
  return 0;
}

yt8010a_t *yt8010a_object(void)
{
  return &g_phy;
}

/* --------------------------- register access ------------------------------ */
int32_t yt8010a_mii_read(uint16_t reg, uint16_t *value)
{
  uint32_t tmp = 0U;

  if ((g_bound == 0U) || (value == NULL))
  {
    return -1;
  }

  if (g_io.ReadReg(g_phy.DevAddr, (uint32_t)reg, &tmp) != 0)
  {
    return -1;
  }

  *value = (uint16_t)tmp;
  return 0;
}

int32_t yt8010a_mii_write(uint16_t reg, uint16_t value)
{
  if (g_bound == 0U)
  {
    return -1;
  }

  return g_io.WriteReg(g_phy.DevAddr, (uint32_t)reg, (uint32_t)value);
}

int32_t yt8010a_ext_read(uint16_t reg, uint16_t *value)
{
  if ((value == NULL) || (yt8010a_mii_write(YT_MII_EXT_ADDR, reg) != 0))
  {
    return -1;
  }

  return yt8010a_mii_read(YT_MII_EXT_DATA, value);
}

int32_t yt8010a_ext_write(uint16_t reg, uint16_t value)
{
  if (yt8010a_mii_write(YT_MII_EXT_ADDR, reg) != 0)
  {
    return -1;
  }

  return yt8010a_mii_write(YT_MII_EXT_DATA, value);
}

int32_t yt8010a_ext_modify(uint16_t reg, uint16_t clear_mask, uint16_t set_mask)
{
  uint16_t value;

  if (yt8010a_ext_read(reg, &value) != 0)
  {
    return -1;
  }

  value = (uint16_t)((value & (uint16_t)~clear_mask) | set_mask);
  return yt8010a_ext_write(reg, value);
}

int32_t yt8010a_mmd_read(uint8_t devad, uint16_t reg, uint16_t *value)
{
  if (value == NULL)
  {
    return -1;
  }

  if ((yt8010a_mii_write(YT_MII_MMD_CTRL, devad) != 0) ||
      (yt8010a_mii_write(YT_MII_MMD_DATA, reg) != 0) ||
      (yt8010a_mii_write(YT_MII_MMD_CTRL, (uint16_t)(0x4000U | devad)) != 0))
  {
    return -1;
  }

  return yt8010a_mii_read(YT_MII_MMD_DATA, value);
}

int32_t yt8010a_mmd_write(uint8_t devad, uint16_t reg, uint16_t value)
{
  if ((yt8010a_mii_write(YT_MII_MMD_CTRL, devad) != 0) ||
      (yt8010a_mii_write(YT_MII_MMD_DATA, reg) != 0) ||
      (yt8010a_mii_write(YT_MII_MMD_CTRL, (uint16_t)(0x4000U | devad)) != 0))
  {
    return -1;
  }

  return yt8010a_mii_write(YT_MII_MMD_DATA, value);
}

/* ------------------------------- lifecycle -------------------------------- */
int32_t yt8010a_hw_reset(void)
{
  if ((g_bound == 0U) || (g_io.ResetPin == NULL))
  {
    return -1;
  }

  g_io.ResetPin(0U);              /* assert RESET_N (active low) */
  (void)yt_delay(YT_RESET_LOW_MS);
  g_io.ResetPin(1U);              /* release */
  (void)yt_delay(YT_RESET_SETTLE_MS);
  return 0;
}

int32_t yt8010a_soft_reset(void)
{
  uint16_t bmcr = 0U;
  uint32_t waited = 0U;

  if (yt8010a_mii_write(YT_MII_BMCR, YT_BMCR_RESET) != 0)
  {
    return -1;
  }

  do
  {
    (void)yt_delay(2U);
    waited += 2U;
    if (yt8010a_mii_read(YT_MII_BMCR, &bmcr) != 0)
    {
      return -1;
    }
  } while (((bmcr & YT_BMCR_RESET) != 0U) && (waited < YT_SOFT_RESET_POLL));

  return ((bmcr & YT_BMCR_RESET) == 0U) ? 0 : -1;
}

int32_t yt8010a_probe(uint32_t dev_addr)
{
  uint16_t id1 = 0U;
  uint16_t id2 = 0U;

  g_phy.DevAddr = dev_addr;

  if ((yt8010a_mii_read(YT_MII_PHYID1, &id1) != 0) ||
      (yt8010a_mii_read(YT_MII_PHYID2, &id2) != 0))
  {
    return -1;
  }

  if ((id1 == 0xFFFFU) || (id1 == 0x0000U && id2 == 0x0000U))
  {
    return -1;                     /* nobody answers on the MDIO bus */
  }

  g_phy.PhyId1 = id1;
  g_phy.PhyId2 = id2;
  return 0;
}

/*
 * Vendor initialization sequence -- app note "3 初始化配置" (V1.3 2026-03-03).
 * Must run at least 10 ms after RESET_N release.  It ends with a software
 * reset, as recommended by the vendor.
 */
int32_t yt8010a_apply_vendor_init(void)
{
  static const struct
  {
    uint16_t reg;
    uint16_t value;
  } seq[] =
  {
    { 0x1023U, 0xFC00U },   /* optimized link-up time                    */
    { 0x101DU, 0x12C0U },   /* optimized SQI threshold                  */
    { 0x101EU, 0x1900U },   /* optimized SQI threshold                  */
    { 0x101FU, 0x12C0U },   /* optimized SQI threshold                  */
    { 0x4083U, 0x4327U },   /* optimized CSD / cable diagnostic         */
    { 0x4082U, 0x0C20U },   /* optimized CSD / cable diagnostic         */
    { 0x1017U, 0x0004U },   /* optimized training for link              */
    { 0x1027U, 0xFFD4U },
    { 0x1026U, 0x1B58U },
    { 0x101EU, 0x0B40U },
    { 0x1019U, 0xFFD4U },
    { 0x1014U, 0x1115U },
    { 0x1038U, 0x01A0U },
  };
  uint32_t i;

  /* 0x1000[7] = 0 : scrambler sync error counting off */
  if (yt8010a_ext_modify(YT_EXT_AUTO100_CTRL1, YT_A100_SCR_SYNC_ERR_EN, 0U) != 0)
  {
    return -1;
  }

  for (i = 0U; i < (uint32_t)(sizeof(seq) / sizeof(seq[0])); ++i)
  {
    if (yt8010a_ext_write(seq[i].reg, seq[i].value) != 0)
    {
      return -1;
    }
  }

  return yt8010a_soft_reset();
}

int32_t yt8010a_init(uint32_t dev_addr)
{
  uint32_t i;

  g_phy.IsInitialized = 0U;
  g_phy.DevAddr = dev_addr;

  if (yt8010a_hw_reset() != 0)
  {
    return -1;
  }

  /* RESET_N must be stable for >= 10 ms before any MDIO access. */
  (void)yt_delay(YT_INIT_DELAY_MS);

  for (i = 0U; i < 3U; ++i)
  {
    if (yt8010a_probe(dev_addr) == 0)
    {
      break;
    }
    (void)yt_delay(5U);
  }

  if (i >= 3U)
  {
    return -1;
  }

  if (yt8010a_apply_vendor_init() != 0)
  {
    return -1;
  }

  (void)yt_delay(2U);

  g_phy.IsInitialized = 1U;
  return 0;
}

/* ------------------------------ configuration ----------------------------- */
int32_t yt8010a_set_master(uint32_t master)
{
  return yt8010a_ext_modify(YT_EXT_AUTO100_CTRL1, YT_A100_PMA_CONFIG_MASTER,
                            (master != 0U) ? YT_A100_PMA_CONFIG_MASTER : 0U);
}

int32_t yt8010a_set_mii_mode(uint32_t mode)
{
  if (yt8010a_ext_modify(YT_EXT_PHY_CTRL, YT_COMBO_MII_MODE_MASK, mode) != 0)
  {
    return -1;
  }

  return yt8010a_soft_reset();
}

int32_t yt8010a_set_polarity_detect(uint32_t enable)
{
  return yt8010a_ext_modify(YT_EXT_AUTO100_CTRL1, YT_A100_POLAR_DET_EN,
                            (enable != 0U) ? YT_A100_POLAR_DET_EN : 0U);
}

int32_t yt8010a_set_int_pin(uint32_t interrupt_mode)
{
  return yt8010a_ext_modify(YT_EXT_PAD_CTRL, YT_PAD_INT_LED_SEL,
                            (interrupt_mode != 0U) ? YT_PAD_INT_LED_SEL : 0U);
}

int32_t yt8010a_set_irq_masks(uint16_t mask0, uint16_t mask1)
{
  if ((yt8010a_mii_write(YT_MII_INT_MASK0, mask0) != 0) ||
      (yt8010a_mii_write(YT_MII_INT_MASK1, mask1) != 0))
  {
    return -1;
  }

  /* Reading the status registers clears any pending latched event. */
  {
    uint16_t dummy = 0U;
    (void)yt8010a_mii_read(YT_MII_INT_STATUS0, &dummy);
    (void)yt8010a_mii_read(YT_MII_INT_STATUS1, &dummy);
  }

  return 0;
}

/* --------------------------------- status --------------------------------- */
int32_t yt8010a_get_link(yt8010a_link_t *link)
{
  uint16_t bmsr_a = 0U;
  uint16_t bmsr_b = 0U;
  uint16_t status2 = 0U;
  uint16_t ctrl1 = 0U;

  if ((link == NULL) || (g_phy.IsInitialized == 0U))
  {
    return -1;
  }

  /* BMSR link status is latch-low: read twice to get the current state. */
  if ((yt8010a_mii_read(YT_MII_BMSR, &bmsr_a) != 0) ||
      (yt8010a_mii_read(YT_MII_BMSR, &bmsr_b) != 0) ||
      (yt8010a_ext_read(YT_EXT_AUTO100_STATUS2, &status2) != 0) ||
      (yt8010a_ext_read(YT_EXT_AUTO100_CTRL1, &ctrl1) != 0))
  {
    return -1;
  }

  memset(link, 0, sizeof(*link));
  link->master = ((ctrl1 & YT_A100_PMA_CONFIG_MASTER) != 0U) ? 1U : 0U;
  link->link_up = ((bmsr_b & YT_BMSR_LINK_STATUS) != 0U) ? 1U : 0U;
  link->loc_rcvr_status = ((status2 & YT_A100_LOC_RCVR_STATUS) != 0U) ? 1U : 0U;
  link->rem_rcvr_status = ((status2 & YT_A100_REM_RCVR_STATUS) != 0U) ? 1U : 0U;
  link->scrambler_locked = ((status2 & YT_A100_SCR_LOCKED) != 0U) ? 1U : 0U;
  link->polarity_inverted = ((status2 & YT_A100_POLARITY_INV) != 0U) ? 1U : 0U;
  link->interleave_detected = ((status2 & YT_A100_INTERLEAVE_DETECT) != 0U) ? 1U : 0U;
  return 0;
}

int32_t yt8010a_read_diag(yt8010a_diag_t *diag)
{
  uint16_t v = 0U;
  uint16_t status2 = 0U;

  if ((diag == NULL) || (g_phy.IsInitialized == 0U))
  {
    return -1;
  }

  memset(diag, 0, sizeof(*diag));

  (void)yt8010a_mii_read(YT_MII_BMSR, &v);
  diag->bmsr = v;
  (void)yt8010a_mii_read(YT_MII_BMCR, &v);
  diag->bmcr = v;
  (void)yt8010a_ext_read(YT_EXT_AUTO100_CTRL1, &v);
  diag->ext_ctrl1 = v;
  if (yt8010a_ext_read(YT_EXT_AUTO100_STATUS2, &status2) == 0)
  {
    diag->status2 = status2;
    diag->linkfail_cnt = (status2 & YT_A100_LINKFAIL_CNT_MASK) >> YT_A100_LINKFAIL_CNT_SHIFT;
  }
  (void)yt8010a_ext_read(YT_EXT_SYM_ERR_CNT, &v);
  diag->sym_err_cnt = v;
  (void)yt8010a_ext_read(YT_EXT_MSE, &v);
  diag->mse_raw = v & 0x7FFFU;
  (void)yt8010a_ext_read(YT_EXT_RCVR_CNT, &v);
  diag->loc_rcvr_cnt = (uint32_t)(v >> 8);
  diag->rem_rcvr_cnt = (uint32_t)(v & 0xFFU);
  (void)yt8010a_ext_read(YT_EXT_PHY_CTRL, &v);
  diag->combo = v;
  (void)yt8010a_ext_read(YT_EXT_PAD_CTRL, &v);
  diag->pad = v;
  (void)yt8010a_ext_read(YT_EXT_CLK_DELAY, &v);
  diag->clk_delay = v;
  (void)yt8010a_ext_read(YT_EXT_LOW_POWER_CTRL, &v);
  diag->low_power_ctrl = v;
  return 0;
}

int32_t yt8010a_sqi(uint32_t samples, uint32_t *sqi, uint32_t *snr_x10, uint32_t *mse_avg)
{
  uint32_t i;
  uint32_t sum = 0U;
  uint32_t count = (samples == 0U) ? 1U : samples;
  uint16_t v = 0U;
  uint32_t mse;
  uint32_t level;

  if ((sqi == NULL) || (g_phy.IsInitialized == 0U))
  {
    return -1;
  }

  if (count > 512U)
  {
    count = 512U;
  }

  for (i = 0U; i < count; ++i)
  {
    if (yt8010a_ext_read(YT_EXT_MSE, &v) != 0)
    {
      return -1;
    }
    sum += (uint32_t)(v & 0x7FFFU);
  }

  mse = sum / count;
  if (mse_avg != NULL)
  {
    *mse_avg = mse;
  }

  /* SQI from MSE thresholds (app note Table 41). */
  if (mse > 0xADU)
  {
    level = 0U;
  }
  else if (mse > 0x89U)
  {
    level = 1U;
  }
  else if (mse > 0x6DU)
  {
    level = 2U;
  }
  else if (mse > 0x56U)
  {
    level = 3U;
  }
  else if (mse > 0x44U)
  {
    level = 4U;
  }
  else if (mse > 0x36U)
  {
    level = 5U;
  }
  else if (mse > 0x2BU)
  {
    level = 6U;
  }
  else
  {
    level = 7U;
  }

  *sqi = level;

  if (snr_x10 != NULL)
  {
    if (mse == 0U)
    {
      *snr_x10 = 999U;
    }
    else
    {
      float snr = 10.0f * log10f(32768.0f / (3.0f * (float)mse));
      *snr_x10 = (uint32_t)(snr * 10.0f);
    }
  }

  return 0;
}

/* ------------------------------- diagnostics ------------------------------ */
int32_t yt8010a_cable_diag(uint32_t *result, uint32_t *location_cm, uint16_t *raw_ctrl)
{
  uint16_t ctrl = 0U;
  uint16_t res = 0U;
  uint16_t loc = 0U;
  uint32_t waited = 0U;

  if (g_phy.IsInitialized == 0U)
  {
    return -1;
  }

  /* Cable diagnostics sequence of app note 7.1.3.  The link partner must not
     transmit while the test runs (slave side is silent). */
  if ((yt8010a_ext_write(YT_EXT_CSD_CFG2, 0x4327U) != 0) ||
      (yt8010a_ext_write(YT_EXT_CSD_CFG, 0x0C20U) != 0) ||
      (yt8010a_ext_write(YT_EXT_CSD_CTRL, 0x40CBU) != 0))
  {
    return -1;
  }

  do
  {
    (void)yt_delay(2U);
    waited += 2U;
    if (yt8010a_ext_read(YT_EXT_CSD_CTRL, &ctrl) != 0)
    {
      return -1;
    }
  } while (((ctrl & 0x0001U) != 0U) && (waited < 1000U));

  if (raw_ctrl != NULL)
  {
    *raw_ctrl = ctrl;
  }

  if (yt8010a_ext_read(YT_EXT_CSD_RESULT, &res) != 0)
  {
    return -1;
  }

  if (yt8010a_ext_read(YT_EXT_CSD_LOCATION, &loc) != 0)
  {
    return -1;
  }

  if (result != NULL)
  {
    *result = (uint32_t)(res & YT_CSD_RESULT_MASK);
  }

  if (location_cm != NULL)
  {
    *location_cm = (uint32_t)(loc & 0x7FFFU);
  }

  /* Leave CSD mode again.  When the far end keeps transmitting the test never
     completes and the PHY would otherwise stay in CSD mode with a dead data
     path, so always clear the control register and soft reset the PHY. */
  (void)yt8010a_ext_write(YT_EXT_CSD_CTRL, 0x0000U);
  (void)yt8010a_soft_reset();
  (void)yt_delay(20U);

  return ((ctrl & 0x0001U) == 0U) ? 0 : -2;
}

int32_t yt8010a_loopback_off(void)
{
  if ((yt8010a_ext_modify(YT_EXT_PHY_CTRL,
                          YT_COMBO_EXT_LOOPBACK | YT_COMBO_REMOTE_LOOPBACK,
                          0U) != 0))
  {
    return -1;
  }

  return yt8010a_mii_write(YT_MII_BMCR, 0x0000U);
}

int32_t yt8010a_loopback_internal(uint32_t enable)
{
  uint16_t bmcr = 0U;

  if (yt8010a_mii_read(YT_MII_BMCR, &bmcr) != 0)
  {
    return -1;
  }

  bmcr = (uint16_t)((bmcr & (uint16_t)~YT_BMCR_LOOPBACK) |
                    ((enable != 0U) ? YT_BMCR_LOOPBACK : 0U));
  if (yt8010a_mii_write(YT_MII_BMCR, bmcr) != 0)
  {
    return -1;
  }

  /* The digital PCS loopback path needs a moment to take effect. */
  (void)yt_delay(100U);
  return 0;
}

int32_t yt8010a_loopback_external(uint32_t enable)
{
  /* External loopback requires master mode (app note 5.4.2). */
  if (yt8010a_set_master(1U) != 0)
  {
    return -1;
  }

  if (yt8010a_ext_modify(YT_EXT_PHY_CTRL, YT_COMBO_EXT_LOOPBACK,
                         (enable != 0U) ? YT_COMBO_EXT_LOOPBACK : 0U) != 0)
  {
    return -1;
  }

  (void)yt_delay(100U);
  return 0;
}

int32_t yt8010a_loopback_remote(uint32_t enable)
{
  if (yt8010a_ext_modify(YT_EXT_PHY_CTRL, YT_COMBO_REMOTE_LOOPBACK,
                         (enable != 0U) ? YT_COMBO_REMOTE_LOOPBACK : 0U) != 0)
  {
    return -1;
  }

  (void)yt_delay(100U);
  return 0;
}

/* --------------------------- packet generator ----------------------------- */
int32_t yt8010a_pktgen_start(uint16_t length, uint16_t count)
{
  if ((yt8010a_ext_write(YT_EXT_PKT_LENGTH, (length == 0U) ? 0x40U : length) != 0) ||
      (yt8010a_ext_write(YT_EXT_PKT_COUNT, count) != 0))
  {
    return -1;
  }

  /* Generator in the data path: bypass=0 (bit13), gate released (bit14), then
     enable (bit12).  The checker enable bit (bit15) is left untouched so that
     the generator and the checker can be used together. */
  if (yt8010a_ext_modify(YT_EXT_PKT_CTRL,
                         YT_PKT_CTRL_BYPASS_GEN | YT_PKT_CTRL_EN_GATE,
                         0U) != 0)
  {
    return -1;
  }

  return yt8010a_ext_modify(YT_EXT_PKT_CTRL, 0U, YT_PKT_CTRL_GEN_EN);
}

int32_t yt8010a_pktgen_stop(void)
{
  /* Stop generating and put the generator back into bypass so the normal
     MAC<->MDI data path is restored (app note 5.7.1 step 5: 0x40a0[15:13]=3'b011). */
  return yt8010a_ext_modify(YT_EXT_PKT_CTRL, YT_PKT_CTRL_GEN_EN,
                            YT_PKT_CTRL_BYPASS_GEN | YT_PKT_CTRL_EN_GATE);
}

int32_t yt8010a_pktgen_busy(uint32_t *busy)
{
  uint16_t ctrl = 0U;

  if ((busy == NULL) || (yt8010a_ext_read(YT_EXT_PKT_CTRL, &ctrl) != 0))
  {
    return -1;
  }

  *busy = ((ctrl & YT_PKT_CTRL_GEN_EN) != 0U) ? 1U : 0U;
  return 0;
}

int32_t yt8010a_pkt_checker_enable(uint32_t enable)
{
  if (enable != 0U)
  {
    /* app note 5.7.2: 0x40a0[15:14] = 2'b10 */
    (void)yt8010a_ext_modify(YT_EXT_PKT_CTRL, YT_PKT_CTRL_EN_GATE, 0U);
    return yt8010a_ext_modify(YT_EXT_PKT_CTRL, 0U, YT_PKT_CTRL_CHK_EN);
  }

  /* app note: 0x40a0[15:14] = 2'b01 restores the idle state. */
  return yt8010a_ext_modify(YT_EXT_PKT_CTRL, YT_PKT_CTRL_CHK_EN,
                            YT_PKT_CTRL_EN_GATE);
}

static uint32_t yt_ext_u32(uint16_t reg_high, uint16_t reg_low)
{
  uint16_t high = 0U;
  uint16_t low = 0U;

  if ((yt8010a_ext_read(reg_high, &high) != 0) ||
      (yt8010a_ext_read(reg_low, &low) != 0))
  {
    return 0xFFFFFFFFU;
  }

  return ((uint32_t)high << 16) | (uint32_t)low;
}

static uint32_t yt_ext_u16(uint16_t reg)
{
  uint16_t v = 0U;

  if (yt8010a_ext_read(reg, &v) != 0)
  {
    return 0xFFFFFFFFU;
  }

  return (uint32_t)v;
}

int32_t yt8010a_pkt_checker_read(uint32_t *mdi_good, uint32_t *mdi_big, uint32_t *mdi_small,
                                 uint32_t *mdi_crc, uint32_t *mdi_crc_big, uint32_t *mdi_crc_small,
                                 uint32_t *mdi_nosfd, uint32_t *xmii_good, uint32_t *xmii_big,
                                 uint32_t *xmii_small, uint32_t *xmii_crc, uint32_t *xmii_crc_big,
                                 uint32_t *xmii_crc_small, uint32_t *xmii_nosfd)
{
  if (mdi_good != NULL)     { *mdi_good = yt_ext_u32(YT_EXT_PKT_MDI_GOOD_H, YT_EXT_PKT_MDI_GOOD_L); }
  if (mdi_big != NULL)      { *mdi_big = yt_ext_u32(YT_EXT_PKT_MDI_BIG_H, YT_EXT_PKT_MDI_BIG_L); }
  if (mdi_small != NULL)    { *mdi_small = yt_ext_u32(YT_EXT_PKT_MDI_SMALL_H, YT_EXT_PKT_MDI_SMALL_L); }
  if (mdi_crc != NULL)      { *mdi_crc = yt_ext_u16(YT_EXT_PKT_MDI_CRC); }
  if (mdi_crc_big != NULL)  { *mdi_crc_big = yt_ext_u16(YT_EXT_PKT_MDI_CRC_BIG); }
  if (mdi_crc_small != NULL){ *mdi_crc_small = yt_ext_u16(YT_EXT_PKT_MDI_CRC_SMALL); }
  if (mdi_nosfd != NULL)    { *mdi_nosfd = yt_ext_u16(YT_EXT_PKT_MDI_NOSFD); }
  if (xmii_good != NULL)    { *xmii_good = yt_ext_u32(YT_EXT_PKT_XMII_GOOD_H, YT_EXT_PKT_XMII_GOOD_L); }
  if (xmii_big != NULL)     { *xmii_big = yt_ext_u32(YT_EXT_PKT_XMII_BIG_H, YT_EXT_PKT_XMII_BIG_L); }
  if (xmii_small != NULL)   { *xmii_small = yt_ext_u32(YT_EXT_PKT_XMII_SMALL_H, YT_EXT_PKT_XMII_SMALL_L); }
  if (xmii_crc != NULL)     { *xmii_crc = yt_ext_u16(YT_EXT_PKT_XMII_CRC); }
  if (xmii_crc_big != NULL) { *xmii_crc_big = yt_ext_u16(YT_EXT_PKT_XMII_CRC_BIG); }
  if (xmii_crc_small != NULL){ *xmii_crc_small = yt_ext_u16(YT_EXT_PKT_XMII_CRC_SMALL); }
  if (xmii_nosfd != NULL)   { *xmii_nosfd = yt_ext_u16(YT_EXT_PKT_XMII_NOSFD); }
  return 0;
}

/* --------------------------------- helpers -------------------------------- */
const char *yt8010a_mii_mode_name(uint32_t combo_reg)
{
  switch (combo_reg & YT_COMBO_MII_MODE_MASK)
  {
    case YT_COMBO_MII_MODE_MII:   return "MII";
    case YT_COMBO_MII_MODE_RMII1: return "RMII1(refclk-in)";
    case YT_COMBO_MII_MODE_RMII2: return "RMII2(refclk-out)";
    case YT_COMBO_MII_MODE_RGMII: return "RGMII";
    case YT_COMBO_MII_MODE_REMII: return "REMII";
    default:                      return "reserved";
  }
}

const char *yt8010a_csd_result_name(uint32_t result)
{
  switch (result & YT_CSD_RESULT_MASK)
  {
    case YT_CSD_RESULT_NORMAL: return "normal";
    case YT_CSD_RESULT_SHORT:  return "short";
    case YT_CSD_RESULT_OPEN:   return "open";
    default:                   return "unknown";
  }
}