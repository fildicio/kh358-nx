/* The implementation behind port/host/switch/include/SDL3/SDL.h. */
#include <stdarg.h>
#include <switch.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "include/SDL3/SDL.h"

/* --- Atomics --- */
int SDL_GetAtomicInt(SDL_AtomicInt *a)
{
    return __atomic_load_n(&a->value, __ATOMIC_SEQ_CST);
}

int SDL_SetAtomicInt(SDL_AtomicInt *a, int value)
{
    return __atomic_exchange_n(&a->value, value, __ATOMIC_SEQ_CST);
}

int SDL_AddAtomicInt(SDL_AtomicInt *a, int value)
{
    return __atomic_fetch_add(&a->value, value, __ATOMIC_SEQ_CST);
}

SDL_bool SDL_CompareAndSwapAtomicInt(SDL_AtomicInt *a, int old_value, int new_value)
{
    int expected = old_value;
    return __atomic_compare_exchange_n(&a->value, &expected, new_value, 0, __ATOMIC_SEQ_CST,
                                       __ATOMIC_SEQ_CST)
               ? SDL_TRUE
               : SDL_FALSE;
}

/* --- Init states, SDL3's own shape --- */
SDL_bool SDL_ShouldInit(SDL_InitState *state)
{
    int expected = 0; /* UNINITIALIZED */
    return __atomic_compare_exchange_n(&state->status.value, &expected, 1 /* ATTEMPTING */, 0,
                                       __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)
               ? SDL_TRUE
               : SDL_FALSE;
}

void SDL_SetInitialized(SDL_InitState *state, SDL_bool status)
{
    __atomic_store_n(&state->status.value, status ? 2 /* DONE */ : 0, __ATOMIC_SEQ_CST);
}

/* --- Mutexes --- */
SDL_Mutex *SDL_CreateMutex(void)
{
    SDL_Mutex *mutex = (SDL_Mutex *)calloc(1, sizeof(*mutex));
    if (mutex != NULL) {
        pthread_mutex_init(&mutex->mutex, NULL);
    }
    return mutex;
}

void SDL_DestroyMutex(SDL_Mutex *mutex)
{
    if (mutex != NULL) {
        pthread_mutex_destroy(&mutex->mutex);
        free(mutex);
    }
}

void SDL_LockMutex(SDL_Mutex *mutex)
{
    pthread_mutex_lock(&mutex->mutex);
}

void SDL_UnlockMutex(SDL_Mutex *mutex)
{
    pthread_mutex_unlock(&mutex->mutex);
}

/* --- Semaphores --- */
SDL_Semaphore *SDL_CreateSemaphore(unsigned count)
{
    SDL_Semaphore *sem = (SDL_Semaphore *)calloc(1, sizeof(*sem));
    if (sem != NULL) {
        pthread_mutex_init(&sem->mutex, NULL);
        pthread_cond_init(&sem->cond, NULL);
        sem->count = count;
    }
    return sem;
}

void SDL_DestroySemaphore(SDL_Semaphore *sem)
{
    if (sem != NULL) {
        pthread_cond_destroy(&sem->cond);
        pthread_mutex_destroy(&sem->mutex);
        free(sem);
    }
}

void SDL_SignalSemaphore(SDL_Semaphore *sem)
{
    pthread_mutex_lock(&sem->mutex);
    ++sem->count;
    pthread_cond_signal(&sem->cond);
    pthread_mutex_unlock(&sem->mutex);
}

SDL_bool SDL_WaitSemaphoreTimeout(SDL_Semaphore *sem, Sint32 ms)
{
    struct timespec until;
    int done = 0;
    if (ms != SDL_MUTEX_MAXWAIT && ms <= 0) {
        /* a poll: taken only if a count is waiting */
        pthread_mutex_lock(&sem->mutex);
        if (sem->count > 0) {
            --sem->count;
            done = 1;
        }
        pthread_mutex_unlock(&sem->mutex);
        return done ? SDL_TRUE : SDL_FALSE;
    }
    clock_gettime(CLOCK_REALTIME, &until);
    if (ms != SDL_MUTEX_MAXWAIT) {
        until.tv_sec += ms / 1000;
        until.tv_nsec += (long)(ms % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) {
            until.tv_sec += 1;
            until.tv_nsec -= 1000000000L;
        }
    }
    pthread_mutex_lock(&sem->mutex);
    while (sem->count == 0 && !done) {
        if (pthread_cond_timedwait(&sem->cond, &sem->mutex, &until) != 0) {
            break;
        }
    }
    if (sem->count > 0) {
        --sem->count;
        done = 1;
    }
    pthread_mutex_unlock(&sem->mutex);
    return done ? SDL_TRUE : SDL_FALSE;
}

/* --- Conditions --- */
SDL_Condition *SDL_CreateCondition(void)
{
    SDL_Condition *cond = (SDL_Condition *)calloc(1, sizeof(*cond));
    if (cond != NULL && pthread_cond_init(&cond->cond, NULL) != 0) {
        free(cond);
        return NULL;
    }
    return cond;
}

void SDL_DestroyCondition(SDL_Condition *cond)
{
    if (cond != NULL) {
        pthread_cond_destroy(&cond->cond);
        free(cond);
    }
}

void SDL_SignalCondition(SDL_Condition *cond)
{
    if (cond != NULL) {
        pthread_cond_signal(&cond->cond);
    }
}

void SDL_WaitCondition(SDL_Condition *cond, SDL_Mutex *mutex)
{
    if (cond != NULL && mutex != NULL) {
        pthread_cond_wait(&cond->cond, &mutex->mutex);
    }
}

/* --- Threads --- */
static void *thread_run(void *data)
{
    int khdays_switch_sys_pin(int core, const char *who); /* switch_sys.c */
    SDL_Thread *thread = (SDL_Thread *)data;
    khdays_switch_sys_pin(1, "an SDL thread"); /* off core 0: the game's thread has it alone */
    thread->status = thread->fn(thread->data);
    return NULL;
}

SDL_Thread *SDL_CreateThread(SDL_ThreadFunction fn, const char *name, void *data)
{
    SDL_Thread *thread = (SDL_Thread *)calloc(1, sizeof(*thread));
    (void)name;
    if (thread == NULL) {
        return NULL;
    }
    thread->fn = fn;
    thread->data = data;
    if (pthread_create(&thread->thread, NULL, thread_run, thread) != 0) {
        free(thread);
        return NULL;
    }
    return thread;
}

void SDL_WaitThread(SDL_Thread *thread, int *status)
{
    if (thread == NULL) {
        return;
    }
    pthread_join(thread->thread, NULL);
    if (status != NULL) {
        *status = thread->status;
    }
    free(thread);
}

void SDL_DetachThread(SDL_Thread *thread)
{
    if (thread != NULL) {
        pthread_detach(thread->thread);
        free(thread);
    }
}

SDL_ThreadID SDL_GetCurrentThreadID(void)
{
    return (SDL_ThreadID)(uintptr_t)pthread_self();
}

/* --- The clock --- */
Uint64 SDL_GetTicks(void)
{
    return armTicksToNs(armGetSystemTick()) / 1000000ull;
}

Uint64 SDL_GetTicksNS(void)
{
    return armTicksToNs(armGetSystemTick());
}

Uint64 SDL_GetPerformanceCounter(void)
{
    return (Uint64)armGetSystemTick();
}

Uint64 SDL_GetPerformanceFrequency(void)
{
    return 19200000ull;
}

/* --- Textures: the settings menu's screens (the only textures the portable sources make)
 * are not the Switch's; ui_font's bake stays dormant, and every call says so. --- */
SDL_Texture *SDL_CreateTexture(SDL_Renderer *renderer, SDL_PixelFormat format, SDL_TextureAccess access,
                               int w, int h)
{
    (void)renderer;
    (void)format;
    (void)access;
    (void)w;
    (void)h;
    return NULL;
}

int SDL_UpdateTexture(SDL_Texture *texture, const void *rect, const void *pixels, int pitch)
{
    (void)texture;
    (void)rect;
    (void)pixels;
    (void)pitch;
    return -1;
}

void SDL_DestroyTexture(SDL_Texture *texture)
{
    (void)texture;
}

int SDL_SetTextureBlendMode(SDL_Texture *texture, SDL_BlendMode mode)
{
    (void)texture;
    (void)mode;
    return -1;
}

int SDL_SetTextureScaleMode(SDL_Texture *texture, SDL_ScaleMode mode)
{
    (void)texture;
    (void)mode;
    return -1;
}

/* --- Paths and files --- */
SDL_Locale **SDL_GetPreferredLocales(int *count)
{
    /* the system's language comes to the game by the settings' own route (profile_switch.c);
     * the text falls back to the port's default, as headless does */
    (void)count;
    return NULL;
}

const char *SDL_GetBasePath(void)
{
    /* the packaged place of the game's data (scripts/package-switch.sh); the working folder a
     * copy started elsewhere takes on the PC is fixed here -- take_working_folder() chdirs to
     * it when the folder it was started in has no data/extracted */
    return "sdmc:/switch/khdays/";
}

SDL_bool SDL_GetPathInfo(const char *path, SDL_PathInfo *info)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        if (info != NULL) {
            info->exists = SDL_FALSE;
            info->size = 0;
        }
        return SDL_FALSE;
    }
    if (info != NULL) {
        info->exists = SDL_TRUE;
        info->size = (Uint64)st.st_size;
    }
    return SDL_TRUE;
}

void *SDL_LoadFile(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    long length;
    void *data;
    if (file == NULL) {
        return NULL;
    }
    fseek(file, 0, SEEK_END);
    length = ftell(file);
    fseek(file, 0, SEEK_SET);
    if (length < 0) {
        fclose(file);
        return NULL;
    }
    data = malloc((size_t)length + 1);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    if (length > 0 && fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    ((char *)data)[length] = 0;
    fclose(file);
    if (size != NULL) {
        *size = (size_t)length;
    }
    return data;
}

/* --- Shared objects --- */
void *SDL_LoadObject(const char *name)
{
    (void)name;
    return NULL; /* plugins are built in (KHDAYS_STATIC_PLUGINS) or off */
}

void *SDL_LoadFunction(void *handle, const char *name)
{
    (void)handle;
    (void)name;
    return NULL;
}

void SDL_UnloadObject(void *handle)
{
    (void)handle;
}

/* --- Gamepads --- */
SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *gamepad)
{
    (void)gamepad;
    return SDL_GAMEPAD_TYPE_UNKNOWN; /* the pad's buttons reach the game through the snapshot */
}

SDL_GamepadType SDL_GetGamepadTypeForID(int id)
{
    (void)id;
    return SDL_GAMEPAD_TYPE_UNKNOWN;
}

/* --- Small helpers --- */
size_t SDL_strlcpy(char *dst, const char *src, size_t size)
{
    const size_t length = strlen(src);
    if (size > 0) {
        const size_t copy = length < size - 1 ? length : size - 1;
        memcpy(dst, src, copy);
        dst[copy] = 0;
    }
    return length;
}

static char sdl_error[128];

const char *SDL_GetError(void)
{
    return sdl_error;
}

SDL_bool SDL_SetError(const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    vsnprintf(sdl_error, sizeof(sdl_error), fmt, args);
    va_end(args);
    return SDL_FALSE;
}

void SDL_ClearError(void)
{
    sdl_error[0] = 0;
}

void SDL_Log(const char *fmt, ...)
{
    va_list args;

    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

int SDL_snprintf(char *buffer, size_t size, const char *fmt, ...)
{
    va_list args;
    int written;

    va_start(args, fmt);
    written = vsnprintf(buffer, size, fmt, args);
    va_end(args);
    return written;
}

int SDL_clamp(int value, int low, int high)
{
    return value < low ? low : value > high ? high : value;
}

SDL_bool SDL_Init(unsigned flags)
{
    (void)flags;
    return SDL_TRUE;
}

void SDL_Quit(void)
{
}

/* --- Small helpers --- */
int SDL_strncasecmp(const char *a, const char *b, size_t length)
{
    return strncasecmp(a, b, length);
}

void SDL_free(void *memory)
{
    free(memory);
}

char *SDL_getenv(const char *name)
{
    return getenv(name);
}

int SDL_SaveFile(const char *path, const void *data, size_t size)
{
    FILE *file = fopen(path, "wb");
    size_t written;
    if (file == NULL) {
        return SDL_FALSE;
    }
    written = size > 0 ? fwrite(data, 1, size, file) : 0;
    fclose(file);
    return written == size ? SDL_TRUE : SDL_FALSE;
}

Uint32 SDL_GetGamepadID(SDL_Gamepad *gamepad)
{
    (void)gamepad;
    return 0; /* no gamepad object: the pad's buttons reach the game through the snapshot */
}
