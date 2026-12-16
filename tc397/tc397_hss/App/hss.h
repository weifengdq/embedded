#ifndef __HSS_H
#define __HSS_H

#include "Ifx_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Board mapping (rev B, 2026-12-16).
 *
 * Two WSTD6020AN dual-channel smart high-side switches.  All eight control
 * inputs are now on real TC397 GPOs (push-pull output drivers; the old
 * input-only P40.x balls are no longer used for HSS):
 *
 *   U30 (outputs HSS0/HSS1, IS -> AN14):
 *     IN0=P34.3  DEN=P34.4  DSEL=P33.14  IN1=P33.15
 *   U31 (outputs HSS2/HSS3, IS -> AN15):
 *     IN0=P33.2  DEN=P33.3  DSEL=P32.4   IN1=P23.0
 *
 * Pin availability verified against IfxPort_PinMap_TC39xB_LFBGA292.h and
 * the TC397 LFBGA292 pinout: all eight balls are standard Port 23/32/33/34
 * GPIOs with output drivers.  None of their alternate functions (ASCLIN3/5,
 * QSPI2/4, EVADC G10, SENT, PSI5, PMS DCDCSYNC, CAN) is used by this
 * project (UART0 uses ASCLIN0 on P14.0/P14.1).  The rev B schematic notes
 * external pulldowns on the P33/P34 control nets to avoid floating levels
 * during power-up.
 *
 * INx:  output switch control (high = OUT on).
 * DEN:  diagnostic enable, active high (high = IS pin active, low = IS Hi-Z).
 * DSEL: IS multiplexer address (low = ch0, high = ch1), valid when DEN=1.
 * IS:   sense current output -> 4.7K series -> node with 1K to GND on board
 *       -> Vis = Iis * 1K -> 47K+3K divider -> AN14 (U30) / AN15 (U31)
 *       (EVADC G1CH6/G1CH7).  Firmware convention: ext = pin*50/3 = Vis.
 *
 * Loads to GND on rev B:
 *   HSS0 (U30 ch0) = 1K, HSS1 (U30 ch1) = 500R,
 *   HSS2 (U31 ch0) = 333R, HSS3 (U31 ch1) = 250R.
 * At VBAT ~11.76V this gives ~11.7 / 23.5 / 35.3 / 47 mA.
 */
#define HSS_DEV_COUNT   (2)
#define HSS_CH_COUNT    (2)
#define HSS_OUT_COUNT   (HSS_DEV_COUNT * HSS_CH_COUNT)

/* Signal identifiers for Hss_GetPinInfo() */
#define HSS_SIG_IN0     (0)
#define HSS_SIG_DEN     (1)
#define HSS_SIG_DSEL    (2)
#define HSS_SIG_IN1     (3)
#define HSS_SIG_COUNT   (4)

/* Sense resistor on board (IS -> 1K -> GND) */
#define HSS_RIS_OHM     (1000.0f)

/* Current-sense ratios Iout/Iis (Vden=5V), datasheet typical values.
 * The board schematic note lists K~715 @50mA / 2080 @0.5A / 2485 @2A /
 * 2560 @4A / 2630 @7A, which CONTRADICTS the datasheet K0=1560 @50mA.
 * Measured 2026-11-27 (26V/500R -> Iout~52mA -> AN14 ext~38mV):
 * implied K = Iout/Iis ~ 1350, i.e. the datasheet K0=1560 (+/-15%) is the
 * right one and the schematic 715 note is wrong for this part.
 * Both K0 candidates are still printed by the shell for transparency. */
#define HSS_K0          (1560.0f)   /* Iout = 50mA, +/-15% (datasheet) */
#define HSS_K0_ALT      (715.0f)    /* Iout = 50mA (board schematic note) */
#define HSS_K1          (2500.0f)   /* Iout = 0.5A, +/-5% */
#define HSS_K2          (2630.0f)   /* Iout = 2A/4A/7A, +/-3% */

/* Pin description (port number 23/32/33/34 so the shell can dump registers
 * without exposing iLLD SFR types in this header). */
typedef struct
{
    uint8 port;           /* 33, 34 or 40 */
    uint8 pin;            /* pin index inside the port */
    uint8 outputCapable;  /* 1 = real GPO (all rev B HSS pins) */
} Hss_PinInfo;

/* Configure all eight control pins as push-pull outputs, all low (safe). */
void Hss_Init(void);

/* 1 if this device's IN/DEN/DSEL pins are true GPOs (both U30 and U31 on
 * rev B); kept as a query for the shell/status output. */
int Hss_IsOutputCapable(uint8 dev);

/* Fetch one control pin description. sig = HSS_SIG_*. Returns 0 on bad args. */
int Hss_GetPinInfo(uint8 dev, uint8 sig, Hss_PinInfo *info);

/* IN control: dev 0..1, ch 0..1, on 0/1. Returns 0 on bad args, 1 on OK. */
int Hss_SetIn(uint8 dev, uint8 ch, uint8 on);
int Hss_GetIn(uint8 dev, uint8 ch);

/* DEN control: dev 0..1. Returns 0 on bad args, 1 on OK. */
int Hss_SetDen(uint8 dev, uint8 on);
int Hss_GetDen(uint8 dev);

/* DSEL control: dev 0..1, sel 0 = ch0, 1 = ch1. Returns 0/1 like above. */
int Hss_SetDsel(uint8 dev, uint8 sel);
int Hss_GetDsel(uint8 dev);

/* Convenience: enable IS mux for one channel (DEN=1, DSEL=ch). */
int Hss_SelectDiag(uint8 dev, uint8 ch);

/* Output channel index HSS0..HSS3 = dev*2 + ch; 0xFF on bad args. */
uint8 Hss_OutIndex(uint8 dev, uint8 ch);

/* Load resistor to GND for one output channel (ohms); 0 on bad args. */
uint16 Hss_GetLoadOhm(uint8 dev, uint8 ch);

/* All outputs off + diagnostics off (safe state). */
void Hss_AllOff(void);

/* Iout estimate from sense-node voltage: Iout = K * (Vis / Ris). */
static inline float Hss_IoutFromVis(float visVolt, float k)
{
    return k * (visVolt / HSS_RIS_OHM);
}

/* Pick a nominal K from a rough Iout estimate (nonlinear K, see table).
 * <0.1A -> K0, <1A -> K1, else K2. */
static inline float Hss_PickK(float ioutEst)
{
    if (ioutEst < 0.1f)
    {
        return HSS_K0;
    }
    if (ioutEst < 1.0f)
    {
        return HSS_K1;
    }
    return HSS_K2;
}

/* Millisecond busy-wait on the 1ms STM tick (defined in Cpu0_Main.c). */
void Hss_DelayMs(uint32 ms);

/* Microsecond busy-wait on the STM free-running counter (for ADC averaging
 * intervals; avoids holding the load on for hundreds of ms). */
void Hss_DelayUs(uint32 us);

#ifdef __cplusplus
}
#endif

#endif /* __HSS_H */
