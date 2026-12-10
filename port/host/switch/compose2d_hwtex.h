/* compose2d_hwtex.h -- hd_hw_tex2d: the 2D compose's side of hd_deko3d.c's HD images.
 *
 * The 2D's biggest cost is kd_hd_colour's own SSBO walk (the level walk and its 4-16 dependent texel
 * reads a call, per DS dot and again at each of a dot's places). The variant compose2d_split_empty_hw
 * reads the same pictures as deko3d images through bindless handles instead -- one textureLod in
 * place of the walk -- and the images are hd_deko3d.c's own (hd_hw_tex's, the 3D's and the 2D's one
 * set: the copies, the slots, the handles' table all shared, the 2D only asks for its pictures).
 * A picture with no image answers 0 in the table and the shader's own SSBO walk runs: never garbage.
 *
 * The 2D's own pieces live here (its own file so the 3D's branch merges clean): the asks -- every
 * replacement the card holds, so every picture the frame's HD maps or elements could name has a
 * current handle -- and the log. compose2d_deko3d.c calls khdays_hwtex_ask once a compose that will
 * take the variant, then khdays_hd_nx_images_record (hd_deko3d.c's, with the compose's own
 * descriptors copied in) before its dispatches.
 */
#ifndef KHDAYS_COMPOSE2D_HWTEX_H
#define KHDAYS_COMPOSE2D_HWTEX_H

#include <deko3d.h>

/* One compose's asks (call only when the variant is this compose's pick, after khdays_hd_nx_sync):
 * hd_deko3d.c's frame epoch, then every entry asked for so the handles' table is current for all of
 * them. Returns 0 when the images are off or out of memory (the compose must not pick the variant
 * this frame); `with_image` how many entries answered with one. */
int khdays_hwtex_ask(uint32_t *with_image);

/* The variant's sampler, at the compose's open (into the sampler set's second slot, binding it as
 * a one-slot set makes it slot 0 for the variant's dispatches): linear, clamp to edge, the level
 * picked by the shader (textureLod), as kd_hd_colour's own area read. hd_deko3d.c's images' handles
 * name sampler 0; the compose's texcache (when on) keeps the set's first slot, its own nearest.
 * _fields is the choice itself (the host test asserts it). */
void khdays_hwtex_sampler(void *descriptor);
void khdays_hwtex_sampler_fields(DkSampler *sampler);

/* The log, every 300 composes (the gpu2d block): the pictures as images, the composes the variant
 * took -- the state it RAN at -- beside `asked`, the state the lever was on (lever.h's note keeps
 * the two apart: "off" never hides a turn that never moved). The images' own MB are
 * hd_deko3d.c's line. */
void khdays_hwtex_variant_frame(void);
void khdays_hwtex_log(int asked);

#endif
