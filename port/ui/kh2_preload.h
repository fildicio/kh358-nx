/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_KH2_PRELOAD_H
#define KHDAYS_KH2_PRELOAD_H
#ifdef __cplusplus
extern "C" {
#endif
/* Once a frame (game thread): starts the KH2 art preload when hitch_text is on; forwards its counts. */
void khdays_ui_kh2_preload_poll(unsigned frame);
#ifdef __cplusplus
}
#endif
#endif
