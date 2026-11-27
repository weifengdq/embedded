/* TC397 GPIO driver for 2x WINSEMI WSTD6020AN high-side switches.
 *
 * HISTORY
 *   2026-09-16: HSS0/HSS1 control pins were all on P40.0..P40.7. On TC397
 *     LFBGA292 those balls are INPUT-ONLY (datasheet pin type "I", buffer
 *     "S/HighZ"; no output driver), so the switches could not be driven.
 *   2026-11-27: board rework (user fly-wires). HSS0 control inputs moved to
 *     real GPOs: IN0=P34.3, DEN=P34.4, DSEL=P33.14, IN1=P33.15. HSS1 is
 *     still on P40.4..7 and remains monitor-only.
 *
 * HSS0 pins are configured push-pull, all low after init (OUT off, IS Hi-Z,
 * DSEL=ch0). HSS1 pins stay no-pull inputs so the hss shell command honestly
 * reports the board net levels (unchanged behaviour for that device).
 * Set APIs always write the OMR latch: for HSS0 that drives the ball, for
 * HSS1 it is harmless (pin stays an input; only the latch/IN readback moves).
 */
#include "hss.h"
#include "IfxPort.h"

typedef struct
{
    Ifx_P *port;
    uint8  pin;
    uint8  outputCapable;
} Hss_HwPin;

/* HSS0 = fly-wired GPOs (2026-11-27), HSS1 = original input-only P40 pins. */
static const Hss_HwPin s_InPin[2][2] =
{
    { {&MODULE_P34,  3, 1}, {&MODULE_P33, 15, 1} },
    { {&MODULE_P40,  4, 0}, {&MODULE_P40,  7, 0} },
};
static const Hss_HwPin s_DenPin[2] =
{
    {&MODULE_P34,  4, 1},
    {&MODULE_P40,  5, 0},
};
static const Hss_HwPin s_DselPin[2] =
{
    {&MODULE_P33, 14, 1},
    {&MODULE_P40,  6, 0},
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

    /* 2) HSS0: push-pull general-purpose output (3.3V CMOS), speed grade 1
     *    (static control signals: slowest edge, least ringing/EMI).
     *    HSS1: input-only balls, no-pull; board pulldowns define the level. */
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
