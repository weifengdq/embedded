/* Letter-shell hss command: 2x WSTD6020AN high-side switch control + sense
 * (TC397 rev B board, 4 outputs HSS0..HSS3 on two U30/U31 devices).
 *
 *   hss                       status of both devices (GPIO + AN14/AN15 + Iout)
 *   hss on <dev> <ch>         IN high -> OUT on (dev 0=U30, 1=U31; ch 0..1)
 *   hss off <dev> <ch>        IN low  -> OUT off
 *   hss den <dev> <0|1>       diagnostic enable (1 = IS active, 0 = IS Hi-Z)
 *   hss dsel <dev> <0|1>      IS mux address (0 = ch0, 1 = ch1)
 *   hss pin <dev> <sig> <0|1> set one control signal (sig in0/in1/den/dsel)
 *   hss diag [dev [ch]]       IN on + DEN/DSEL select, 3ms, read IS, then AllOff
 *   hss offall                all IN/DEN/DSEL low (safe state)
 *   hss sense [dev [avg]]     average IS read at current pin state (no switching)
 *   hss test [avg]            automated U30+U31 4-output verification matrix
 *   hss regs                  dump P34/P33/P32/P23 OUT/IN/IOCR/PDR (GPIO debug)
 *   hss dbg [0..7]            legacy P40 input-only electrical probe
 *
 * Rev B mapping:
 *   U30 (dev 0, outputs HSS0/HSS1, IS=AN14):
 *     IN0=P34.3  DEN=P34.4  DSEL=P33.14  IN1=P33.15
 *   U31 (dev 1, outputs HSS2/HSS3, IS=AN15):
 *     IN0=P33.2  DEN=P33.3  DSEL=P32.4   IN1=P23.0
 *   All eight control pins are real GPOs (push-pull).
 * Loads to GND: HSS0=1K, HSS1=500R, HSS2=333R, HSS3=250R; VBAT ~11.76V.
 *
 * Sense path: IS -> 4.7K series -> node with 1K to GND -> Vis = Iis*1K
 * -> 47K+3K divider -> AN14 (U30) / AN15 (U31).
 * adc convention prints pin (ADC pin voltage) and ext (pin*50/3, 47K+3K).
 * Which node is Vis depends on board wiring, so both hypotheses are printed:
 *   A) ext  = Vis (47K+3K divider between IS node and ADC): Iis = ext/1K
 *   B) pin  = Vis (IS node direct to ADC):                   Iis = pin/1K
 * Iout = K * Iis. K0=1560 (datasheet); old board measured K~1350; the board
 * schematic note (715) does not match measurements, so both are shown.
 */
#include "shell.h"
#include "adc.h"
#include "hss.h"
#include "IfxPort.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* HSS dev -> sense AN */
static uint8 Hss_SenseAn(uint8 dev)
{
    return (dev == 0) ? 14u : 15u;
}

/* Average N samples of one AN.  G1's 8-channel queue round is only a few
 * tens of microseconds, so a 250us interval already gives a fresh conversion
 * each sample and keeps the high-current ON pulse (avg*250us) short. */
static int Hss_ReadAnAvg(uint8 an, uint16 n, float *rawAvg, float *voltAvg)
{
    uint32 sum = 0;
    uint32 cnt = 0;
    uint16 raw = 0;
    float  v = 0.0f;
    uint16 i;

    if (n == 0u)
    {
        n = 1u;
    }
    for (i = 0; i < n; ++i)
    {
        if (Adc_ReadAn(an, &raw, &v))
        {
            sum += raw;
            ++cnt;
        }
        Hss_DelayUs(250u);
    }
    if (cnt == 0u)
    {
        return 0;
    }
    if (rawAvg != 0)
    {
        *rawAvg = (float)sum / (float)cnt;
    }
    if (voltAvg != 0)
    {
        *voltAvg = ((float)sum / (float)cnt) * ADC_VREF_VOLT / ADC_MAX_CODE;
    }
    return 1;
}

static const char *Hss_DevName(uint8 dev)
{
    return (dev == 0u) ? "U30" : "U31";
}

static void Hss_PrintSense(Shell *shell, uint8 dev, uint16 nAvg)
{
    uint8 an = Hss_SenseAn(dev);
    float rawAvg = 0.0f;
    float vPin = 0.0f;

    if (!Hss_ReadAnAvg(an, nAvg, &rawAvg, &vPin))
    {
        shellPrint(shell, "  IS: AN%02u NO-DATA (DEN=%d?)\r\n",
                   (unsigned)an, Hss_GetDen(dev));
        return;
    }
    {
        float vExt  = Adc_Div50_3_ToExt(vPin);
        float iisA  = vExt / HSS_RIS_OHM;
        float iisB  = vPin / HSS_RIS_OHM;

        shellPrint(shell, "  IS: AN%02u raw=%5.2f pin=%6.3fV ext=%7.3fV (avg %u)\r\n",
                   (unsigned)an, (double)rawAvg, (double)vPin, (double)vExt,
                   (unsigned)nAvg);
        shellPrint(shell, "      A(ext=Vis): Iis=%6.3fmA Iout=%6.2f/%6.2f mA (K0=1560/715)\r\n",
                   (double)(iisA * 1000.0f),
                   (double)(Hss_IoutFromVis(vExt, HSS_K0) * 1000.0f),
                   (double)(Hss_IoutFromVis(vExt, HSS_K0_ALT) * 1000.0f));
        shellPrint(shell, "      B(pin=Vis): Iis=%6.3fmA Iout=%6.2f/%6.2f mA (K0=1560/715)\r\n",
                   (double)(iisB * 1000.0f),
                   (double)(Hss_IoutFromVis(vPin, HSS_K0) * 1000.0f),
                   (double)(Hss_IoutFromVis(vPin, HSS_K0_ALT) * 1000.0f));
    }
}

static void Hss_PrintPinLine(Shell *shell, uint8 dev, uint8 sig, const char *name)
{
    Hss_PinInfo info;

    if (!Hss_GetPinInfo(dev, sig, &info))
    {
        return;
    }
    shellPrint(shell, "  %s=P%u.%u%s", name, (unsigned)info.port,
               (unsigned)info.pin, info.outputCapable ? "" : "(in-only)");
}

static void Hss_PrintMap(Shell *shell)
{
    uint8 dev;

    for (dev = 0; dev < HSS_DEV_COUNT; ++dev)
    {
        shellPrint(shell, "%s (HSS%u/HSS%u, IS=AN%02u): ", Hss_DevName(dev),
                   (unsigned)Hss_OutIndex(dev, 0u),
                   (unsigned)Hss_OutIndex(dev, 1u),
                   (unsigned)Hss_SenseAn(dev));
        Hss_PrintPinLine(shell, dev, HSS_SIG_IN0,  "IN0");
        Hss_PrintPinLine(shell, dev, HSS_SIG_DEN,  " DEN");
        Hss_PrintPinLine(shell, dev, HSS_SIG_DSEL, " DSEL");
        Hss_PrintPinLine(shell, dev, HSS_SIG_IN1,  " IN1");
        shellPrint(shell, "  [%s]\r\n",
                   Hss_IsOutputCapable(dev) ? "GPO driven"
                                            : "input-only, cannot drive");
    }
}

static void Hss_PrintDev(Shell *shell, uint8 dev)
{
    int in0  = Hss_GetIn(dev, 0);
    int in1  = Hss_GetIn(dev, 1);
    int den  = Hss_GetDen(dev);
    int dsel = Hss_GetDsel(dev);

    shellPrint(shell, "%s: IN0=%d IN1=%d DEN=%d DSEL=%d (mux->ch%d) HSS%u=%uR HSS%u=%uR%s\r\n",
               Hss_DevName(dev), in0, in1, den, dsel, (dsel > 0) ? 1 : 0,
               (unsigned)Hss_OutIndex(dev, 0u), (unsigned)Hss_GetLoadOhm(dev, 0u),
               (unsigned)Hss_OutIndex(dev, 1u), (unsigned)Hss_GetLoadOhm(dev, 1u),
               Hss_IsOutputCapable(dev) ? "" : " [not driven]");
    Hss_PrintSense(shell, dev, 8u);
}

static void Hss_PrintStatus(Shell *shell)
{
    shellPrint(shell, "HSS rev B: U30=HSS0(1K)/HSS1(500R) IS=AN14, U31=HSS2(333R)/HSS3(250R) IS=AN15\r\n");
    Hss_PrintMap(shell);
    Hss_PrintDev(shell, 0);
    Hss_PrintDev(shell, 1);
    shellPrint(shell, "Loads: HSS0=1K HSS1=500R HSS2=333R HSS3=250R; VBAT~11.76V -> ~11.7/23.5/35.3/47mA.\r\n");
    shellPrint(shell, "IS: ext=Vis, Iis=ext/1K, Iout=K0*Iis; K0=1560 (old board measured K~1350; 715 note unreliable).\r\n");
}

static void Hss_PrintUsage(Shell *shell)
{
    shellPrint(shell, "Usage:\r\n");
    shellPrint(shell, "  hss                       status (GPIO + AN14/15 + Iout est)\r\n");
    shellPrint(shell, "  hss on <dev> <ch>         IN high (OUT on), dev 0=U30 1=U31, ch 0..1\r\n");
    shellPrint(shell, "  hss off <dev> <ch>        IN low (OUT off)\r\n");
    shellPrint(shell, "  hss den <dev> <0|1>       diagnostic enable\r\n");
    shellPrint(shell, "  hss dsel <dev> <0|1>      IS mux (0=ch0 1=ch1)\r\n");
    shellPrint(shell, "  hss pin <dev> <sig> <0|1> sig=in0/in1/den/dsel\r\n");
    shellPrint(shell, "  hss diag [dev [ch]]       IN on + DEN/DSEL select, 3ms, read IS, then AllOff\r\n");
    shellPrint(shell, "  hss offall                all IN/DEN low (safe)\r\n");
    shellPrint(shell, "  hss sense [dev [avg]]     average IS read at current pin state (no switching)\r\n");
    shellPrint(shell, "  hss test [avg]            U30+U31 4-output matrix (avg 4..512, default 256)\r\n");
    shellPrint(shell, "  hss regs                  dump P34/P33/P32/P23 OUT/IN/IOCR/PDR\r\n");
    shellPrint(shell, "  hss dbg [0..7]            legacy P40 settled electrical probe\r\n");
}

static int Hss_ParseDevCh(Shell *shell, const char *sDev, const char *sCh,
                          uint8 *dev, uint8 *ch)
{
    long d = strtol(sDev, 0, 0);
    long c = strtol(sCh, 0, 0);

    if (d < 0 || d > 1 || c < 0 || c > 1)
    {
        shellPrint(shell, "dev/ch out of range (dev 0..1, ch 0..1)\r\n");
        return 0;
    }
    *dev = (uint8)d;
    *ch  = (uint8)c;
    return 1;
}

/* Map a signal name to HSS_SIG_*; -1 if unknown. */
static int Hss_ParseSig(const char *s)
{
    if (strcmp(s, "in0") == 0)  return HSS_SIG_IN0;
    if (strcmp(s, "in1") == 0)  return HSS_SIG_IN1;
    if (strcmp(s, "den") == 0)  return HSS_SIG_DEN;
    if (strcmp(s, "dsel") == 0) return HSS_SIG_DSEL;
    return -1;
}

static void Hss_DiagOne(Shell *shell, uint8 dev, uint8 ch)
{
    /* Normal-mode sense needs IN high + DEN high; wait out the
     * tDSENSE1H (DEN rise, <=100us) + tDSENSE2H (IN rise, <=250us). */
    Hss_SetIn(dev, ch, 1);
    Hss_SelectDiag(dev, ch);
    Hss_DelayMs(3);
    shellPrint(shell, "--- %s HSS%u CH%u (IN=1 DEN=1 DSEL=%u, +3ms, avg32) ---\r\n",
               Hss_DevName(dev), (unsigned)Hss_OutIndex(dev, ch),
               (unsigned)ch, (unsigned)ch);
    Hss_PrintSense(shell, dev, 32u);
    Hss_AllOff();
    shellPrint(shell, "    AllOff after diag (safe state)\r\n");
}

/* ------------------------- hss test matrix ------------------------- */
/* Differential matrix per device (U30 uses AN14, U31 uses AN15).  Every
 * control line is verified by changing only that signal between two cases
 * and subtracting the averaged ADC raw reading:
 *
 *   case A: DEN=1 DSEL=0 IN0=0 IN1=0   ch0 off, mux ch0 (baseline)
 *   case B: DEN=1 DSEL=0 IN0=1 IN1=0   ch0 ON,  mux ch0
 *   case C: DEN=0 DSEL=1 IN0=0 IN1=1   ch1 ON,  DEN=0 -> IS Hi-Z
 *   case D: DEN=1 DSEL=1 IN0=0 IN1=1   ch1 ON,  mux ch1
 *   case E: DEN=1 DSEL=0 IN0=0 IN1=1   ch1 ON,  mux ch0 (wrong channel)
 *   case F: DEN=1 DSEL=1 IN0=0 IN1=0   ch1 off, mux ch1 (baseline)
 *
 *   DEN  = D - C   (ch1 ON, DSEL=1; DEN 0->1 enables IS)
 *   IN0  = B - A   (DEN=1, DSEL=0; IN0 0->1)
 *   IN1  = D - F   (DEN=1, DSEL=1; IN1 0->1)
 *   DSEL = D - E   (ch1 ON, DEN=1; DSEL 0->1 selects ch1 instead of ch0)
 *
 * DEN and DSEL deliberately use ch1 (500R on U30 / 250R on U31) as the
 * stronger sense signal; IN0/IN1 test the actual output channel (HSS0=1K
 * .. HSS3=250R).  Only one output is ever ON per case; each ON pulse is
 * 5ms settle + avg*250us (default avg=256 -> ~70ms), then AllOff. */
typedef struct
{
    uint8 den;
    uint8 dsel;
    uint8 in0;
    uint8 in1;
    const char *desc;
} Hss_TestCase;

static const Hss_TestCase s_cases[6] =
{
    {1u, 0u, 0u, 0u, "ch0 off, mux ch0"},
    {1u, 0u, 1u, 0u, "ch0 ON,  mux ch0"},
    {0u, 1u, 0u, 1u, "ch1 ON,  DEN=0 (IS Hi-Z)"},
    {1u, 1u, 0u, 1u, "ch1 ON,  mux ch1"},
    {1u, 0u, 0u, 1u, "ch1 ON,  mux ch0 (wrong ch)"},
    {1u, 1u, 0u, 0u, "ch1 off, mux ch1"},
};

static void Hss_ApplyCase(uint8 dev, uint8 c)
{
    const Hss_TestCase *t = &s_cases[c];

    Hss_SetDen(dev, t->den);
    Hss_SetDsel(dev, t->dsel);
    Hss_SetIn(dev, 0, t->in0);
    Hss_SetIn(dev, 1, t->in1);
}

/* Convert an AN14/AN15 raw delta to estimated load current (mA), assuming
 * hypothesis A: ext = Vis = pin*50/3, Iis = Vis/1K, Iout = K0*Iis.
 * With K0=1560 one raw LSB is 31.74mA. */
static float Hss_DeltaToIoutMa(float delta)
{
    return delta * (ADC_VREF_VOLT / ADC_MAX_CODE) * (50.0f / 3.0f)
                 / HSS_RIS_OHM * HSS_K0 * 1000.0f;
}

static float Hss_ExpectedDelta(float vbatExt, uint16 loadOhm)
{
    float expMa;

    if (loadOhm == 0u || vbatExt <= 0.0f)
    {
        return 0.0f;
    }
    expMa = (vbatExt / (float)loadOhm) * 1000.0f;
    return expMa / Hss_DeltaToIoutMa(1.0f);
}

/* Print one RESULT line and return 2=PASS, 1=MARGINAL, 0=FAIL.
 * Thresholds scale with the expected current for that load (25% PASS,
 * 12% MARGINAL at K0=1560) with absolute noise floors of 0.15 / 0.08 raw
 * so the weak 1K channel (HSS0, expected delta ~0.37 raw at 11.76V) still
 * has a clear margin above the averaged ADC noise. */
static int Hss_Report(Shell *shell, const char *name, uint8 dev, uint8 sig,
                      uint8 chForLoad, float delta, float vbatExt)
{
    Hss_PinInfo info;
    uint16 r = Hss_GetLoadOhm(dev, chForLoad);
    float ioutMa, expMa, expDelta, passTh, margTh;
    int level;
    const char *verdict;

    if (!Hss_GetPinInfo(dev, sig, &info))
    {
        shellPrint(shell, "RESULT %-8s (bad pin info)\r\n", name);
        return 0;
    }
    ioutMa = Hss_DeltaToIoutMa(delta);
    expMa = (r != 0u) ? (vbatExt / (float)r) * 1000.0f : 0.0f;
    expDelta = Hss_ExpectedDelta(vbatExt, r);
    passTh = expDelta * 0.25f;
    margTh = expDelta * 0.12f;
    if (passTh < 0.15f) { passTh = 0.15f; }
    if (margTh < 0.08f) { margTh = 0.08f; }

    if (delta >= passTh)
    {
        level = 2;
        verdict = "PASS";
    }
    else if (delta >= margTh)
    {
        level = 1;
        verdict = "MARGINAL";
    }
    else
    {
        level = 0;
        verdict = "FAIL";
    }
    shellPrint(shell,
        "RESULT %-8s P%u.%-2u HSS%u/%uR delta=%6.2f raw Iout=%5.1fmA exp=%5.1fmA %-8s (pass>=%.2f marg>=%.2f)\r\n",
        name, (unsigned)info.port, (unsigned)info.pin,
        (unsigned)Hss_OutIndex(dev, chForLoad), (unsigned)r,
        (double)delta, (double)ioutMa, (double)expMa, verdict,
        (double)passTh, (double)margTh);
    return level;
}

static int Hss_CmdTest(Shell *shell, const char *sAvg)
{
    float raw[6];
    uint16 avg = 256u;
    uint8 dev, i;
    float vbatRaw = 0.0f, vbatPin = 0.0f;
    float vbatExt = 0.0f;
    uint8 pinsPass = 0u, pinsMarg = 0u, pinsFail = 0u;
    uint8 outPass = 0u;

    if (sAvg != 0 && sAvg[0] != 0)
    {
        long n = strtol(sAvg, 0, 0);

        if (n < 4 || n > 512)
        {
            shellPrint(shell, "avg out of range (4..512)\r\n");
            return -1;
        }
        avg = (uint16)n;
    }

    shellPrint(shell, "=== HSS rev B matrix ===\r\n");
    shellPrint(shell, "U30: HSS0=1K(IN0=P34.3) HSS1=500R(IN1=P33.15) DEN=P34.4 DSEL=P33.14 IS=AN14\r\n");
    shellPrint(shell, "U31: HSS2=333R(IN0=P33.2) HSS3=250R(IN1=P23.0) DEN=P33.3 DSEL=P32.4 IS=AN15\r\n");
    shellPrint(shell, "avg=%u samples/case @250us; one output ON per case; ON pulse ~%ums; AllOff between cases.\r\n",
               (unsigned)avg, (unsigned)(5u + ((uint32)avg * 250u + 999u) / 1000u));

    Hss_AllOff();
    Hss_DelayMs(5);
    if (Hss_ReadAnAvg(10u, 32u, &vbatRaw, &vbatPin))
    {
        vbatExt = Adc_Div50_3_ToExt(vbatPin);
        shellPrint(shell, "VBAT: AN10 raw=%5.2f pin=%6.3fV ext=%7.3fV\r\n",
                   (double)vbatRaw, (double)vbatPin, (double)vbatExt);
        if (vbatExt < 5.0f || vbatExt > 40.0f)
        {
            shellPrint(shell, "WARN: VBAT out of expected 8..36V range; thresholds use measured value.\r\n");
        }
    }
    else
    {
        vbatExt = 11.76f;
        shellPrint(shell, "WARN: VBAT AN10 read failed, assuming 11.76V for thresholds.\r\n");
    }

    for (dev = 0; dev < HSS_DEV_COUNT; ++dev)
    {
        uint8 an = Hss_SenseAn(dev);
        int lvlDen, lvlIn0, lvlIn1, lvlDsel;

        shellPrint(shell, "--- %s: HSS%u(ch0,%uR) / HSS%u(ch1,%uR), IS=AN%02u ---\r\n",
                   Hss_DevName(dev),
                   (unsigned)Hss_OutIndex(dev, 0u), (unsigned)Hss_GetLoadOhm(dev, 0u),
                   (unsigned)Hss_OutIndex(dev, 1u), (unsigned)Hss_GetLoadOhm(dev, 1u),
                   (unsigned)an);

        for (i = 0; i < 6u; ++i)
        {
            Hss_AllOff();
            Hss_DelayMs(2);
            Hss_ApplyCase(dev, i);
            Hss_DelayMs(5);
            if (!Hss_ReadAnAvg(an, avg, &raw[i], 0))
            {
                raw[i] = -1.0f;
            }
            Hss_AllOff();
            Hss_DelayMs(3);
            shellPrint(shell, "  case %c: DEN=%u DSEL=%u IN0=%u IN1=%u -> AN%02u raw=%6.2f  (%s)\r\n",
                       (char)('A' + i), (unsigned)s_cases[i].den,
                       (unsigned)s_cases[i].dsel, (unsigned)s_cases[i].in0,
                       (unsigned)s_cases[i].in1, (unsigned)an, (double)raw[i],
                       s_cases[i].desc);
        }

        if (raw[0] < 0.0f || raw[1] < 0.0f || raw[2] < 0.0f ||
            raw[3] < 0.0f || raw[4] < 0.0f || raw[5] < 0.0f)
        {
            shellPrint(shell, "AN%02u read failed (NO-DATA), test aborted, all off.\r\n",
                       (unsigned)an);
            Hss_AllOff();
            return -1;
        }

        lvlDen = Hss_Report(shell, (dev == 0u) ? "U30_DEN" : "U31_DEN",
                            dev, HSS_SIG_DEN, 1u, raw[3] - raw[2], vbatExt);
        lvlIn0 = Hss_Report(shell, (dev == 0u) ? "U30_IN0" : "U31_IN0",
                            dev, HSS_SIG_IN0, 0u, raw[1] - raw[0], vbatExt);
        lvlIn1 = Hss_Report(shell, (dev == 0u) ? "U30_IN1" : "U31_IN1",
                            dev, HSS_SIG_IN1, 1u, raw[3] - raw[5], vbatExt);
        lvlDsel = Hss_Report(shell, (dev == 0u) ? "U30_DSEL" : "U31_DSEL",
                             dev, HSS_SIG_DSEL, 1u, raw[3] - raw[4], vbatExt);

        {
            int lv[4];
            uint8 k;
            lv[0] = lvlDen; lv[1] = lvlIn0; lv[2] = lvlIn1; lv[3] = lvlDsel;
            for (k = 0; k < 4u; ++k)
            {
                if (lv[k] == 2) { ++pinsPass; }
                else if (lv[k] == 1) { ++pinsMarg; }
                else { ++pinsFail; }
            }
        }
        if (lvlIn0 == 2) { ++outPass; }
        if (lvlIn1 == 2) { ++outPass; }
    }

    shellPrint(shell, "SUMMARY: %u/8 control pins PASS (%u MARGINAL, %u FAIL)\r\n",
               (unsigned)pinsPass, (unsigned)pinsMarg, (unsigned)pinsFail);
    shellPrint(shell, "SUMMARY: %u/4 outputs PASS (HSS0=U30 ch0, HSS1=U30 ch1, HSS2=U31 ch0, HSS3=U31 ch1)\r\n",
               (unsigned)outPass);
    shellPrint(shell, "Thresholds: PASS>=25%% of expected current, MARGINAL>=12%% (K0=1560), floors 0.15/0.08 raw.\r\n");
    Hss_AllOff();
    shellPrint(shell, "All HSS outputs back OFF (safe state).\r\n");
    return 0;
}


static int cmd_hss(int argc, char *argv[])
{
    Shell *shell = shellGetCurrent();

    if (argc < 2)
    {
        Hss_PrintStatus(shell);
        return 0;
    }
    if (strcmp(argv[1], "on") == 0)
    {
        uint8 dev, ch;
        Hss_PinInfo info;

        if (argc < 4 || !Hss_ParseDevCh(shell, argv[2], argv[3], &dev, &ch))
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        Hss_SetIn(dev, ch, 1);
        if (Hss_GetPinInfo(dev, ch ? HSS_SIG_IN1 : HSS_SIG_IN0, &info))
        {
            shellPrint(shell, "%s HSS%u CH%u IN%u=P%u.%u <- 1 (rb=%d)\r\n",
                       Hss_DevName(dev), (unsigned)Hss_OutIndex(dev, ch),
                       (unsigned)ch, (unsigned)ch,
                       (unsigned)info.port, (unsigned)info.pin,
                       Hss_GetIn(dev, ch));
        }
        return 0;
    }
    if (strcmp(argv[1], "off") == 0)
    {
        uint8 dev, ch;
        Hss_PinInfo info;

        if (argc < 4 || !Hss_ParseDevCh(shell, argv[2], argv[3], &dev, &ch))
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        Hss_SetIn(dev, ch, 0);
        if (Hss_GetPinInfo(dev, ch ? HSS_SIG_IN1 : HSS_SIG_IN0, &info))
        {
            shellPrint(shell, "%s HSS%u CH%u IN%u=P%u.%u <- 0 (rb=%d)\r\n",
                       Hss_DevName(dev), (unsigned)Hss_OutIndex(dev, ch),
                       (unsigned)ch, (unsigned)ch,
                       (unsigned)info.port, (unsigned)info.pin,
                       Hss_GetIn(dev, ch));
        }
        return 0;
    }
    if (strcmp(argv[1], "den") == 0)
    {
        long d, v;
        Hss_PinInfo info;

        if (argc < 4)
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        d = strtol(argv[2], 0, 0);
        v = strtol(argv[3], 0, 0);
        if (d < 0 || d > 1 || (v != 0 && v != 1))
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        Hss_SetDen((uint8)d, (uint8)v);
        if (Hss_GetPinInfo((uint8)d, HSS_SIG_DEN, &info))
        {
            shellPrint(shell, "%s DEN=P%u.%u <- %ld (rb=%d)\r\n",
                       Hss_DevName((uint8)d), (unsigned)info.port,
                       (unsigned)info.pin, v, Hss_GetDen((uint8)d));
        }
        return 0;
    }
    if (strcmp(argv[1], "dsel") == 0)
    {
        long d, v;
        Hss_PinInfo info;

        if (argc < 4)
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        d = strtol(argv[2], 0, 0);
        v = strtol(argv[3], 0, 0);
        if (d < 0 || d > 1 || (v != 0 && v != 1))
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        Hss_SetDsel((uint8)d, (uint8)v);
        if (Hss_GetPinInfo((uint8)d, HSS_SIG_DSEL, &info))
        {
            shellPrint(shell, "%s DSEL=P%u.%u <- %ld (rb=%d)\r\n",
                       Hss_DevName((uint8)d), (unsigned)info.port,
                       (unsigned)info.pin, v, Hss_GetDsel((uint8)d));
        }
        return 0;
    }
    if (strcmp(argv[1], "pin") == 0)
    {
        long d, v;
        int sig;

        if (argc < 5)
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        d = strtol(argv[2], 0, 0);
        v = strtol(argv[4], 0, 0);
        sig = Hss_ParseSig(argv[3]);
        if (d < 0 || d > 1 || (v != 0 && v != 1) || sig < 0)
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        if (sig == HSS_SIG_IN0)       { Hss_SetIn((uint8)d, 0, (uint8)v); }
        else if (sig == HSS_SIG_IN1)  { Hss_SetIn((uint8)d, 1, (uint8)v); }
        else if (sig == HSS_SIG_DEN)  { Hss_SetDen((uint8)d, (uint8)v); }
        else                          { Hss_SetDsel((uint8)d, (uint8)v); }
        {
            Hss_PinInfo info;

            if (Hss_GetPinInfo((uint8)d, (uint8)sig, &info))
            {
                shellPrint(shell, "%s %s=P%u.%u <- %ld\r\n", Hss_DevName((uint8)d),
                           argv[3], (unsigned)info.port, (unsigned)info.pin, v);
            }
        }
        return 0;
    }
    if (strcmp(argv[1], "diag") == 0)
    {
        if (argc >= 4)
        {
            uint8 dev, ch;

            if (!Hss_ParseDevCh(shell, argv[2], argv[3], &dev, &ch))
            {
                return -1;
            }
            Hss_DiagOne(shell, dev, ch);
            return 0;
        }
        if (argc >= 3)
        {
            long d = strtol(argv[2], 0, 0);

            if (d < 0 || d > 1)
            {
                Hss_PrintUsage(shell);
                return -1;
            }
            Hss_DiagOne(shell, (uint8)d, 0);
            Hss_DiagOne(shell, (uint8)d, 1);
            return 0;
        }
        {
            uint8 dev, ch;

            for (dev = 0; dev < 2; ++dev)
            {
                for (ch = 0; ch < 2; ++ch)
                {
                    Hss_DiagOne(shell, dev, ch);
                }
            }
            return 0;
        }
    }
    if (strcmp(argv[1], "offall") == 0)
    {
        Hss_AllOff();
        shellPrint(shell, "HSS safe state (U30/U31 IN0/IN1/DEN low, DSEL=ch0)\r\n");
        return 0;
    }
    if (strcmp(argv[1], "status") == 0)
    {
        Hss_PrintStatus(shell);
        return 0;
    }
    if (strcmp(argv[1], "test") == 0)
    {
        return Hss_CmdTest(shell, (argc >= 3) ? argv[2] : 0);
    }
    if (strcmp(argv[1], "sense") == 0)
    {
        /* Read IS average at the current pin state without changing any
         * output; used for off-state/baseline comparison and extra evidence
         * alongside hss test / hss diag. */
        long d = -1;
        long n = 32;

        if (argc >= 3)
        {
            d = strtol(argv[2], 0, 0);
            if (d < 0 || d > 1)
            {
                Hss_PrintUsage(shell);
                return -1;
            }
        }
        if (argc >= 4)
        {
            n = strtol(argv[3], 0, 0);
            if (n < 4 || n > 512)
            {
                shellPrint(shell, "avg out of range (4..512)\r\n");
                return -1;
            }
        }
        if (d < 0)
        {
            Hss_PrintSense(shell, 0, (uint16)n);
            Hss_PrintSense(shell, 1, (uint16)n);
        }
        else
        {
            Hss_PrintSense(shell, (uint8)d, (uint16)n);
        }
        return 0;
    }
    if (strcmp(argv[1], "regs") == 0)
    {
        /* Latch vs IN pin vs IOCR mode / pad driver for the four control
         * ports (P34, P33, P32, P23).  IOCR0/4/12 cover pins 0-3 / 4-7 /
         * 12-15; each PC field is 5 bits at [7:3] of its byte (0x10 =
         * push-pull general output, i.e. register byte 0x80).
         * Only read SFRs that exist for the port's pin count:
         *   P34 pins 0..5  -> IOCR0/IOCR4, PDR0 only (PDR1 TRAPS!)
         *   P32 pins 0..7  -> IOCR0/IOCR4, PDR0 only
         *   P23 pins 0..7  -> IOCR0, PDR0 only
         *   P33 pins 0..15 -> IOCR0/IOCR4/IOCR12, PDR0/PDR1 */
        shellPrint(shell, "P34 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P34.OUT.U,
                   (unsigned long)MODULE_P34.IN.U);
        shellPrint(shell, "P34 IOCR0=0x%08lX IOCR4=0x%08lX PDR0=0x%08lX\r\n",
                   (unsigned long)MODULE_P34.IOCR0.U,
                   (unsigned long)MODULE_P34.IOCR4.U,
                   (unsigned long)MODULE_P34.PDR0.U);
        shellPrint(shell, "P33 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P33.OUT.U,
                   (unsigned long)MODULE_P33.IN.U);
        shellPrint(shell, "P33 IOCR0=0x%08lX IOCR4=0x%08lX IOCR12=0x%08lX\r\n",
                   (unsigned long)MODULE_P33.IOCR0.U,
                   (unsigned long)MODULE_P33.IOCR4.U,
                   (unsigned long)MODULE_P33.IOCR12.U);
        shellPrint(shell, "P33 PDR0=0x%08lX PDR1=0x%08lX\r\n",
                   (unsigned long)MODULE_P33.PDR0.U,
                   (unsigned long)MODULE_P33.PDR1.U);
        shellPrint(shell, "P32 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P32.OUT.U,
                   (unsigned long)MODULE_P32.IN.U);
        shellPrint(shell, "P32 IOCR0=0x%08lX IOCR4=0x%08lX PDR0=0x%08lX\r\n",
                   (unsigned long)MODULE_P32.IOCR0.U,
                   (unsigned long)MODULE_P32.IOCR4.U,
                   (unsigned long)MODULE_P32.PDR0.U);
        shellPrint(shell, "P23 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P23.OUT.U,
                   (unsigned long)MODULE_P23.IN.U);
        shellPrint(shell, "P23 IOCR0=0x%08lX PDR0=0x%08lX\r\n",
                   (unsigned long)MODULE_P23.IOCR0.U,
                   (unsigned long)MODULE_P23.PDR0.U);
        return 0;
    }
    if (strcmp(argv[1], "dbg") == 0)
    {
        /* Legacy settled electrical probe of a P40 pin (P40 is input-only
         * on TC397 LFBGA292; P40 is no longer connected to HSS on rev B). */
        int v;
        uint16 raw;
        float vp;
        long pin = 0;

        if (argc >= 3)
        {
            pin = strtol(argv[2], 0, 0);
            if (pin < 0 || pin > 7)
            {
                shellPrint(shell, "Usage: hss dbg [0..7]\r\n");
                return -1;
            }
        }
        IfxPort_setPinMode(&MODULE_P40, (uint8)pin,
                           IfxPort_Mode_inputNoPullDevice);
        Hss_DelayMs(5);
        v = IfxPort_getPinState(&MODULE_P40, (uint8)pin);
        shellPrint(shell, "P40.%ld inputNoPull(settled): IN=%d\r\n", pin, v);
        IfxPort_setPinMode(&MODULE_P40, (uint8)pin, IfxPort_Mode_inputPullUp);
        Hss_DelayMs(5);
        v = IfxPort_getPinState(&MODULE_P40, (uint8)pin);
        shellPrint(shell, "P40.%ld inputPullUp(settled): IN=%d\r\n", pin, v);
        IfxPort_setPinMode(&MODULE_P40, (uint8)pin, IfxPort_Mode_inputPullDown);
        Hss_DelayMs(5);
        v = IfxPort_getPinState(&MODULE_P40, (uint8)pin);
        shellPrint(shell, "P40.%ld inputPullDown(settled): IN=%d\r\n", pin, v);
        IfxPort_setPinMode(&MODULE_P40, (uint8)pin,
                           IfxPort_Mode_outputPushPullGeneral);
        IfxPort_setPinPadDriver(&MODULE_P40, (uint8)pin,
                                IfxPort_PadDriver_cmosAutomotiveSpeed4);
        IfxPort_setPinHigh(&MODULE_P40, (uint8)pin);
        Hss_DelayMs(10);
        v = IfxPort_getPinState(&MODULE_P40, (uint8)pin);
        if (pin == 0 && Adc_ReadAn24(&raw, &vp))
        {
            shellPrint(shell, "P40.0 outHigh(settled): IN=%d AN24=%5.3fV raw=%4u\r\n",
                       v, (double)vp, (unsigned)raw);
        }
        else
        {
            shellPrint(shell, "P40.%ld outHigh(settled): IN=%d\r\n", pin, v);
        }
        IfxPort_setPinLow(&MODULE_P40, (uint8)pin);
        Hss_DelayMs(10);
        v = IfxPort_getPinState(&MODULE_P40, (uint8)pin);
        shellPrint(shell, "P40.%ld restored to out-low (IN=%d)\r\n", pin, v);
        return 0;
    }
    Hss_PrintUsage(shell);
    return -1;
}

SHELL_EXPORT_CMD(SHELL_CMD_PERMISSION(0) | SHELL_CMD_TYPE(SHELL_TYPE_CMD_MAIN),
                 hss, cmd_hss, HSS revB U30/U31 switch + sense);
