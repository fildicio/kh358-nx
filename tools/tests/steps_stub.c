/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* runtime/core/phases.h's step timer for the host tests that do not link phases.c: nothing timed. */
#include "../../port/runtime/core/phases.h"
void khdays_steps_begin(KhdaysSteps *s) { (void)s; }
void khdays_steps_step(KhdaysSteps *s, const char *name) { (void)s; (void)name; }
void khdays_steps_end(KhdaysSteps *s, const char *what, double ms) { (void)s; (void)what; (void)ms; }
