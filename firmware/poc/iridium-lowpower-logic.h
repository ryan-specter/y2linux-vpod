/* SPDX-License-Identifier: GPL-2.0-only */
/* Low-battery thresholds for Iridium's clock-only Connect to Power mode. */
#ifndef IRIDIUM_LOWPOWER_LOGIC_H
#define IRIDIUM_LOWPOWER_LOGIC_H

#include <stdbool.h>

#define IR_LP_ENTER_PCT 1
#define IR_LP_RECOVER_PCT 3
#define IR_LP_RECOVER_UV 3600000  /* 3.6 V: leave CTP only when the pack can run */

struct ir_lp_power {
    bool valid;
    int pct;            /* host battery percent, -1 when unknown */
    int uv;             /* BAT0 voltage_now in microvolts, 0 when unknown */
    bool charging;      /* charger source is present */
    bool online;        /* USB/charger online (informational) */
};

static inline bool ir_lp_should_enter(const struct ir_lp_power *p)
{
    return p && p->valid && p->pct >= 0 && p->pct <= IR_LP_ENTER_PCT;
}

static inline bool ir_lp_should_recover(const struct ir_lp_power *p)
{
    return p && p->valid && p->charging &&
           p->pct >= IR_LP_RECOVER_PCT && p->uv >= IR_LP_RECOVER_UV;
}

#endif
