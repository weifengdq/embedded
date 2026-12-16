/* TC397 GPIO driver for 2x WINSEMI WSTD6020AN high-side switches (rev B).
 *
 * HISTORY
 *   2026-09-16: HSS0/HSS1 control pins were all on P40.0..P40.7. On TC397
 *     LFBGA292 those balls are INPUT-ONLY (datasheet pin type "I", buffer
 *     "S/HighZ"; no output driver), so the switches could not be driven.
 *   2026-11-27 (rev A fly-wire): HSS0 control inputs moved to real GPOs:
 *     IN0=P34.3, DEN=P34.4, DSEL=P33.14, IN1=P33.15.  HSS1 stayed on
 *     P40.4..7 and remained monitor-only.
 *   2026-12-16 (rev B): U30 keeps the rev A pins; U31 (now outputs HSS2/
 *     HSS3) is wired to real GPOs as well: IN0=P33.2, DEN=P33.3,
 *     DSEL=P32.4, IN1=P23.0.  All eight control pins are push-pull outputs,
 *     preloaded low during Hss_Init() so the HSS nets never see a high
 *     glitch while the output drivers are enabled.
 */
#include "hss.h"
#include "IfxPort.h"
#include "IfxStm.h"

typedef struct
{
    Ifx_P *port;
    uint8  pin;
    uint8  outputCapable;
} Hss_HwPin;

/* U30 (dev 0) = HSS0/HSS1, U31 (dev 1) = HSS2/HSS3; all pins are GPOs. */
static const Hss_HwPin s_InPin[2][2] =
{
    { {&MODULE_P34,  3, 1}, {&MODULE_P33, 15, 1} },   /* U30: HSS0_IN0 / HSS0_IN1 */
    { {&MODULE_P33,  2, 1}, {&MODULE_P23,  0, 1} },   /* U31: HSS1_IN0 / HSS1_IN1 */
};
static const Hss_HwPin s_DenPin[2] =
{
    {&MODULE_P34,  4, 1},   /* U30: HSS0_DEN  */
    {&MODULE_P33,  3, 1},   /* U31: HSS1_DEN  */
};
static const Hss_HwPin s_DselPin[2] =
{
    {&MODULE_P33, 14, 1},   /* U30: HSS0_DSEL */
    {&MODULE_P32,  4, 1},   /* U31: HSS1_DSEL */
};

/* Load resistor to GND per output channel (rev B schematic page 11). */
static const uint16 s_LoadOhm[2][2] =
{
    {1000u, 500u},   /* U30: HSS0=1K,  HSS1=500R */
    { 333u, 250u},   /* U31: HSS2=333R, HSS3=250R */
};

/* 1ms tick from Cpu0_Main.c */
extern volatile uint32 g_TickCount_1ms;

static int Hss_ValidDevCh(uint8 dev, uint8 ch)
{
    return (dev < HSS_DEV_COUNT) && (ch < HSS_CH_COUNT);
}

static const Hss_HwPin *Hss_PinPtr(uint8 dev, uint8 sig)
{
    if (dev >= HSS_DEV_COUNT)
    {
        return 0;
    }
    switch (sig)
    {
        case HSS_SIG_IN0:  return &s_InPin[dev][0];
        case HSS_SIG_IN1:  return &s_InPin[dev][1];
        case HSS_SIG_DEN:  return &s_DenPin[dev];
        case HSS_SIG_DSEL: return &s_DselPin[dev];
        default:           return 0;
    }
}

static uint8 Hss_PortNo(const Ifx_P *port)
{
    if (port == &MODULE_P23)
    {
        return 23;
    }
    if (port == &MODULE_P32)
    {
        return 32;
    }
    if (port == &MODULE_P33)
    {
        return 33;
    }
    if (port == &MODULE_P34)
    {
        return 34;
    }
    if (port == &MODULE_P40)
    {
        return 40;
    }
    return 0;
}

void Hss_Init(void)
{
    uint8 dev, sig;

    /* 1) Pre-load the latches low before enabling any output driver, so the
     *    HSS nets never see a high glitch during rework bring-up. */
    for (dev = 0; dev < HSS_DEV_COUNT; ++dev)
    {
        for (sig = 0; sig < HSS_SIG_COUNT; ++sig)
        {
            const Hss_HwPin *p = Hss_PinPtr(dev, sig);

            if (p != 0 && p->outputCapable)
            {
                IfxPort_setPinState(p->port, p->pin, IfxPort_State_low);
            }
        }
    }

    /* 2) All rev B control pins: push-pull general-purpose output (3.3V
     *    CMOS), speed grade 1 (static control signals: slowest edge, least
     *    ringing/EMI).  No alternate function (ASCLIN/QSPI/EVADC/SENT/etc.)
     *    is enabled; the pins are plain GPIOs. */
    for (dev = 0; dev < HSS_DEV_COUNT; ++dev)
    {
        for (sig = 0; sig < HSS_SIG_COUNT; ++sig)
        {
            const Hss_HwPin *p = Hss_PinPtr(dev, sig);

            if (p == 0)
            {
                continue;
            }
            if (p->outputCapable)
            {
                IfxPort_setPinMode(p->port, p->pin,
                                   IfxPort_Mode_outputPushPullGeneral);
                IfxPort_setPinPadDriver(p->port, p->pin,
                                        IfxPort_PadDriver_cmosAutomotiveSpeed1);
            }
            else
            {
                IfxPort_setPinMode(p->port, p->pin,
                                   IfxPort_Mode_inputNoPullDevice);
            }
        }
    }
}

int Hss_IsOutputCapable(uint8 dev)
{
    if (dev >= HSS_DEV_COUNT)
    {
        return 0;
    }
    return s_DenPin[dev].outputCapable ? 1 : 0;
}

uint8 Hss_OutIndex(uint8 dev, uint8 ch)
{
    if (!Hss_ValidDevCh(dev, ch))
    {
        return 0xFFu;
    }
    return (uint8)(dev * HSS_CH_COUNT + ch);
}

uint16 Hss_GetLoadOhm(uint8 dev, uint8 ch)
{
    if (!Hss_ValidDevCh(dev, ch))
    {
        return 0u;
    }
    return s_LoadOhm[dev][ch];
}

int Hss_GetPinInfo(uint8 dev, uint8 sig, Hss_PinInfo *info)
{
    const Hss_HwPin *p = Hss_PinPtr(dev, sig);

    if (p == 0 || info == 0)
    {
        return 0;
    }
    info->port          = Hss_PortNo(p->port);
    info->pin           = p->pin;
    info->outputCapable = p->outputCapable;
    return (info->port != 0) ? 1 : 0;
}

int Hss_SetIn(uint8 dev, uint8 ch, uint8 on)
{
    const Hss_HwPin *p;

    if (!Hss_ValidDevCh(dev, ch))
    {
        return 0;
    }
    p = &s_InPin[dev][ch];
    IfxPort_setPinState(p->port, p->pin,
                        on ? IfxPort_State_high : IfxPort_State_low);
    return 1;
}

int Hss_GetIn(uint8 dev, uint8 ch)
{
    if (!Hss_ValidDevCh(dev, ch))
    {
        return -1;
    }
    return IfxPort_getPinState(s_InPin[dev][ch].port,
                               s_InPin[dev][ch].pin) ? 1 : 0;
}

int Hss_SetDen(uint8 dev, uint8 on)
{
    if (dev >= HSS_DEV_COUNT)
    {
        return 0;
    }
    IfxPort_setPinState(s_DenPin[dev].port, s_DenPin[dev].pin,
                        on ? IfxPort_State_high : IfxPort_State_low);
    return 1;
}

int Hss_GetDen(uint8 dev)
{
    if (dev >= HSS_DEV_COUNT)
    {
        return -1;
    }
    return IfxPort_getPinState(s_DenPin[dev].port, s_DenPin[dev].pin) ? 1 : 0;
}

int Hss_SetDsel(uint8 dev, uint8 sel)
{
    if (dev >= HSS_DEV_COUNT)
    {
        return 0;
    }
    IfxPort_setPinState(s_DselPin[dev].port, s_DselPin[dev].pin,
                        sel ? IfxPort_State_high : IfxPort_State_low);
    return 1;
}

int Hss_GetDsel(uint8 dev)
{
    if (dev >= HSS_DEV_COUNT)
    {
        return -1;
    }
    return IfxPort_getPinState(s_DselPin[dev].port, s_DselPin[dev].pin) ? 1 : 0;
}

int Hss_SelectDiag(uint8 dev, uint8 ch)
{
    if (!Hss_ValidDevCh(dev, ch))
    {
        return 0;
    }
    Hss_SetDen(dev, 1);
    Hss_SetDsel(dev, ch);
    return 1;
}

void Hss_AllOff(void)
{
    uint8 dev, ch;

    for (dev = 0; dev < HSS_DEV_COUNT; ++dev)
    {
        for (ch = 0; ch < HSS_CH_COUNT; ++ch)
        {
            Hss_SetIn(dev, ch, 0);
        }
        Hss_SetDen(dev, 0);
        Hss_SetDsel(dev, 0);
    }
}

void Hss_DelayMs(uint32 ms)
{
    uint32 start = g_TickCount_1ms;

    while ((g_TickCount_1ms - start) < ms)
    {
    }
}

void Hss_DelayUs(uint32 us)
{
    uint32 start;
    uint32 ticks;

    if (us == 0u)
    {
        return;
    }
    ticks = (uint32)IfxStm_getTicksFromMicroseconds(&MODULE_STM0, us);
    if (ticks == 0u)
    {
        ticks = 1u;
    }
    start = IfxStm_getLower(&MODULE_STM0);
    while ((uint32)(IfxStm_getLower(&MODULE_STM0) - start) < ticks)
    {
    }
}
