/* SDL3/SDL.h for the Switch build (port/host/switch): the small SDL surface the port's portable
 * sources use, over libnx and pthreads. Only on the include path of the KHDAYS_SWITCH build.
 *
 * What is NOT here on purpose: windows, renderers, gamepads, audio devices -- the Switch host
 * layer (window_switch.c, present_deko3d.c, sound_output_switch.c) is its own implementation of
 * host/app/host.h and needs no SDL. SDL_Gamepad handles stay NULL: the pad's buttons reach the
 * game through the host snapshot, as on the PC. */
#ifndef KHDAYS_SWITCH_SDL3_SHIM_H
#define KHDAYS_SWITCH_SDL3_SHIM_H

#include <pthread.h>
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

/* --- Shared objects: the Switch loads no libraries (native plugins are built in or off) --- */
typedef void *SDL_SharedObject;
void *SDL_LoadObject(const char *name);
void *SDL_LoadFunction(void *handle, const char *name);
void SDL_UnloadObject(void *handle);

/* --- Windows, renderers and events: the Switch's host layer has none, but portable headers
 * name their types -- opaque, used as pointers only. --- */
typedef union SDL_Event SDL_Event;
typedef struct SDL_Renderer SDL_Renderer;
typedef struct SDL_GPUDevice SDL_GPUDevice; /* gfx_render.h's open() names it; never made here */
typedef struct SDL_Texture SDL_Texture;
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
typedef enum SDL_PixelFormat { SDL_PIXELFORMAT_RGBA32 } SDL_PixelFormat;
typedef enum SDL_TextureAccess { SDL_TEXTUREACCESS_STATIC } SDL_TextureAccess;
typedef enum SDL_BlendMode { SDL_BLENDMODE_NONE, SDL_BLENDMODE_BLEND } SDL_BlendMode;
typedef enum SDL_ScaleMode { SDL_SCALEMODE_NEAREST, SDL_SCALEMODE_LINEAR } SDL_ScaleMode;
SDL_Texture *SDL_CreateTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_TextureAccess access,
                               int w, int h);
int SDL_UpdateTexture(SDL_Texture *texture, const void *rect, const void *pixels, int pitch);
void SDL_DestroyTexture(SDL_Texture *texture);
int SDL_SetTextureBlendMode(SDL_Texture *texture, SDL_BlendMode mode);
int SDL_SetTextureScaleMode(SDL_Texture *texture, SDL_ScaleMode mode);
typedef enum SDL_GamepadButton {
    SDL_GAMEPAD_BUTTON_INVALID = -1
} SDL_GamepadButton;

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
