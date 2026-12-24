/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* SDL3/SDL.h for the Switch build (port/host/switch): the small SDL surface the port's portable
 * sources use, over libnx and pthreads. Only on the include path of the KHDAYS_SWITCH build.
 *
 * What is NOT here on purpose: windows, gamepads, audio devices -- the Switch host
 * layer (window_switch.c, present_deko3d.c, sound_output_switch.c) is its own implementation of
 * host/app/host.h and needs no SDL. The renderers ARE here now: the port's overlay screens
 * (host/screens) draw through them onto deko3d (screens_deko3d.cpp). SDL_Gamepad handles stay
 * NULL: the pad's buttons reach the game through the host snapshot, as on the PC. */
#ifndef KHDAYS_SWITCH_SDL3_SHIM_H
#define KHDAYS_SWITCH_SDL3_SHIM_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SDLCALL

typedef uint8_t Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef int8_t Sint8;
typedef int32_t Sint32;
typedef uint64_t Uint64;
typedef int64_t Sint64;
typedef int SDL_bool;
typedef Uint64 SDL_ThreadID;
typedef Uint64 SDL_Time;

#define SDL_TRUE 1
#define SDL_FALSE 0
#define SDL_MAX_SINT16 32767
#define SDL_MIN_SINT16 -32768

/* --- Atomics --- */
typedef struct SDL_AtomicInt {
    int value;
} SDL_AtomicInt;

int SDL_GetAtomicInt(SDL_AtomicInt *a);
int SDL_SetAtomicInt(SDL_AtomicInt *a, int value);
int SDL_AddAtomicInt(SDL_AtomicInt *a, int value);
SDL_bool SDL_CompareAndSwapAtomicInt(SDL_AtomicInt *a, int old_value, int new_value);
#define SDL_GetAtomicPointer(a) (*(void *volatile *)(a))
#define SDL_SetAtomicPointer(a, value) (*(void *volatile *)(a) = (value))
#define SDL_CompareAndSwapAtomicPointer(a, old_value, new_value)                                                       \
    (__sync_bool_compare_and_swap((void *volatile *)(a), (old_value), (new_value)) ? SDL_TRUE : SDL_FALSE)

/* --- Init states (SDL_ShouldInit / SDL_SetInitialized) --- */
typedef struct SDL_InitState {
    SDL_AtomicInt status;
} SDL_InitState;
SDL_bool SDL_ShouldInit(SDL_InitState *state);
void SDL_SetInitialized(SDL_InitState *state, SDL_bool status);

/* --- Mutexes --- */
typedef struct SDL_Mutex {
    pthread_mutex_t mutex;
} SDL_Mutex;
SDL_Mutex *SDL_CreateMutex(void);
void SDL_DestroyMutex(SDL_Mutex *mutex);
void SDL_LockMutex(SDL_Mutex *mutex);
void SDL_UnlockMutex(SDL_Mutex *mutex);
#define SDL_MUTEX_MAXWAIT 0

/* --- Conditions --- (onescreen.c's Moogle-Shop compose thread) --- */
typedef struct SDL_Condition {
    pthread_cond_t cond;
} SDL_Condition;
SDL_Condition *SDL_CreateCondition(void);
void SDL_DestroyCondition(SDL_Condition *cond);
void SDL_SignalCondition(SDL_Condition *cond);
void SDL_WaitCondition(SDL_Condition *cond, SDL_Mutex *mutex);

/* --- Semaphores --- */
typedef struct SDL_Semaphore {
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    unsigned count;
} SDL_Semaphore;
SDL_Semaphore *SDL_CreateSemaphore(unsigned count);
void SDL_DestroySemaphore(SDL_Semaphore *sem);
void SDL_SignalSemaphore(SDL_Semaphore *sem);
SDL_bool SDL_WaitSemaphoreTimeout(SDL_Semaphore *sem, Sint32 ms);

/* --- Threads --- */
typedef int (*SDL_ThreadFunction)(void *data);
typedef struct SDL_Thread {
    pthread_t thread;
    SDL_ThreadFunction fn;
    void *data;
    int status;
    int core; /* the core it is pinned to (sdl3_shim.c) */
} SDL_Thread;
SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn, const char *name, void *data);
void SDL_WaitThread(SDL_Thread *thread, int *status);
void SDL_DetachThread(SDL_Thread *thread);
SDL_ThreadID SDL_GetCurrentThreadID(void);

/* --- The clock --- */
Uint64 SDL_GetTicks(void);        /* milliseconds */
Uint64 SDL_GetTicksNS(void);     /* nanoseconds */
Uint64 SDL_GetPerformanceCounter(void);
Uint64 SDL_GetPerformanceFrequency(void);

/* --- Paths and files --- */
typedef struct SDL_Locale {
    const char *language;
    const char *country;
} SDL_Locale;
SDL_Locale **SDL_GetPreferredLocales(int *count);
typedef struct SDL_PathInfo {
    Uint64 size;
    SDL_bool exists;
} SDL_PathInfo;
const char *SDL_GetBasePath(void);
SDL_bool SDL_GetPathInfo(const char *path, SDL_PathInfo *info);
void *SDL_LoadFile(const char *path, size_t *size);

/* --- Audio streams: the theater's music (host/movies/theater_music.c) plays each track on a
 * stream of its own, as the PC's SDL3 does on a device. Here the streams are their own small
 * shape (music_stream.c): each stream's feed callback decodes on a thread of its own -- never
 * the sound thread -- and the sound thread adds what the streams hold to every buffer it makes
 * (khdays_music_stream_mix, sound_output_switch.c), as it adds the HD video's own sound. A
 * stream opens paused, as SDL3's do, and runs on SDL_ResumeAudioStreamDevice. Only interleaved
 * floats (SDL_AUDIO_F32) of one or two channels are taken; they are resampled to the device's
 * 48 kHz stereo as they are put in, so the mix is one gain and an add per frame. */
typedef Uint32 SDL_AudioFormat;
#define SDL_AUDIO_F32 ((SDL_AudioFormat)0x1220u) /* 32-bit floats, interleaved */
typedef Uint32 SDL_AudioDeviceID;
#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK ((SDL_AudioDeviceID)0xFFFFFFFFu)
typedef struct SDL_AudioSpec {
    SDL_AudioFormat format;
    int channels;
    int freq;
} SDL_AudioSpec;
typedef struct SDL_AudioStream SDL_AudioStream;
typedef void (SDLCALL *SDL_AudioStreamCallback)(void *userdata, SDL_AudioStream *stream, int additional_amount,
                                                int total_amount);
SDL_AudioStream *SDL_OpenAudioDeviceStream(SDL_AudioDeviceID devid, const SDL_AudioSpec *spec,
                                           SDL_AudioStreamCallback callback, void *userdata);
SDL_bool SDL_PutAudioStreamData(SDL_AudioStream *stream, const void *buf, int len);
SDL_bool SDL_SetAudioStreamGain(SDL_AudioStream *stream, float gain);
SDL_bool SDL_PauseAudioStreamDevice(SDL_AudioStream *stream);
SDL_bool SDL_ResumeAudioStreamDevice(SDL_AudioStream *stream);
void SDL_DestroyAudioStream(SDL_AudioStream *stream);

/* --- Shared objects: the Switch loads no libraries (native plugins are built in or off) --- */
typedef void *SDL_SharedObject;
void *SDL_LoadObject(const char *name);
void *SDL_LoadFunction(void *handle, const char *name);
void SDL_UnloadObject(void *handle);

/* --- Surfaces, renderers and events ---
 *
 * The renderer side was "not here on purpose" until the port's overlay screens came over
 * (host/screens/*, drawn natively on deko3d by screens_deko3d.cpp): their SDL calls are
 * implemented there, against this header's declarations, recording into the present's own
 * command list. The Switch's host layer itself (window_switch.c, present_deko3d.cpp) still
 * needs none of it. SDL_Gamepad handles stay NULL: the pad's buttons reach the game through
 * the host snapshot, as on the PC. */
typedef union SDL_Event SDL_Event;
typedef struct SDL_GPUDevice SDL_GPUDevice; /* gfx_render.h's open() names it; never made here */
typedef struct SDL_Window SDL_Window;
typedef struct SDL_FRect {
    float x, y, w, h;
} SDL_FRect;
typedef struct SDL_Point {
    int x, y;
} SDL_Point;
typedef struct SDL_FPoint {
    float x, y;
} SDL_FPoint;
typedef struct SDL_FColor {
    float r, g, b, a;
} SDL_FColor;
typedef struct SDL_Rect {
    int x, y, w, h;
} SDL_Rect;
typedef enum SDL_PixelFormat {
    SDL_PIXELFORMAT_RGBA32,      /* the facade's own; every texture is made this */
    SDL_PIXELFORMAT_ARGB8888,
    SDL_PIXELFORMAT_XRGB8888
} SDL_PixelFormat;
typedef enum SDL_TextureAccess { SDL_TEXTUREACCESS_STATIC, SDL_TEXTUREACCESS_STREAMING, SDL_TEXTUREACCESS_TARGET } SDL_TextureAccess;
typedef Uint32 SDL_BlendMode;   /* SDL_BLENDMODE_*, or one SDL_ComposeCustomBlendMode made */
#define SDL_BLENDMODE_NONE 0u
#define SDL_BLENDMODE_BLEND 1u
#define SDL_BLENDMODE_ADD 2u
#define SDL_BLENDMODE_ADD_PREMULTIPLIED 3u
#define SDL_BLENDMODE_BLEND_PREMULTIPLIED 4u
#define SDL_BLENDMODE_INVALID 0xFFFFFFFFu
typedef enum SDL_BlendOperation {
    SDL_BLENDOPERATION_ADD = 1,
    SDL_BLENDOPERATION_SUBTRACT,
    SDL_BLENDOPERATION_REV_SUBTRACT
} SDL_BlendOperation;
typedef enum SDL_BlendFactor {
    SDL_BLENDFACTOR_ZERO = 1,
    SDL_BLENDFACTOR_ONE,
    SDL_BLENDFACTOR_SRC_COLOR,
    SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
    SDL_BLENDFACTOR_SRC_ALPHA,
    SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
    SDL_BLENDFACTOR_DST_COLOR,
    SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR,
    SDL_BLENDFACTOR_DST_ALPHA,
    SDL_BLENDFACTOR_ONE_MINUS_DST_ALPHA
} SDL_BlendFactor;
SDL_BlendMode SDL_ComposeCustomBlendMode(SDL_BlendFactor srcColorFactor, SDL_BlendFactor dstColorFactor,
                                         SDL_BlendOperation colorOperation, SDL_BlendFactor srcAlphaFactor,
                                         SDL_BlendFactor dstAlphaFactor, SDL_BlendOperation alphaOperation);
typedef enum SDL_ScaleMode { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR, SDL_SCALEMODE_PIXELART } SDL_ScaleMode;
typedef enum SDL_FlipMode { SDL_FLIP_NONE, SDL_FLIP_HORIZONTAL, SDL_FLIP_VERTICAL } SDL_FlipMode;
typedef enum SDL_TextureAddressMode { SDL_TEXTURE_ADDRESS_AUTO, SDL_TEXTURE_ADDRESS_WRAP, SDL_TEXTURE_ADDRESS_CLAMP } SDL_TextureAddressMode;
typedef enum SDL_RendererLogicalPresentation {
    SDL_LOGICAL_PRESENTATION_DISABLED,
    SDL_LOGICAL_PRESENTATION_LETTERBOX
} SDL_RendererLogicalPresentation;
typedef struct SDL_Texture SDL_Texture;      /* screens_deko3d.cpp's */
typedef struct SDL_Renderer SDL_Renderer;    /* the facade's own one, passed to every screen */
typedef struct SDL_Surface {
    Uint32 flags;
    SDL_PixelFormat format;
    int w, h;
    intptr_t pitch;
    void *pixels;
    int refcount;
    void *reserved; /* the facade's: set when it owns the pixels */
} SDL_Surface;
typedef struct SDL_Vertex {
    SDL_FPoint position;
    SDL_FColor color;
    SDL_FPoint tex_coord;
} SDL_Vertex;
typedef struct SDL_IOStream SDL_IOStream;
#define SDL_IO_SEEK_SET 0
#define SDL_BUTTON_LEFT 1

/* --- Renderers: the port's overlay screens' SDL calls, implemented by screens_deko3d.cpp --- */
SDL_Texture *SDL_CreateTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_TextureAccess access,
                               int w, int h);
SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *renderer, SDL_Surface *surface);
int SDL_UpdateTexture(SDL_Texture *texture, const void *rect, const void *pixels, int pitch);
void SDL_DestroyTexture(SDL_Texture *texture);
int SDL_SetTextureBlendMode(SDL_Texture *texture, SDL_BlendMode mode);
int SDL_SetTextureScaleMode(SDL_Texture *texture, SDL_ScaleMode mode);
int SDL_SetTextureAlphaMod(SDL_Texture *texture, Uint8 alpha);
int SDL_SetTextureAlphaModFloat(SDL_Texture *texture, float alpha);
int SDL_SetTextureColorMod(SDL_Texture *texture, Uint8 r, Uint8 g, Uint8 b);
int SDL_SetTextureColorModFloat(SDL_Texture *texture, float r, float g, float b);
SDL_bool SDL_GetTextureSize(SDL_Texture *texture, float *w, float *h);
void SDL_SetRenderDrawBlendMode(SDL_Renderer *renderer, SDL_BlendMode mode);
SDL_bool SDL_GetRenderDrawBlendMode(SDL_Renderer *renderer, SDL_BlendMode *mode);
void SDL_SetRenderDrawColor(SDL_Renderer *renderer, Uint8 r, Uint8 g, Uint8 b, Uint8 a);
void SDL_SetRenderDrawColorFloat(SDL_Renderer *renderer, float r, float g, float b, float a);
SDL_bool SDL_GetRenderDrawColor(SDL_Renderer *renderer, Uint8 *r, Uint8 *g, Uint8 *b, Uint8 *a);
void SDL_SetRenderLogicalPresentation(SDL_Renderer *renderer, int w, int h,
                                      SDL_RendererLogicalPresentation mode);
void SDL_GetRenderLogicalPresentation(SDL_Renderer *renderer, int *w, int *h,
                                       SDL_RendererLogicalPresentation *mode);
SDL_bool SDL_SetRenderClipRect(SDL_Renderer *renderer, const SDL_Rect *rect);
SDL_bool SDL_GetRenderClipRect(SDL_Renderer *renderer, SDL_Rect *rect);
SDL_bool SDL_RenderClipEnabled(SDL_Renderer *renderer);
SDL_bool SDL_SetRenderTarget(SDL_Renderer *renderer, SDL_Texture *texture);
SDL_Texture *SDL_GetRenderTarget(SDL_Renderer *renderer);
SDL_bool SDL_GetCurrentRenderOutputSize(SDL_Renderer *renderer, int *w, int *h);
SDL_Window *SDL_GetRenderWindow(SDL_Renderer *renderer);
int SDL_RenderClear(SDL_Renderer *renderer);
SDL_bool SDL_RenderFillRect(SDL_Renderer *renderer, const SDL_FRect *rect);
SDL_bool SDL_RenderTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_FRect *srcrect,
                           const SDL_FRect *dstrect);
SDL_bool SDL_RenderTextureRotated(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_FRect *srcrect,
                                   const SDL_FRect *dstrect, double angle, const SDL_FPoint *center,
                                   SDL_FlipMode flip);
SDL_bool SDL_RenderGeometry(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_Vertex *vertices,
                            int num_vertices, const int *indices, int num_indices);
SDL_Surface *SDL_RenderReadPixels(SDL_Renderer *renderer, const SDL_Rect *rect);
void SDL_SetRenderTextureAddressMode(SDL_Renderer *renderer, SDL_TextureAddressMode modeX,
                                     SDL_TextureAddressMode modeY);
SDL_bool SDL_RenderCoordinatesFromWindow(SDL_Renderer *renderer, float window_x, float window_y,
                                          float *x, float *y);
typedef enum SDL_GamepadButton {
    SDL_GAMEPAD_BUTTON_INVALID = -1,
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT,
    SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
    SDL_GAMEPAD_BUTTON_DPAD_UP,
    SDL_GAMEPAD_BUTTON_DPAD_DOWN
} SDL_GamepadButton;

/* --- Events: the Switch has no SDL pump; the shapes the screens' code names compile --- */
typedef enum SDL_Scancode {
    SDL_SCANCODE_UNKNOWN = 0,
    SDL_SCANCODE_ESCAPE,
    SDL_SCANCODE_RETURN,
    SDL_SCANCODE_KP_ENTER,
    SDL_SCANCODE_BACKSPACE,
    SDL_SCANCODE_LEFT,
    SDL_SCANCODE_RIGHT,
    SDL_SCANCODE_UP,
    SDL_SCANCODE_DOWN
} SDL_Scancode;
#define SDL_EVENT_FIRST 0u
#define SDL_EVENT_LAST 0x7FFFu
enum {
    SDL_EVENT_KEY_DOWN = 0x300,
    SDL_EVENT_KEY_UP,
    SDL_EVENT_TEXT_INPUT,
    SDL_EVENT_MOUSE_MOTION = 0x400,
    SDL_EVENT_MOUSE_BUTTON_DOWN,
    SDL_EVENT_GAMEPAD_BUTTON_DOWN = 0x610
};
typedef struct SDL_KeyboardEvent {
    Uint32 type;
    SDL_Scancode scancode;
    int repeat;
} SDL_KeyboardEvent;
typedef struct SDL_TextInputEvent {
    Uint32 type;
    char text[32];
} SDL_TextInputEvent;
typedef struct SDL_MouseMotionEvent {
    Uint32 type;
    float x, y;
} SDL_MouseMotionEvent;
typedef struct SDL_MouseButtonEvent {
    Uint32 type;
    Uint8 button;
    float x, y;
} SDL_MouseButtonEvent;
typedef struct SDL_GamepadButtonEvent {
    Uint32 type;
    SDL_GamepadButton button;
} SDL_GamepadButtonEvent;
typedef union SDL_Event {
    Uint32 type;
    SDL_KeyboardEvent key;
    SDL_TextInputEvent text;
    SDL_MouseMotionEvent motion;
    SDL_MouseButtonEvent button;
    SDL_GamepadButtonEvent gbutton;
} SDL_Event;
void SDL_StartTextInput(SDL_Window *window);
void SDL_StopTextInput(SDL_Window *window);
const char *SDL_GetScancodeName(SDL_Scancode scancode);

/* --- Surfaces and IO: the screens' pictures and pieces (screens_deko3d.cpp) --- */
SDL_Surface *SDL_CreateSurface(int w, int h, SDL_PixelFormat format);
SDL_Surface *SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat format, void *pixels, int pitch);
void SDL_DestroySurface(SDL_Surface *surface);
SDL_Surface *SDL_ConvertSurface(SDL_Surface *surface, SDL_PixelFormat format);
SDL_Surface *SDL_ScaleSurface(SDL_Surface *surface, int w, int h, SDL_ScaleMode scale_mode);
SDL_Surface *SDL_LoadPNG_IO(SDL_IOStream *src, SDL_bool close_src);
SDL_IOStream *SDL_IOFromFile(const char *file, const char *mode);
SDL_IOStream *SDL_IOFromConstMem(const void *mem, size_t size);
Sint64 SDL_GetIOSize(SDL_IOStream *context);
SDL_bool SDL_SeekIO(SDL_IOStream *context, Sint64 offset, int whence);
size_t SDL_ReadIO(SDL_IOStream *context, void *ptr, size_t size);
SDL_bool SDL_CloseIO(SDL_IOStream *context);
char *SDL_iconv_string(const char *tocode, const char *fromcode, const char *text, size_t len);
typedef int SDL_SpinLock;    /* overhaul_camp_screen's held-view lock */
void SDL_LockSpinlock(int *spinlock);
void SDL_UnlockSpinlock(int *spinlock);
int SDL_sscanf(const char *text, const char *fmt, ...);
void *SDL_malloc(size_t size);
void *SDL_realloc(void *mem, size_t size);
char *SDL_strdup(const char *text);
size_t SDL_strlen(const char *text);
int SDL_strncmp(const char *a, const char *b, size_t length);
char *SDL_strtok_r(char *text, const char *delim, char **rest);
float SDL_fabsf(float x);
double SDL_fabs(double x);
double SDL_floor(double x);
float SDL_cosf(float x);
float SDL_sinf(float x);
float SDL_roundf(float x);
float SDL_floorf(float x);
float SDL_ceilf(float x);
int SDL_min(int a, int b);
int SDL_max(int a, int b);
#define SDL_HAS_EVENTS(a, b) 0 /* window.c's own; no event queue here */

/* --- Gamepads: names only (the port draws its own button icons by the pad's type) --- */
typedef enum SDL_GamepadType {
    SDL_GAMEPAD_TYPE_UNKNOWN,
    SDL_GAMEPAD_TYPE_XBOX360,
    SDL_GAMEPAD_TYPE_XBOXONE,
    SDL_GAMEPAD_TYPE_PS3,
    SDL_GAMEPAD_TYPE_PS4,
    SDL_GAMEPAD_TYPE_PS5,
    SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO,
    SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT,
    SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT,
    SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR,
    SDL_GAMEPAD_TYPE_GAMECUBE
} SDL_GamepadType;
typedef struct SDL_Gamepad SDL_Gamepad;
SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *gamepad);
SDL_GamepadType SDL_GetGamepadTypeForID(int id);

/* --- Small helpers --- */
size_t SDL_strlcpy(char *dst, const char *src, size_t size);
int SDL_strncasecmp(const char *a, const char *b, size_t length);
void SDL_free(void *memory);
char *SDL_getenv(const char *name);
int SDL_SaveFile(const char *path, const void *data, size_t size);
Uint32 SDL_GetGamepadID(SDL_Gamepad *gamepad);
const char *SDL_GetError(void);
SDL_bool SDL_SetError(const char *fmt, ...);
void SDL_ClearError(void);
void SDL_Log(const char *fmt, ...);
int SDL_snprintf(char *buffer, size_t size, const char *fmt, ...);
int SDL_clamp(int value, int low, int high);
SDL_bool SDL_Init(unsigned flags);
void SDL_Quit(void);

#ifdef __cplusplus
}
#endif
#endif
