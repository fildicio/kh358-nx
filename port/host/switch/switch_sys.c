/* The implementations behind include/switch_sys.h -- this and win32_shim.c are the only files
 * that include <switch.h> (see that header for why). */
#include "include/switch_sys.h"
#include "include/windows.h"

/* present_deko3d.cpp: on the Switch stderr reaches no console, this reaches the SD card. */
void log_present(const char *format, ...);

#include <stdlib.h>
#include <string.h>
#include <switch.h>

static PadState pad;

int khdays_switch_sys_pad_init(void)
{
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    padUpdate(&pad);
    return 1;
}

void khdays_switch_sys_pad_update(void)
{
    padUpdate(&pad);
}

uint64_t khdays_switch_sys_pad_buttons(void)
{
    const u64 down = padGetButtons(&pad);
    uint64_t keys = 0;
    if (down & HidNpadButton_A) {
        keys |= KHDAYS_SWITCH_BTN_A;
    }
    if (down & HidNpadButton_B) {
        keys |= KHDAYS_SWITCH_BTN_B;
    }
    if (down & HidNpadButton_X) {
        keys |= KHDAYS_SWITCH_BTN_X;
    }
    if (down & HidNpadButton_Y) {
        keys |= KHDAYS_SWITCH_BTN_Y;
    }
    if (down & HidNpadButton_Plus) {
        keys |= KHDAYS_SWITCH_BTN_PLUS;
    }
    if (down & HidNpadButton_Minus) {
        keys |= KHDAYS_SWITCH_BTN_MINUS;
    }
    if (down & HidNpadButton_L) {
        keys |= KHDAYS_SWITCH_BTN_L;
    }
    if (down & HidNpadButton_R) {
        keys |= KHDAYS_SWITCH_BTN_R;
    }
    if (down & HidNpadButton_AnyUp) {
        keys |= KHDAYS_SWITCH_BTN_UP;
    }
    if (down & HidNpadButton_AnyDown) {
        keys |= KHDAYS_SWITCH_BTN_DOWN;
    }
    if (down & HidNpadButton_AnyLeft) {
        keys |= KHDAYS_SWITCH_BTN_LEFT;
    }
    if (down & HidNpadButton_AnyRight) {
        keys |= KHDAYS_SWITCH_BTN_RIGHT;
    }
    return keys;
}

void khdays_switch_sys_pad_stick(int which, int32_t *x, int32_t *y)
{
    const HidAnalogStickState stick = padGetStickPos(&pad, (unsigned)which);
    *x = stick.x;
    *y = stick.y;
}

int khdays_switch_sys_touch(int32_t *x, int32_t *y)
{
    HidTouchScreenState screen;
    if (hidGetTouchScreenStates(&screen, 1) == 0 || screen.count <= 0) {
        return 0;
    }
    *x = (int32_t)screen.touches[0].x;
    *y = (int32_t)screen.touches[0].y;
    return 1;
}

int khdays_switch_sys_audout_open(void)
{
    static char names[4 * 0x40];
    u32 count = 0;
    if (R_FAILED(audoutInitialize())) {
        return 0;
    }
    /* audoutInitialize has already opened the device: with an empty name the service takes its
     * default, and libnx binds the buffer-released event to THAT session. A second
     * audoutOpenAudioOut -- as this once did, trying each listed name -- would replace the
     * session the appends go to while the event stayed bound to the first, whose queue is
     * never touched; the one device this console lists is 'DeviceOut' either way, so the names
     * are only counted, to say what the service offered. What the default open negotiated
     * goes with them: the rate, the channels and the format the service actually chose. */
    (void)audoutListAudioOuts(names, 4, &count);
    audoutSetAudioOutVolume(1.0f); /* [6.0.0+]; the service's own default is not assumed */
    {
        float volume = -1.0f;
        audoutGetAudioOutVolume(&volume);
        log_present("audout: %u listed, the default opened at %u Hz, %u channels, format %d, "
                    "volume %.2f",
                    count, audoutGetSampleRate(), audoutGetChannelCount(),
                    (int)audoutGetPcmFormat(), volume);
    }
    return 1;
}

/* The service is started only after the queue holds its lead (the official order, and the one
 * every working audout user keeps): khdays_switch_sys_audout_start from the sound thread. */
int khdays_switch_sys_audout_start(void)
{
    return R_SUCCEEDED(audoutStartAudioOut());
}

/* The service knows each buffer by the address of its AudioOutBuffer (the u64 BufferClientPtr
 * libnx passes along), so one struct per buffer in flight, alive until the buffer is released --
 * a struct made on the stack would die at return and give every buffer the same id. The sound
 * thread keeps no more than eight in flight, so eight describe them all. */
static AudioOutBuffer describe[8];
static unsigned describe_next;
static unsigned append_fails;

int khdays_switch_sys_audout_append(const void *samples, size_t bytes)
{
    AudioOutBuffer *const buffer = &describe[describe_next % 8];
    buffer->next = NULL;
    buffer->buffer = (void *)samples;
    /* The audout.h contract: buffer_size names the whole buffer, aligned to 0x1000 -- the pages
     * the sound thread fills are exactly that, and the service accepted the raw 960-byte span
     * while every console played silence, so the span it plays is taken as the aligned one.
     * data_size is what the pass actually made; the page's tail is zeroed with it. */
    buffer->buffer_size = (bytes + 0xfffull) & ~0xfffull;
    buffer->data_size = bytes;
    buffer->data_offset = 0;
    if (R_FAILED(audoutAppendAudioOutBuffer(buffer))) {
        ++append_fails;
        return 0;
    }
    ++describe_next;
    return 1;
}

/* How many buffers the service gave back (0 when none did in the time); the caller frees as
 * many, so a wait that returns several is not left half-counted. */
int khdays_switch_sys_audout_wait(int timeout_ms)
{
    AudioOutBuffer *released = NULL;
    u32 released_count = 0;
    if (R_FAILED(audoutWaitPlayFinish(&released, &released_count,
                                       (u64)timeout_ms * 1000000ull))) {
        return 0;
    }
    return released_count > 8 ? 8 : (int)released_count;
}

/* The health line's own look at the service (the sound thread's line, every few seconds): how
 * far playback has advanced at the service itself -- a count that stands still while the mix
 * has a peak names the session, not the route -- how many buffers it holds, and how many
 * appends it refused. */
void khdays_switch_sys_audout_health(unsigned long long *played, unsigned *in_flight,
                                     unsigned *fails)
{
    u64 count = 0;
    u32 queued = 0;
    if (played != NULL) {
        *played = R_SUCCEEDED(audoutGetAudioOutPlayedSampleCount(&count)) ? count : 0;
    }
    if (in_flight != NULL) {
        *in_flight = R_SUCCEEDED(audoutGetAudioOutBufferCount(&queued)) ? queued : 0;
    }
    if (fails != NULL) {
        *fails = append_fails;
    }
}

void *khdays_switch_sys_event_create(void)
{
    return khdays_switch_event_create(0);
}

void khdays_switch_sys_event_set(void *event)
{
    khdays_switch_event_set(event);
}

int khdays_switch_sys_event_wait(void *event, unsigned timeout_ms)
{
    return khdays_switch_wait_one(event, timeout_ms) == WAIT_OBJECT_0;
}
