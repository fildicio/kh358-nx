/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dwmapi.h for the Switch build (port/host/switch): the composition timing the DS's clock locks
 * itself to (runtime/core/clock.c) is the console's display -- a fixed 60 Hz -- so the timing
 * info says exactly that, from the same counter the clock reads. Only the fields the clock uses
 * are defined. */
#ifndef KHDAYS_SWITCH_DWMAPI_H
#define KHDAYS_SWITCH_DWMAPI_H

#include <windows.h>

typedef struct DWM_TIMING_INFO {
    UINT cbSize;
    UINT rateRefreshUiNumerator;
    UINT rateRefreshUiDenominator;
    QPC_TIME qpcRefreshPeriod; /* the display's refresh period, in the counter's ticks */
    UINT compositionRate;
    QPC_TIME qpcVBlank; /* the last refresh's time, in the counter's ticks */
    /* the rest of Windows' structure is not read */
} DWM_TIMING_INFO;

HRESULT DwmGetCompositionTimingInfo(void *unused, DWM_TIMING_INFO *info);

#endif
