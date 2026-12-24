/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The port's overlay screens on the Switch (screens_deko3d.cpp): drawn natively on deko3d, each
 * screen's SDL calls recorded into the present's own frame list, over the one-screen picture, as
 * the PC's window.c "redraw" draws them over its picture. Window's thread only, and only inside
 * present_deko3d.cpp's khdays_present_one_gpu -- between the picture's draw and the list's submit.
 * The stages the screens replace entirely (their backdrops are opaque) may leave the picture
 * unseen; that is how the PC shows them too. */
#ifndef KHDAYS_SCREENS_DEKO3D_H
#define KHDAYS_SCREENS_DEKO3D_H

#include <deko3d.hpp>

/* One overlay pass. `framebuffer` is the swapchain image the picture was drawn into (re-bound
 * after a screen drew into a texture of its own), `staging` the present's staging slot whose fence
 * also covers this pass's vertex arena and upload staging (the same three-slot cycle). */
void khdays_screens_overlay(dk::Device &device, dk::Queue &queue, dk::CmdBuf &cmdbuf,
                            const dk::Image &framebuffer, unsigned staging);

/* The one switch-off besides not staging the mods: sdmc:/switch/khdays/noscreens, looked for once
 * (the dslayout/twoscreens flags' pattern -- a console that shows the screens wrong needs no
 * rebuild, and no file edit, to go back). */
int khdays_screens_enabled(void);

#endif
