/* Letter-shell hss command: 2x WSTD6020AN high-side switch control + sense.
 *
 *   hss                       status of both devices (GPIO + AN14/AN15 + Iout est)
 *   hss on <dev> <ch>         IN high -> OUT on (dev 0..1, ch 0..1)
 *   hss off <dev> <ch>        IN low  -> OUT off
 *   hss den <dev> <0|1>       diagnostic enable (1 = IS active, 0 = IS Hi-Z)
 *   hss dsel <dev> <0|1>      IS mux address (0 = ch0, 1 = ch1)
 *   hss pin <dev> <sig> <0|1> set one control signal (sig in0/in1/den/dsel)
 *   hss diag [dev [ch]]       turn IN on + DEN=1/DSEL=ch, wait 3ms, read IS
 *   hss offall                all IN low + DEN low (safe state)
 *   hss test [avg]            automated HSS0 fly-wire IO verification matrix
 *   hss regs                  dump P34/P33/P40 OUT/IN/IOCR (GPIO debug)
 *
 * HSS0 (U30) control pins after the 2026-11-27 fly-wire rework:
 *   IN0=P34.3  DEN=P34.4  DSEL=P33.14  IN1=P33.15  (all real GPOs)
 * HSS1 (U31) is still on P40.4..7 = input-only balls, so it cannot be driven.
 *
 * Sense path: IS -> 1K to GND -> Vis = Iis * 1K -> AN14 (HSS0) / AN15 (HSS1).
 * adc convention prints pin (ADC pin voltage) and ext (pin*50/3, 47K+3K).
 * Which node is Vis depends on board wiring, so both hypotheses are printed:
 *   A) ext  = Vis (47K+3K divider between IS node and ADC): Iis = ext/1K
 *   B) pin  = Vis (IS node direct to ADC):                   Iis = pin/1K
 * Iout = K * Iis. At the 26V/500R load (52mA) the datasheet K0 (1560) and the
 * board-schematic note K0 (715) differ by ~2x, so both are shown.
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

/* Average N samples of one AN (1ms apart so each hits a fresh scan round). */
static int Hss_ReadAnAvg(uint8 an, uint8 n, float *rawAvg, float *voltAvg)
{
    uint32 sum = 0;
    uint32 cnt = 0;
    uint16 raw = 0;
    float  v = 0.0f;
    uint8  i;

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
        Hss_DelayMs(1);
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

static void Hss_PrintSense(Shell *shell, uint8 dev, uint8 nAvg)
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
        shellPrint(shell, "HSS%u map: ", (unsigned)dev);
        Hss_PrintPinLine(shell, dev, HSS_SIG_IN0,  "IN0");
        Hss_PrintPinLine(shell, dev, HSS_SIG_DEN,  " DEN");
        Hss_PrintPinLine(shell, dev, HSS_SIG_DSEL, " DSEL");
        Hss_PrintPinLine(shell, dev, HSS_SIG_IN1,  " IN1");
        shellPrint(shell, "  [%s]\r\n",
                   Hss_IsOutputCapable(dev) ? "GPO driven"
                                            : "P40 input-only, cannot drive");
    }
}

static void Hss_PrintDev(Shell *shell, uint8 dev)
{
    int in0  = Hss_GetIn(dev, 0);
    int in1  = Hss_GetIn(dev, 1);
    int den  = Hss_GetDen(dev);
    int dsel = Hss_GetDsel(dev);

    shellPrint(shell, "HSS%u: IN0=%d IN1=%d DEN=%d DSEL=%d (mux->ch%d)%s\r\n",
               (unsigned)dev, in0, in1, den, dsel, (dsel > 0) ? 1 : 0,
               Hss_IsOutputCapable(dev) ? "" : " [not driven]");
    Hss_PrintSense(shell, dev, 8u);
}

static void Hss_PrintStatus(Shell *shell)
{
    shellPrint(shell, "WSTD6020AN x2, IS 1K->GND, AN14=HSS0 AN15=HSS1 (47K+3K net)\r\n");
    Hss_PrintMap(shell);
    Hss_PrintDev(shell, 0);
    Hss_PrintDev(shell, 1);
    shellPrint(shell, "Measured 2026-11-27: 500R @26V -> Iout~52mA -> AN14 raw~1.9,\r\n");
    shellPrint(shell, "i.e. IS net is 47K+3K (ext=Vis) and K0~1400-1560 (datasheet), not 715.\r\n");
}

static void Hss_PrintUsage(Shell *shell)
{
    shellPrint(shell, "Usage:\r\n");
    shellPrint(shell, "  hss                       status (GPIO + AN14/15 + Iout est)\r\n");
    shellPrint(shell, "  hss on <dev> <ch>         IN high (OUT on), dev 0..1 ch 0..1\r\n");
    shellPrint(shell, "  hss off <dev> <ch>        IN low (OUT off)\r\n");
    shellPrint(shell, "  hss den <dev> <0|1>       diagnostic enable\r\n");
    shellPrint(shell, "  hss dsel <dev> <0|1>      IS mux (0=ch0 1=ch1)\r\n");
    shellPrint(shell, "  hss pin <dev> <sig> <0|1> sig=in0/in1/den/dsel\r\n");
    shellPrint(shell, "  hss diag [dev [ch]]       IN on + DEN/DSEL select, 3ms, read IS\r\n");
    shellPrint(shell, "  hss offall                all IN/DEN low (safe)\r\n");
    shellPrint(shell, "  hss test [avg]            HSS0 fly-wire IO verification (default avg=32)\r\n");
    shellPrint(shell, "  hss regs                  dump P34/P33/P40 OUT/IN/IOCR\r\n");
    shellPrint(shell, "  hss dbg [0..7]            P40-only settled electrical probe\r\n");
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
    shellPrint(shell, "--- HSS%u CH%u (IN=1 DEN=1 DSEL=%u, +3ms) ---\r\n",
               (unsigned)dev, (unsigned)ch, (unsigned)ch);
    Hss_PrintSense(shell, dev, 16u);
}

/* ------------------------- hss test matrix ------------------------- */
/* Cases are chosen so every HSS0 control pin gets a differential test that
 * only changes that one signal; AN14 raw is averaged at each point:
 *   DEN  = B - A   (IN0 on, DSEL=0; DEN 0->1 enables IS)
 *   IN0  = B - C   (DEN=1, DSEL=0; IN0 0->1)
 *   IN1  = D - E   (DEN=1, DSEL=1; IN1 0->1)
 *   DSEL = B - F   (IN0 on, DEN=1; DSEL 0->1 selects ch1/IN1 which is off)
 * Each case keeps IN high for only a few tens of ms (loads are 500R @26V). */
typedef struct
{
    uint8 den;
    uint8 dsel;
    uint8 in0;
    uint8 in1;
} Hss_TestCase;

static const Hss_TestCase s_cases[6] =
{
    {0u, 0u, 1u, 0u},   /* A: IN0 on, DEN off -> IS Hi-Z        */
    {1u, 0u, 1u, 0u},   /* B: ch0 on, IS active (reference on)  */
    {1u, 0u, 0u, 0u},   /* C: ch0 off, IS active                */
    {1u, 1u, 0u, 1u},   /* D: ch1 on, IS active (reference on)  */
    {1u, 1u, 0u, 0u},   /* E: ch1 off, IS active                */
    {1u, 1u, 1u, 0u},   /* F: IN0 on but mux selects ch1 (off)  */
};

static void Hss_ApplyCase(uint8 c)
{
    const Hss_TestCase *t = &s_cases[c];

    Hss_SetDen(0, t->den);
    Hss_SetDsel(0, t->dsel);
    Hss_SetIn(0, 0, t->in0);
    Hss_SetIn(0, 1, t->in1);
}

static const char *Hss_Verdict(float delta)
{
    if (delta >= 1.0f)
    {
        return "PASS";
    }
    if (delta >= 0.5f)
    {
        return "MARGINAL";
    }
    return "FAIL";
}

static int Hss_CmdTest(Shell *shell, const char *sAvg)
{
    float raw[6];
    uint8 avg = 32u;
    uint8 i;
    float vbatRaw = 0.0f, vbatPin = 0.0f;
    float vbatExt = 0.0f, d;
    uint8 pass = 0u;

    if (sAvg != 0 && sAvg[0] != 0)
    {
        long n = strtol(sAvg, 0, 0);

        if (n < 4 || n > 200)
        {
            shellPrint(shell, "avg out of range (4..200)\r\n");
            return -1;
        }
        avg = (uint8)n;
    }

    shellPrint(shell, "=== HSS0 fly-wire IO test: IN0=P34.3 DEN=P34.4 DSEL=P33.14 IN1=P33.15 ===\r\n");
    shellPrint(shell, "avg=%u samples/case, 500R loads @VBAT (~52mA), ON pulses are short.\r\n",
               (unsigned)avg);

    Hss_AllOff();
    Hss_DelayMs(5);
    if (Hss_ReadAnAvg(10u, 8u, &vbatRaw, &vbatPin))
    {
        vbatExt = Adc_Div50_3_ToExt(vbatPin);
        shellPrint(shell, "VBAT: AN10 raw=%5.2f pin=%6.3fV ext=%7.3fV\r\n",
                   (double)vbatRaw, (double)vbatPin, (double)vbatExt);
    }

    for (i = 0; i < 6u; ++i)
    {
        Hss_AllOff();
        Hss_DelayMs(2);
        Hss_ApplyCase(i);
        Hss_DelayMs(5);
        if (!Hss_ReadAnAvg(14u, avg, &raw[i], 0))
        {
            raw[i] = -1.0f;
        }
        Hss_AllOff();
        Hss_DelayMs(3);
        shellPrint(shell, "  case %c: DEN=%u DSEL=%u IN0=%u IN1=%u -> AN14 raw=%6.2f\r\n",
                   (char)('A' + i), (unsigned)s_cases[i].den,
                   (unsigned)s_cases[i].dsel, (unsigned)s_cases[i].in0,
                   (unsigned)s_cases[i].in1, (double)raw[i]);
    }

    if (raw[0] < 0.0f || raw[1] < 0.0f || raw[2] < 0.0f ||
        raw[3] < 0.0f || raw[4] < 0.0f || raw[5] < 0.0f)
    {
        shellPrint(shell, "AN14 read failed (NO-DATA), test aborted.\r\n");
        return -1;
    }

    shellPrint(shell, "-- differential results (AN14 raw delta) --\r\n");

    d = raw[1] - raw[0];
    shellPrint(shell, "RESULT HSS0_DEN  P34.4 delta=%7.2f  %s\r\n", (double)d, Hss_Verdict(d));
    if (d >= 1.0f) { ++pass; }

    d = raw[1] - raw[2];
    shellPrint(shell, "RESULT HSS0_IN0  P34.3 delta=%7.2f  %s\r\n", (double)d, Hss_Verdict(d));
    if (d >= 1.0f) { ++pass; }

    d = raw[3] - raw[4];
    shellPrint(shell, "RESULT HSS0_IN1  P33.15 delta=%7.2f %s\r\n", (double)d, Hss_Verdict(d));
    if (d >= 1.0f) { ++pass; }

    d = raw[1] - raw[5];
    shellPrint(shell, "RESULT HSS0_DSEL P33.14 delta=%7.2f %s\r\n", (double)d, Hss_Verdict(d));
    if (d >= 1.0f) { ++pass; }

    shellPrint(shell, "SUMMARY: %u/4 HSS0 control pins PASS (threshold delta>=1.0 raw)\r\n",
               (unsigned)pass);
    Hss_AllOff();
    shellPrint(shell, "All HSS0 outputs back OFF (safe state).\r\n");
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

        if (argc < 4 || !Hss_ParseDevCh(shell, argv[2], argv[3], &dev, &ch))
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        Hss_SetIn(dev, ch, 1);
        shellPrint(shell, "HSS%u CH%u IN=1 req (rb=%d%s)\r\n",
                   (unsigned)dev, (unsigned)ch, Hss_GetIn(dev, ch),
                   Hss_IsOutputCapable(dev) ? "" : "; P40 input-only, no drive");
        return 0;
    }
    if (strcmp(argv[1], "off") == 0)
    {
        uint8 dev, ch;

        if (argc < 4 || !Hss_ParseDevCh(shell, argv[2], argv[3], &dev, &ch))
        {
            Hss_PrintUsage(shell);
            return -1;
        }
        Hss_SetIn(dev, ch, 0);
        shellPrint(shell, "HSS%u CH%u IN=0 req (rb=%d%s)\r\n",
                   (unsigned)dev, (unsigned)ch, Hss_GetIn(dev, ch),
                   Hss_IsOutputCapable(dev) ? "" : "; P40 input-only, no drive");
        return 0;
    }
    if (strcmp(argv[1], "den") == 0)
    {
        long d, v;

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
        shellPrint(shell, "HSS%ld DEN=%ld req (rb=%d%s)\r\n",
                   d, v, Hss_GetDen((uint8)d),
                   Hss_IsOutputCapable((uint8)d) ? "" : "; input-only");
        return 0;
    }
    if (strcmp(argv[1], "dsel") == 0)
    {
        long d, v;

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
        shellPrint(shell, "HSS%ld DSEL=%ld req (rb=%d%s)\r\n",
                   d, v, Hss_GetDsel((uint8)d),
                   Hss_IsOutputCapable((uint8)d) ? "" : "; input-only");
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
                shellPrint(shell, "HSS%ld %s=P%u.%u <- %ld\r\n", d, argv[3],
                           (unsigned)info.port, (unsigned)info.pin, v);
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
        shellPrint(shell, "HSS safe state (IN0/IN1/DEN low; HSS1 stays input-only)\r\n");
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
    if (strcmp(argv[1], "regs") == 0)
    {
        /* Latch vs IN pin vs IOCR mode for the three control ports.
         * IOCR0/4/12 cover pins 0-3 / 4-7 / 12-15 of each port.
         * One register group per line so a faulting SFR access can be
         * localized (P33/P34 don't have every PDR/pull register writable
         * in all packages; read them last and defensively). */
        shellPrint(shell, "P34 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P34.OUT.U,
                   (unsigned long)MODULE_P34.IN.U);
        shellPrint(shell, "P34 IOCR0=0x%08lX IOCR4=0x%08lX\r\n",
                   (unsigned long)MODULE_P34.IOCR0.U,
                   (unsigned long)MODULE_P34.IOCR4.U);
        shellPrint(shell, "P33 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P33.OUT.U,
                   (unsigned long)MODULE_P33.IN.U);
        shellPrint(shell, "P33 IOCR12=0x%08lX\r\n",
                   (unsigned long)MODULE_P33.IOCR12.U);
        shellPrint(shell, "P40 OUT=0x%08lX IN=0x%08lX\r\n",
                   (unsigned long)MODULE_P40.OUT.U,
                   (unsigned long)MODULE_P40.IN.U);
        shellPrint(shell, "P40 IOCR0=0x%08lX IOCR4=0x%08lX\r\n",
                   (unsigned long)MODULE_P40.IOCR0.U,
                   (unsigned long)MODULE_P40.IOCR4.U);
        /* NOTE: P34 only has pins 0..5, so P34.PDR1 is NOT implemented on
         * this package: reading it raises a bus-error trap that hangs the
         * CPU (found 2026-11-27 while adding this command). Only read
         * PDR registers that exist: P34.PDR0 (pins 0-7) and P33.PDR0/PDR1. */
        shellPrint(shell, "P34 PDR0=0x%08lX\r\n",
                   (unsigned long)MODULE_P34.PDR0.U);
        shellPrint(shell, "P33 PDR0=0x%08lX PDR1=0x%08lX\r\n",
                   (unsigned long)MODULE_P33.PDR0.U,
                   (unsigned long)MODULE_P33.PDR1.U);
        return 0;
    }
    if (strcmp(argv[1], "dbg") == 0)
    {
        /* Settled electrical probe of a P40 pin (HSS1 only; P40 is
         * input-only so outHigh/outLow show no ball movement). */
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
                 hss, cmd_hss, HSS0/1 switch + sense);