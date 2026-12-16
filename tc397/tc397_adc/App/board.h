#ifndef BOARD_H
#define BOARD_H

/* Board revision from SCU_CHIPID (TC397XX 292pin bench boards).
 *
 * Both boards are TC397XX-256F300S BD with CHREV=0x13.  The practical
 * ChipID readings differ in VART (bit 29):
 *   rev A old board : 0xAF239793 -> base 0xAF019793
 *   rev B new board : 0x8F239793 -> base 0x8F019793
 * Datasheet addendum v1.5 Table 1 lists 0x8F019793 for SAL-TC397XP-256F300S BD.
 * UCODE (bits [23:17]) is not part of the chip identity (datasheet: default 0,
 * in practice 0x11 -> 0x220000 on both boards), so it is masked out before
 * comparison.  Unknown IDs fall back to "unknown" instead of failing. */
#define BOARD_CHIPID_UCODE_MSK   (0x7Fu << 17)
#define BOARD_CHIPID_KEY(id)     ((uint32)(id) & ~BOARD_CHIPID_UCODE_MSK)
#define BOARD_CHIPID_REV_A       (0xAF239793u)
#define BOARD_CHIPID_REV_B       (0x8F239793u)
#define BOARD_CHIPID_REV_A_BASE  (0xAF019793u)
#define BOARD_CHIPID_REV_B_BASE  (0x8F019793u)

#include "Ifx_Types.h"
#include "IfxScu_reg.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum
{
    Board_Rev_Unknown = 0,
    Board_Rev_A,
    Board_Rev_B
} Board_Rev;

static inline Board_Rev Board_Detect(uint32 chipId)
{
    uint32 key = BOARD_CHIPID_KEY(chipId);
    if (key == BOARD_CHIPID_REV_B_BASE)
    {
        return Board_Rev_B;
    }
    if (key == BOARD_CHIPID_REV_A_BASE)
    {
        return Board_Rev_A;
    }
    return Board_Rev_Unknown;
}

static inline const char *Board_RevName(uint32 chipId)
{
    switch (Board_Detect(chipId))
    {
        case Board_Rev_A: return "rev A";
        case Board_Rev_B: return "rev B";
        default:          return "unknown";
    }
}

static inline const char *Board_PartName(uint32 chipId)
{
    switch (Board_Detect(chipId))
    {
        case Board_Rev_A: return "SAK-TC397XX-256F300S BD";
        case Board_Rev_B: return "SAL-TC397XXP-256F300S BD";
        default:          return "unknown part";
    }
}

#ifdef __cplusplus
}
#endif

#endif /* BOARD_H */
