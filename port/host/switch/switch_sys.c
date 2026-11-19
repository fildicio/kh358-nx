/* The implementations behind include/switch_sys.h -- this and win32_shim.c are the only files
 * that include <switch.h> (see that header for why). */
#include "include/switch_sys.h"
#include "include/windows.h"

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
    static char names[4 * 0x40], own[0x40];
    u32 count = 0, sample_rate = 48000, channels = 2;
    PcmFormat format = PcmFormat_Int16;
    AudioOutState state;
    if (R_FAILED(audoutInitialize()) || R_FAILED(audoutListAudioOuts(names, 4, &count)) || count == 0) {
        return 0;
    }
    memcpy(own, names, sizeof(own));
    if (R_FAILED(audoutOpenAudioOut(own, own, sample_rate, channels, &sample_rate, &channels, &format,
                                    &state)) ||
        R_FAILED(audoutStartAudioOut())) {
        return 0;
    }
    return 1;
}

int khdays_switch_sys_audout_append(const void *samples, size_t bytes)
{
    AudioOutBuffer buffer;
    buffer.next = NULL;
    buffer.buffer = (void *)samples;
    buffer.buffer_size = bytes;
    buffer.data_size = bytes;
    buffer.data_offset = 0;
    return R_SUCCEEDED(audoutAppendAudioOutBuffer(&buffer));
}

int khdays_switch_sys_audout_wait(int timeout_ms)
{
    AudioOutBuffer *released = NULL;
    u32 released_count = 0;
    return R_SUCCEEDED(audoutWaitPlayFinish(&released, &released_count,
                                            (u64)timeout_ms * 1000000ull));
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
