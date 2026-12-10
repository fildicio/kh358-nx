/* compose2d_hwtex.c -- see compose2d_hwtex.h. Everything but the asks and the log is hd_deko3d.c's
 * (hd_hw_tex's images, its handles' table, its record): the 2D asks for its pictures and reads. */
#include "compose2d_hwtex.h"

#include "hd_deko3d.h"
#include "lever.h" /* the log-truth note: the state it ran at beside the state it was asked for */

void log_present(const char *format, ...);

static struct {
    uint32_t took;    /* composes that ran the variant (the window's share of every 300) */
    uint32_t images;  /* the last ask's entries that answered with an image */
} hw2d;

int khdays_hwtex_ask(uint32_t *with_image)
{
    uint32_t entries, have = 0u;
    if (!khdays_hd_nx_images_frame()) {
        return 0;
    }
    entries = khdays_hd_nx_entries();
    for (uint32_t id = 0; id < entries; ++id) {
        DkResHandle handle;
        have += khdays_hd_nx_image(id, &handle) != 0 ? 1u : 0u;
    }
    hw2d.images = have;
    *with_image = have;
    return 1;
}

void khdays_hwtex_sampler_fields(DkSampler *sampler)
{
    /* texelFetch (the exact reads) ignores the sampler; textureLod's one bilinear tap is the
     * variant's whole fetch, the level itself picked by the shader as kd_hd_colour picks it */
    dkSamplerDefaults(sampler);
    sampler->minFilter = DkFilter_Linear;
    sampler->magFilter = DkFilter_Linear;
    sampler->mipFilter = DkMipFilter_None;
    sampler->wrapMode[0] = DkWrapMode_ClampToEdge;
    sampler->wrapMode[1] = DkWrapMode_ClampToEdge;
    sampler->wrapMode[2] = DkWrapMode_ClampToEdge;
}

void khdays_hwtex_sampler(void *descriptor)
{
    DkSampler sampler;
    khdays_hwtex_sampler_fields(&sampler);
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)descriptor, &sampler);
}

void khdays_hwtex_variant_frame(void)
{
    ++hw2d.took;
}

void khdays_hwtex_log(int asked)
{
    /* log truth (lever.h): the state it RAN at (the variant's own count) beside the state it was
     * asked for -- the pre-fix note said "the lever off or ab's off turn" whenever the count was 0,
     * which blamed the lever for a turn that never moved (LEVER_REPORT.md's failure) */
    log_present("gpu2d: hd_hw_tex2d: the variant took %u composes of the last 300; its last ask had "
                "%u of the card's pictures as images, %.1f of the %u MB image block%s",
                hw2d.took, hw2d.images, (double)khdays_hd_nx_images_used() / 1048576.0,
                khdays_hd_nx_images_room() >> 20, khdays_lever_ran_note(asked, hw2d.took));
    hw2d.took = 0u;
}
