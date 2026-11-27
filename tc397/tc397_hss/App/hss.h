#ifndef __HSS_H
#define __HSS_H

#include "Ifx_Types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Board mapping (fly-wire rework, 2026-11-27).
 *
 * HSS0 (U30, WSTD6020AN) -- control inputs re-wired from the input-only
 * P40 balls to normal 3.3V GPIO pins (all with O0 push-pull drivers on
 * TC397 LFBGA292):
 *
 *   HSS0_IN0  P34.3   (SLOW pad, O0)
 *   HSS0_DEN  P34.4   (SLOW pad, O0)
 *   HSS0_DSEL P33.14  (FAST pad, O0)
 *   HSS0_IN1  P33.15  (SLOW pad, O0)
 *
 * HSS1 (U31) is still on the original P40 balls and those are INPUT-ONLY
 * on TC397 LFBGA292 (datasheet pin type "I", no output driver), so HSS1
 * can only be monitored, not driven (unchanged from the 2026-09-16 result):
 *
 *   HSS1_IN0  P40.4   HSS1_DEN  P40.5   HSS1_DSEL P40.6   HSS1_IN1 P40.7
 *
 * INx:  output switch control (high = OUT on).
 * DEN:  diagnostic enable, active high (high = IS pin active, low = IS Hi-Z).
 * DSEL: IS multiplexer address (low = ch0, high = ch1).
 * IS:   sense current output, 1K to GND on board -> Vis = Iis * 1K.
 *       AN14 = HSS0 IS, AN15 = HSS1 IS (EVADC G1CH6/G1CH7, 47K+3K net).
 */
#define HSS_DEV_COUNT   (2)
#define HSS_CH_COUNT    (2)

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

/* Pin description (port number 33/34/40 so the shell can dump registers
 * without exposing iLLD SFR types in this header). */
typedef struct
{
    uint8 port;           /* 33, 34 or 40 */
    uint8 pin;            /* pin index inside the port */
    uint8 outputCapable;  /* 1 = real GPO, 0 = P40 input-only ball */
} Hss_PinInfo;

/* Configure the control pins: HSS0 = push-pull outputs, all low (safe);
 * HSS1 = no-pull inputs (board pulldowns define the level). */
void Hss_Init(void);

/* 1 if this device's IN/DEN/DSEL pins are true GPOs (HSS0 after rework),
 * 0 for the input-only P40 group (HSS1). */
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

#ifdef __cplusplus
}
#endif

#endif /* __HSS_H */