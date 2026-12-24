/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* io_guard.c without Windows' exception handling: on the PC the DS's register addresses and every
 * address outside the window are unmapped, so an access the port did not rewrite stops the game
 * naming the register. The Switch's window is one flat mapping, so those addresses have memory;
 * the guard has nothing to catch. The rewrite covers every register access (prepare.py checks
 * each one), so nothing reaches them: this stays empty, not papering over a path that remains. */
#include "../../runtime/core/runtime.h"

void khdays_io_guard_init(void)
{
}
