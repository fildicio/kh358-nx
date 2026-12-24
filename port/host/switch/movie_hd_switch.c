/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The player's HD video on the Switch (movie_hd.h), decoded by FFmpeg -- the devkitPro portlibs' own
 * switch-ffmpeg: the picture H.264 on the Tegra X1's NVDEC when the console gives it (the library's
 * nvtegra hwaccel) and in software otherwise, the sound AAC through swresample into a ring the sound
 * thread mixes at 48 kHz (sound_output_switch.c). The design is the PC's (movie_hd_win.c): a thread of
 * its own reads the picture and the sound ahead of the clock; the clock is the sound the device has
 * played, else the monotonic counter less the pauses; each refresh takes the newest picture due. The
 * theater's music (theater_music.c) is driven here as movie_hd_win.c drives it: opened with the
 * video, told its clock, and closed with it -- or kept for the next one the schedules carry it to. */
#include "movie_hd_switch.h"

#include "../movies/movie_hd.h"
#include "../movies/theater_music.h"
#include "../../runtime/mods/installed.h" /* khdays_mod_installed: the Menu Overhaul's ways, asked at each video's open */

#ifdef __SWITCH__
#include "switch_sys.h"
#include "../../runtime/core/waits.h" /* a halt's `movie open' piece (events.c's waits_by line) */
#endif

#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswresample/swresample.h>
#include <libavutil/avstring.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixdesc.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* present_deko3d.cpp's channel to the SD (extern "C" there). */
void log_present(const char *format, ...);

#define PICTURES_AHEAD 0.15 /* seconds of pictures decoded ahead of the clock */
#define PICTURES_LIMIT 0.60 /* however far behind the sound is, no more pictures than this are kept */
#define SOUND_AHEAD 0.30    /* seconds of sound queued ahead of the device */
#define OUT_RATE 48000      /* the device's: the sound is made at this rate whatever the file's */

/* One sound of the HD media (the video's, or a monologue's voice): a ring of float stereo frames at
 * OUT_RATE the decoder thread fills and the sound thread drains, and the device's own accounting --
 * what was put into the ring, what went to the device in buffers, and of that what the device still
 * holds: the difference is what has been played, the clocks' time. The flight list is the sound
 * thread's alone (a buffer's frames noted when the device takes it, dropped when it gives it back). */
typedef struct Track {
    float *ring;
    unsigned frames, mask; /* a power of two */
    _Atomic unsigned write; /* the decoder's position (frames) */
    _Atomic unsigned read;  /* the sound thread's position */
    atomic_llong put, pushed, inflight;
    unsigned flight[64];
    unsigned flight_w, flight_r;
    atomic_int on; /* its sound is mixed into the device's buffers */
    atomic_uint flush_to; /* a new video: the ring is read from here (what the last left is not played) */
    atomic_int flush_set;
    atomic_llong skipped; /* frames a flush passed over: in `put', never pushed (a voice's counts; a video's start at its opening) */
} Track;

typedef struct Picture {
    double time; /* its presentation time in the file, in seconds */
    long number; /* counted from 0, in decoding order */
    int width, height, pitch;
    uint8_t *data; /* NV12: the luma rows, then the interleaved chroma rows, `pitch` bytes each */
    size_t size;
} Picture;

/* A reader of one stream of a file: the container, the decoder and its packets and frames. */
typedef struct Reader {
    AVFormatContext *format;
    AVCodecContext *decoder;
    int stream;
    double time_base; /* the stream's, in seconds */
    AVPacket *packet;
    AVFrame *frame, *software; /* the decoder's output; the picture copied off the hardware's */
    int flushed;                /* the container's end: the decoder told to drain */
    atomic_int ended;           /* the stream's last frame has come (the decoder thread's word) */
    char why[192];              /* the reason of its last failure (its own: a voice's reader beside a video's) */
    /* the sound's converter (a sound reader's): stereo floats at OUT_RATE, and its room */
    SwrContext *swr;
    int swr_rate, swr_format;
    AVChannelLayout swr_layout;
    float *pcm;
    int pcm_room;
} Reader;

/* The one video's lock and waits: made once, never remade (the video's state below is reset video after
 * video; these are not part of it). */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;      /* the pictures, the status, the clock's bases */
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;        /* the decoder's wait, between its turns */
static pthread_mutex_t opened_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t opened_cv = PTHREAD_COND_INITIALIZER;   /* the opener's, until the thread has opened */

static Track sound_track, voice_track; /* the video's sound; a monologue's voice */

/* The one video open (the PC's hd): what the lock guards is the pictures, the status and the clock's
 * bases; the sound's ring needs none (its atomics order it). */
static struct {
    pthread_t thread;
    int thread_up;
    int opened;
    atomic_int stop, started, paused;
    int open_ok; /* the thread's word once it has opened: it set `opened' after */
    int status;  /* what khdays_hd_status says (movie_hd.h): 0 playing, 1 ended, -1 failed, 2 none */
    char why[320];
    char path[1024];
    KhdaysHdInfo info;
    int pitch; /* the pictures' rows, in bytes: whole 256-byte lines (the upload's stride) */
    /* the readers, the decoder thread's alone */
    Reader video, audio;
    int has_sound, hardware; /* the file's sound plays; its picture decodes on NVDEC */
    AVBufferRef *device;     /* NVDEC's, for the readers of this video */
    /* the pictures */
    Picture *pictures; /* decoded, oldest first */
    int count, capacity;
    Picture *spare; /* picture buffers kept to be used again */
    int spare_count, spare_capacity;
    long decoded, taken; /* pictures decoded; the number of the last one taken (-1: none) */
    double first_time;    /* the first picture's time */
    double duration;      /* how long the file says it lasts, 0 when it does not say */
    double from, end;     /* the part played (khdays_hd_open_part): its start, its end (0 the file's) */
    double fade_in, fade_out; /* its fades (khdays_hd_fades), in seconds; 0 none */
    double sound_start;   /* the time of the sound's first frame */
    long long sound_base_put, sound_base_played; /* the track's counts when this video opened: its own are
                                                  * counted from them (the track's run on, video after video) */
    /* the counter's clock: used without sound, or once the sound has all played */
    atomic_int counter_clock;
    double counter_base;           /* the video time it starts from */
    uint64_t counter_start;        /* the counter's value (ns) at that time */
    uint64_t paused_at, paused_ticks; /* when the pause began; the ticks spent paused */
    long long still_queued;        /* the sound queued when its flow last moved */
    uint64_t still_since;
    int still_set, stalled_said;
    /* what happened, for the report when it closes */
    long shown, late;
    double worst_offset;
} hd = {.status = 2, .taken = -1};

static double next_fade_in, next_fade_out; /* khdays_hd_fades: the next opening's */
static _Atomic float gain = 1.0f;       /* the video's volume (khdays_hd_set_gain) */
static _Atomic float voice_gain = 1.0f; /* a voice's (khdays_hd_voice_set_gain) */

/* The monotonic counter now, in nanoseconds. */
static uint64_t counter(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000ull + (uint64_t)now.tv_nsec;
}

/* FFmpeg's error as words, kept where the caller names as the reason. */
static void av_say(char *out, size_t size, const char *what, int error)
{
    char text[AV_ERROR_MAX_STRING_SIZE] = {0};
    if (av_strerror(error, text, sizeof(text)) < 0) {
        snprintf(text, sizeof(text), "error %d", error);
    }
    snprintf(out, size, "%s (%s)", what, text);
}

/* FFmpeg's own words to present.log (a TV has no console): its errors, and nothing below them. */
static void av_log_to_present(void *unused, int level, const char *format, va_list args)
{
    char line[256];
    size_t n;
    va_list copy;
    (void)unused;
    if (level > AV_LOG_ERROR) {
        return; /* the callback sees every message: only FFmpeg's errors reach the card */
    }
    va_copy(copy, args);
    vsnprintf(line, sizeof(line), format, copy);
    va_end(copy);
    n = strlen(line);
    while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) {
        line[--n] = '\0';
    }
    log_present("ffmpeg: %s", line);
}

/* Once: FFmpeg quiet but for errors, those on the card. */
static void av_quiet(void)
{
    static int done;
    if (!done) {
        done = 1;
        av_log_set_level(AV_LOG_ERROR);
        av_log_set_callback(av_log_to_present);
    }
}

/* --- The sounds' tracks ---------------------------------------------------------------------------- */

/* The frames of the track the device has played, all told (what it was given less what it still holds). */
static long long track_played(const Track *t)
{
    return atomic_load(&t->pushed) - atomic_load(&t->inflight);
}

/* A voice's place in the track: the frames played and those a flush passed over, against `put' and `began'. Counted without the second, a
 * voice stopped early (a thought skipped) left its 0.3 s "still queued" for good: the next one was decoded that much too late, its ring
 * ran dry all through (the crackle in Roxas's thoughts), and it never counted as finished. */
static long long voice_place(const Track *t)
{
    return track_played(t) + atomic_load(&t->skipped);
}

/* The sound thread (sound_output_switch.c): `count` frames of the track's sound, times `g`, added to
 * `out` (PCM16, interleaved). How many frames of it the buffer holds -- the rest is silence: the track
 * is off, or its ring ran dry. */
static atomic_uint voice_dry; /* the device's buffers a voice under way did not fill: heard as a crackle */
static int track_mix(Track *t, int16_t *out, int count, float g)
{
    const unsigned write = (unsigned)atomic_load_explicit(&t->write, memory_order_acquire);
    unsigned read = (unsigned)atomic_load_explicit(&t->read, memory_order_relaxed);
    int n = 0;
    if (atomic_exchange_explicit(&t->flush_set, 0, memory_order_acq_rel)) {
        /* a new video: what the last left in the ring is not played */
        const unsigned to = (unsigned)atomic_load(&t->flush_to) & t->mask;
        atomic_fetch_add_explicit(&t->skipped, (long long)((to - read) & t->mask), memory_order_acq_rel);
        read = to;
    }
    for (; n < count && read != write; ++n) {
        const float *f = &t->ring[(size_t)read * 2u];
        for (int c = 0; c < 2; ++c) {
            const double v = (double)out[2 * n + c] + (double)f[c] * (double)g * 32767.0;
            out[2 * n + c] = (int16_t)(v <= -32768.0 ? -32768 : v >= 32767.0 ? 32767 : v);
        }
        read = (read + 1u) & t->mask;
    }
    atomic_store_explicit(&t->read, read, memory_order_relaxed);
    return n;
}

/* The decoder thread: `n` frames of interleaved stereo floats into the track's ring. They fit: the
 * caller looked at the room. */
static void track_put(Track *t, const float *frames, int n)
{
    unsigned write = (unsigned)atomic_load_explicit(&t->write, memory_order_relaxed);
    for (int i = 0; i < n; ++i) {
        memcpy(&t->ring[(size_t)write * 2u], &frames[2 * i], 2u * sizeof(float));
        write = (write + 1u) & t->mask;
    }
    atomic_store_explicit(&t->write, write, memory_order_release);
    atomic_fetch_add_explicit(&t->put, (long long)n, memory_order_acq_rel);
}

/* The frames of the track's ring not yet read by the sound thread (its position is its own; a stale
 * reading only understates the room). */
static long long track_room(const Track *t)
{
    /* both ring positions (masked), never the running `put` total against `read`: past one lap that read
     * as a full ring and the sound stopped after its first 0.7 s. One frame kept free: write == read is
     * empty */
    const unsigned write = (unsigned)atomic_load_explicit(&t->write, memory_order_relaxed);
    const unsigned read = (unsigned)atomic_load_explicit(&t->read, memory_order_relaxed);
    const long long used = (long long)((write - read) & t->mask);
    return (long long)t->frames - 1 - used;
}

/* How much of the video shows and sounds at `t` seconds of the file through its fades: 0 to 1. */
static float fade_level(double t)
{
    const double end = hd.end > 0.0 ? hd.end : hd.duration;
    double level = 1.0;
    if (hd.fade_in > 0.0) {
        level = level < (t - hd.from) / hd.fade_in ? level : (t - hd.from) / hd.fade_in;
    }
    if (hd.fade_out > 0.0 && end > 0.0) {
        level = level < (end - t) / hd.fade_out ? level : (end - t) / hd.fade_out;
    }
    return (float)(level < 0.0 ? 0.0 : level > 1.0 ? 1.0 : level);
}

/* --- The readers ------------------------------------------------------------------------------------ */

/* The hardware's pixel format where the Switch's FFmpeg has it (its nvtegra hwaccel); nowhere else. */
#ifdef __SWITCH__
#define KHDAYS_PIX_HW AV_PIX_FMT_NVTEGRA
#define KHDAYS_HW_DEVICE AV_HWDEVICE_TYPE_NVTEGRA
#else
#define KHDAYS_PIX_HW AV_PIX_FMT_NONE
#define KHDAYS_HW_DEVICE AV_HWDEVICE_TYPE_NONE
#endif

static int want_hardware; /* the picture's decoder may take the hardware's format (open_reader sets it) */

/* The decoder's choice among the formats offered: NVDEC's when it is asked for, else 4:2:0 of 8 bits. */
static enum AVPixelFormat pick_format(AVCodecContext *ctx, const enum AVPixelFormat *formats)
{
    enum AVPixelFormat software = AV_PIX_FMT_NONE;
    (void)ctx;
    for (int i = 0; formats[i] != AV_PIX_FMT_NONE; ++i) {
        if (want_hardware && KHDAYS_PIX_HW != AV_PIX_FMT_NONE && formats[i] == KHDAYS_PIX_HW) {
            return formats[i];
        }
        if (software == AV_PIX_FMT_NONE && formats[i] == AV_PIX_FMT_YUV420P) {
            software = formats[i];
        }
    }
    return software != AV_PIX_FMT_NONE ? software : formats[0];
}

/* Opens the file and its `type` stream's decoder in `r`. The picture decodes in software over `threads`
 * frame threads, or on NVDEC when `hardware` (the caller's device, shared by one video's readers). 0 on a
 * failure, the reason in hd.why. */
static int open_reader(Reader *r, const char *path, enum AVMediaType type, int hardware, int threads,
                       AVBufferRef *device)
{
    const AVCodec *codec = NULL;
    const char *const what = type == AVMEDIA_TYPE_VIDEO ? "the file cannot be opened" : "the file cannot be opened for its sound";
    int ret;
    memset(r, 0, sizeof(*r));
    ret = avformat_open_input(&r->format, path, NULL, NULL);
    if (ret < 0) {
        av_say(r->why, sizeof(r->why), what, ret);
        return 0;
    }
    ret = avformat_find_stream_info(r->format, NULL);
    if (ret < 0) {
        av_say(r->why, sizeof(r->why), "the file's streams cannot be read", ret);
        goto fail;
    }
    r->stream = av_find_best_stream(r->format, type, -1, -1, &codec, 0);
    if (r->stream < 0 || codec == NULL) {
        snprintf(r->why, sizeof(r->why), "%s", type == AVMEDIA_TYPE_VIDEO ? "the file has no picture" : "the file has no sound");
        goto fail;
    }
    r->decoder = avcodec_alloc_context3(codec);
    if (r->decoder == NULL) {
        snprintf(r->why, sizeof(r->why), "out of memory for a decoder");
        goto fail;
    }
    ret = avcodec_parameters_to_context(r->decoder, r->format->streams[r->stream]->codecpar);
    if (ret < 0) {
        av_say(r->why, sizeof(r->why), "the stream's format cannot be read", ret);
        goto fail;
    }
    r->time_base = av_q2d(r->format->streams[r->stream]->time_base);
    if (type == AVMEDIA_TYPE_VIDEO) {
        r->decoder->thread_count = threads > 0 ? threads : 1;
        r->decoder->get_format = pick_format;
        want_hardware = hardware;
        if (hardware && device != NULL) {
            r->decoder->hw_device_ctx = av_buffer_ref(device);
        }
    } else {
        r->decoder->thread_count = 1;
    }
    ret = avcodec_open2(r->decoder, codec, NULL);
    if (ret < 0) {
        av_say(r->why, sizeof(r->why), type == AVMEDIA_TYPE_VIDEO ? "the picture's decoder cannot start" : "the sound's decoder cannot start", ret);
        goto fail;
    }
    r->packet = av_packet_alloc();
    r->frame = av_frame_alloc();
    if (type == AVMEDIA_TYPE_VIDEO) {
        r->software = av_frame_alloc();
    }
    if (r->packet == NULL || r->frame == NULL) {
        snprintf(r->why, sizeof(r->why), "out of memory for a reader");
        goto fail;
    }
    return 1;
fail:
    {
        char why[sizeof(r->why)]; /* the reason outlives the reader's clearing */
        memcpy(why, r->why, sizeof(why));
        if (r->decoder != NULL) {
            avcodec_free_context(&r->decoder);
        }
        if (r->format != NULL) {
            avformat_close_input(&r->format);
        }
        memset(r, 0, sizeof(*r));
        memcpy(r->why, why, sizeof(why));
    }
    return 0;
}

static void close_reader(Reader *r)
{
    if (r->decoder != NULL) {
        avcodec_free_context(&r->decoder);
    }
    if (r->format != NULL) {
        avformat_close_input(&r->format);
    }
    if (r->packet != NULL) {
        av_packet_free(&r->packet);
    }
    if (r->frame != NULL) {
        av_frame_free(&r->frame);
    }
    if (r->software != NULL) {
        av_frame_free(&r->software);
    }
    swr_free(&r->swr);
    free(r->pcm);
    memset(r, 0, sizeof(*r));
}

/* Moves the reader to `seconds` of its stream: the container to the key frame before it, the decoder
 * forgetting what it held. 0 when the container cannot seek. */
static int seek_reader(Reader *r, double seconds)
{
    if (r->time_base <= 0.0) {
        return 0;
    }
    if (av_seek_frame(r->format, r->stream, (int64_t)(seconds / r->time_base), AVSEEK_FLAG_BACKWARD) < 0) {
        return 0;
    }
    avcodec_flush_buffers(r->decoder);
    return 1;
}

/* The stream's next decoded frame into r->frame: 0; 1 at its end (r->ended set); -1 on an error, the
 * reason said. The container's end makes the decoder drain what it holds, then the end is met. */
static int read_frame(Reader *r, const char *what)
{
    for (;;) {
        int ret = avcodec_receive_frame(r->decoder, r->frame);
        if (ret == 0) {
            return 0;
        }
        if (ret == AVERROR_EOF) {
            atomic_store(&r->ended, 1);
            return 1;
        }
        if (ret != AVERROR(EAGAIN)) {
            av_say(r->why, sizeof(r->why), what, ret);
            return -1;
        }
        ret = av_read_frame(r->format, r->packet);
        if (ret == AVERROR_EOF || ret == AVERROR(EIO)) {
            if (!r->flushed) {
                r->flushed = 1;
                avcodec_send_packet(r->decoder, NULL); /* let what it holds come out */
                continue;
            }
            atomic_store(&r->ended, 1); /* drained, and still nothing comes */
            return 1;
        }
        if (ret < 0) {
            av_say(r->why, sizeof(r->why), what, ret);
            return -1;
        }
        if (r->packet->stream_index != r->stream || r->packet->size == 0) {
            av_packet_unref(r->packet); /* the other streams' packets pass unread */
            continue;
        }
        ret = avcodec_send_packet(r->decoder, r->packet);
        av_packet_unref(r->packet);
        if (ret < 0 && ret != AVERROR(EAGAIN)) {
            av_say(r->why, sizeof(r->why), what, ret);
            return -1;
        }
    }
}

/* The decoded frame's time in the file, in seconds (-1 when it does not say). */
static double frame_time(const Reader *r, const AVFrame *frame)
{
    if (frame->best_effort_timestamp == AV_NOPTS_VALUE || r->time_base <= 0.0) {
        return -1.0;
    }
    return (double)frame->best_effort_timestamp * r->time_base;
}

/* --- The pictures ----------------------------------------------------------------------------------- */

/* A buffer for a picture of `size` bytes: a spare one of that size, or a new one. Under the lock. */
static uint8_t *picture_buffer(size_t size)
{
    uint8_t *data = NULL;
    for (int i = hd.spare_count - 1; i >= 0 && data == NULL; --i) {
        if (hd.spare[i].size == size) {
            data = hd.spare[i].data;
            hd.spare[i] = hd.spare[--hd.spare_count];
        }
    }
    return data != NULL ? data : (uint8_t *)malloc(size);
}

/* Keeps a picture's buffer to be used again (freed if there is no room for the list). Under the lock. */
static void keep_spare(Picture p)
{
    if (hd.spare_count == hd.spare_capacity) {
        const int capacity = hd.spare_capacity ? hd.spare_capacity * 2 : 8;
        Picture *grown = (Picture *)realloc(hd.spare, (size_t)capacity * sizeof(Picture));
        if (grown == NULL) {
            free(p.data);
            return;
        }
        hd.spare = grown;
        hd.spare_capacity = capacity;
    }
    hd.spare[hd.spare_count++] = p;
}

/* Adds a decoded picture (`size` bytes at `data`) to the list. Under the lock. */
static void add_picture(uint8_t *data, size_t size, double time)
{
    if (hd.count == hd.capacity) {
        const int capacity = hd.capacity ? hd.capacity * 2 : 16;
        Picture *grown = (Picture *)realloc(hd.pictures, (size_t)capacity * sizeof(Picture));
        if (grown == NULL) {
            free(data);
            return;
        }
        hd.pictures = grown;
        hd.capacity = capacity;
    }
    hd.pictures[hd.count].time = time;
    hd.pictures[hd.count].number = hd.decoded++;
    hd.pictures[hd.count].width = hd.info.width;
    hd.pictures[hd.count].height = hd.info.height;
    hd.pictures[hd.count].pitch = hd.pitch;
    hd.pictures[hd.count].data = data;
    hd.pictures[hd.count].size = size;
    hd.count++;
}

/* The newest decoded picture's time (very negative when there is none). */
static double newest_time(void)
{
    double t;
    pthread_mutex_lock(&lock);
    t = hd.count > 0 ? hd.pictures[hd.count - 1].time : -1.0e9;
    pthread_mutex_unlock(&lock);
    return t;
}

/* The decoded frame's planes as NV12 into a new picture of the shown size (the hardware's copied off
 * first), added to the list. The decoder thread. 0 on an error, the reason in hd.why. */
static int keep_picture(Reader *r, double time)
{
    const int w = hd.info.width, h = hd.info.height, pitch = hd.pitch;
    const size_t size = (size_t)pitch * (size_t)(h + h / 2);
    const AVFrame *f = r->frame;
    const AVFrame *nv12 = NULL;
    uint8_t *data;
    if (KHDAYS_PIX_HW != AV_PIX_FMT_NONE && f->format == KHDAYS_PIX_HW) {
        int ret;
        av_frame_unref(r->software);
        r->software->format = AV_PIX_FMT_NV12;
        ret = av_hwframe_transfer_data(r->software, f, 0);
        if (ret < 0) {
            av_frame_unref(r->software); /* the hardware's own choice of layout, then */
            ret = av_hwframe_transfer_data(r->software, f, 0);
        }
        if (ret < 0) {
            av_say(hd.why, sizeof(hd.why), "the picture cannot be read off the decoder", ret);
            return 0;
        }
        if (r->software->format != AV_PIX_FMT_NV12) {
            snprintf(hd.why, sizeof(hd.why), "the decoder's picture comes off as %s, not NV12",
                     av_get_pix_fmt_name((enum AVPixelFormat)r->software->format));
            return 0;
        }
        nv12 = r->software;
        hd.hardware = 1;
    } else if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P) {
        snprintf(hd.why, sizeof(hd.why), "the picture is %s, not 4:2:0 of 8 bits",
                 av_get_pix_fmt_name((enum AVPixelFormat)f->format));
        return 0;
    }
    pthread_mutex_lock(&lock);
    data = picture_buffer(size);
    pthread_mutex_unlock(&lock);
    if (data == NULL) {
        snprintf(hd.why, sizeof(hd.why), "out of memory for a picture");
        return 0;
    }
    if (nv12 != NULL) {
        for (int y = 0; y < h; ++y) {
            memcpy(data + (size_t)y * pitch, nv12->data[0] + (size_t)y * nv12->linesize[0], (size_t)w);
        }
        for (int y = 0; y < h / 2; ++y) {
            memcpy(data + (size_t)pitch * h + (size_t)y * pitch, nv12->data[1] + (size_t)y * nv12->linesize[1], (size_t)w);
        }
    } else {
        for (int y = 0; y < h; ++y) {
            memcpy(data + (size_t)y * pitch, f->data[0] + (size_t)y * f->linesize[0], (size_t)w);
        }
        for (int y = 0; y < h / 2; ++y) {
            uint8_t *row = data + (size_t)pitch * h + (size_t)y * pitch;
            const uint8_t *u = f->data[1] + (size_t)y * f->linesize[1];
            const uint8_t *v = f->data[2] + (size_t)y * f->linesize[2];
            for (int x = 0; x < w / 2; ++x) {
                row[2 * x] = u[x]; /* NV12: U and V a pair a column */
                row[2 * x + 1] = v[x];
            }
        }
    }
    pthread_mutex_lock(&lock);
    add_picture(data, size, time);
    pthread_mutex_unlock(&lock);
    return 1;
}

/* Decodes one picture (or finds the end). Returns 0 on an error, the reason in hd.why. */
static int read_picture(void)
{
    for (;;) {
        const int got = read_frame(&hd.video, "the picture cannot be decoded");
        const double half = hd.info.fps > 0.0 ? 0.5 / hd.info.fps : 0.008;
        double time;
        int kept;
        if (got < 0) {
            snprintf(hd.why, sizeof(hd.why), "%s", hd.video.why);
            return 0;
        }
        if (got > 0) {
            const double last = newest_time();
            if (hd.end == 0.0 && hd.duration > 0.0 && last + 0.5 < hd.duration) {
                /* its pictures end well before its length: a file cut short (the game's movie is shown) */
                snprintf(hd.why, sizeof(hd.why), "its pictures end at %.2f s of its %.2f s (the file cut short?)",
                         last, hd.duration);
                return 0;
            }
            return 1;
        }
        time = frame_time(&hd.video, hd.video.frame);
        if (time < 0.0) {
            time = (double)hd.decoded / (hd.info.fps > 0.0 ? hd.info.fps : 30.0);
        }
        if (hd.end > 0.0 && time >= hd.end) {
            /* the part's end: neither this picture nor those after it are shown (the PC's video_eos) */
            av_frame_unref(hd.video.frame);
            atomic_store(&hd.video.ended, 1);
            return 1;
        }
        if (hd.from > 0.0 && time + half < hd.from) {
            /* before the part's start (the seek goes to the key picture before it) */
            av_frame_unref(hd.video.frame);
            continue;
        }
        kept = keep_picture(&hd.video, time);
        av_frame_unref(hd.video.frame);
        return kept;
    }
}

/* --- The sound -------------------------------------------------------------------------------------- */

static double audio_time_next; /* where the next sound frame's time is taken from when it does not say */

/* swresample for a sound reader's decoded frame's format: stereo floats at OUT_RATE, and the room its
 * output goes to. Made once for a format, made again when it changes. 0 on a failure, the reason in
 * hd.why (a video's reader) or the reader's own (a voice's). */
static int make_swr(Reader *r, const AVFrame *f)
{
    AVChannelLayout stereo;
    int ret;
    if (r->swr != NULL && f->sample_rate == r->swr_rate && f->format == r->swr_format &&
        av_channel_layout_compare(&f->ch_layout, &r->swr_layout) == 0) {
        return 1;
    }
    swr_free(&r->swr);
    av_channel_layout_default(&stereo, 2);
    ret = swr_alloc_set_opts2(&r->swr, &stereo, AV_SAMPLE_FMT_FLT, OUT_RATE, &f->ch_layout,
                              (enum AVSampleFormat)f->format, f->sample_rate, 0, NULL);
    if (ret < 0 || r->swr == NULL) {
        av_say(r->why, sizeof(r->why), "no converter for the sound", ret);
        return 0;
    }
    ret = swr_init(r->swr);
    if (ret < 0) {
        av_say(r->why, sizeof(r->why), "the sound's converter cannot start", ret);
        swr_free(&r->swr);
        return 0;
    }
    r->swr_rate = f->sample_rate;
    r->swr_format = f->format;
    r->swr_layout = f->ch_layout;
    if (r->pcm == NULL) { /* the room: one decoded frame's samples, the slowest file's rate made ours */
        r->pcm_room = 65536;
        r->pcm = (float *)calloc((size_t)r->pcm_room * 2u, sizeof(float));
        if (r->pcm == NULL) {
            snprintf(r->why, sizeof(r->why), "out of memory for the sound");
            return 0;
        }
    }
    return 1;
}

/* Decodes some sound into the ring (or finds its end): within the part, through the fades. An error
 * ends the sound there (the reason logged). Returns 0 then, 1 otherwise. */
static int read_sound(void)
{
    for (;;) {
        const int got = read_frame(&hd.audio, "the sound cannot be decoded");
        AVFrame *f;
        double at;
        float *pcm;
        int made, skip = 0, keep, room;
        if (got < 0) {
            snprintf(hd.why, sizeof(hd.why), "%s", hd.audio.why);
            return 0;
        }
        if (got > 0) {
            return 1; /* the end: atomic_load(&hd.audio.ended) says so */
        }
        f = hd.audio.frame;
        if (f->nb_samples <= 0) {
            av_frame_unref(f);
            continue;
        }
        if (!make_swr(&hd.audio, f)) {
            snprintf(hd.why, sizeof(hd.why), "%s", hd.audio.why);
            av_frame_unref(f);
            return 0;
        }
        made = swr_convert(hd.audio.swr, (uint8_t **)&hd.audio.pcm, hd.audio.pcm_room, (const uint8_t **)f->extended_data,
                           f->nb_samples);
        at = frame_time(&hd.audio, f);
        av_frame_unref(f);
        if (made <= 0) {
            if (made < 0) {
                av_say(hd.why, sizeof(hd.why), "the sound cannot be converted", made);
                return 0;
            }
            return 1;
        }
        if (at < 0.0) {
            at = audio_time_next;
        }
        if (hd.from > 0.0 && at < hd.from) {
            /* before the part's start: left out */
            skip = (int)((hd.from - at) * OUT_RATE);
            if (skip > made) {
                skip = made;
            }
            at += (double)skip / (double)OUT_RATE;
        }
        keep = made - skip;
        if (hd.end > 0.0 && at + (double)keep / (double)OUT_RATE > hd.end) {
            /* the part's end: the sound up to it */
            const double kept = hd.end > at ? (hd.end - at) * OUT_RATE : 0.0;
            keep = keep < (int)kept ? keep : (int)kept;
            atomic_store(&hd.audio.ended, 1);
        }
        room = (int)track_room(&sound_track);
        if (keep > room) {
            keep = room; /* should not be (the caller kept the queue short); the ring never overflows */
        }
        pcm = hd.audio.pcm + 2 * skip;
        if (keep > 0 && (hd.fade_in > 0.0 || hd.fade_out > 0.0)) {
            for (int i = 0; i < keep; ++i) {
                const float level = fade_level(at + (double)i / (double)OUT_RATE);
                pcm[2 * i] *= level;
                pcm[2 * i + 1] *= level;
            }
        }
        if (keep > 0) {
            if (atomic_load(&sound_track.put) == hd.sound_base_put) {
                hd.sound_start = at; /* its first frame's time: the clock's zero */
            }
            track_put(&sound_track, pcm, keep);
        }
        audio_time_next = at + (double)keep / (double)OUT_RATE;
        return 1;
    }
}

/* The frames of this video's sound the device has played, and the seconds of it not yet played (in the
 * ring, or held by the device). */
static double sound_played(void)
{
    return (double)(track_played(&sound_track) - hd.sound_base_played);
}

static double sound_queued(void)
{
    return ((double)atomic_load(&sound_track.put) - (double)hd.sound_base_put - sound_played()) / (double)OUT_RATE;
}

/* --- The clock -------------------------------------------------------------------------------------- */

/* The video's clock, in seconds of the file's time: the sound played so far, else the counter less the
 * pauses; before the start, the first picture's time. */
static double clock_now(void)
{
    if (!atomic_load_explicit(&hd.started, memory_order_acquire)) {
        return hd.first_time;
    }
    if (!atomic_load_explicit(&hd.counter_clock, memory_order_acquire) && hd.has_sound) {
        return hd.sound_start + sound_played() / (double)OUT_RATE;
    }
    {
        const uint64_t now = atomic_load_explicit(&hd.paused, memory_order_acquire) ? hd.paused_at : counter();
        return hd.counter_base + (double)(now - hd.counter_start - hd.paused_ticks) / 1.0e9;
    }
}

/* Switches to the counter's clock from now on, starting at `time`. Under the lock. */
static void use_counter_clock(double time)
{
    hd.counter_base = time;
    hd.counter_start = counter();
    hd.paused_ticks = 0;
    if (atomic_load_explicit(&hd.paused, memory_order_acquire)) {
        hd.paused_at = hd.counter_start;
    }
    atomic_store_explicit(&hd.counter_clock, 1, memory_order_release);
}

/* Once the sound has all played -- or what is left of it has not moved for a quarter of a second, or the
 * device has played nothing of it for a second (it has no sound thread) -- the clock goes on from the
 * sound's end on the counter. Under the lock. */
static void follow_sound_end(void)
{
    const double queued = sound_queued();
    const long long flow = atomic_load(&hd.audio.ended) ? (long long)(queued * OUT_RATE) : (long long)sound_played();
    const uint64_t now = counter();
    /* paused, the device takes none of the sound: not a stall (else the video loses its sound for good) */
    if (!hd.still_set || flow != hd.still_queued || atomic_load_explicit(&hd.paused, memory_order_acquire)) {
        hd.still_queued = flow;
        hd.still_since = now;
        hd.still_set = 1;
    }
    if (atomic_load(&hd.audio.ended)) {
        if (queued <= 0.0 || now - hd.still_since > 250000000ull) {
            use_counter_clock(clock_now());
        }
    } else if (now - hd.still_since > 1000000000ull && !hd.stalled_said) {
        /* the sound goes nowhere (no device plays it): the pictures go on without it */
        hd.stalled_said = 1;
        log_present("movie hd: %s: its sound is not played; the video runs on the counter's clock", hd.path);
        use_counter_clock(clock_now());
    }
}

/* One turn of the thread while the video plays: decodes pictures and sound to keep them a little ahead
 * of the clock. 1 if it decoded something, 0 if nothing was needed, -1 if a picture cannot be decoded. */
static int decode_ahead(void)
{
    const double now = clock_now();
    int did = 0;
    if (!atomic_load(&hd.video.ended) && newest_time() < now + PICTURES_AHEAD) {
        if (!read_picture()) {
            return -1;
        }
        did = 1;
    }
    if (hd.has_sound && !atomic_load(&hd.audio.ended) && sound_queued() < SOUND_AHEAD) {
        if (!read_sound()) {
            atomic_store(&hd.audio.ended, 1); /* an error ends the sound there; the picture goes on */
            log_present("movie hd: %s: its sound ends where it cannot be decoded (%s)", hd.path, hd.why);
            hd.why[0] = '\0';
        }
        did = 1;
    }
    if (atomic_load_explicit(&hd.started, memory_order_acquire) && hd.has_sound &&
        !atomic_load_explicit(&hd.counter_clock, memory_order_acquire)) {
        pthread_mutex_lock(&lock);
        follow_sound_end(); /* the sound's end met, or its flow standing still: the counter's clock from here */
        pthread_mutex_unlock(&lock);
    }
    return did;
}

/* --- What is asked of it: settings.ini on the Switch, the environment in the PC's test build ---------- */

/* 1: the picture decodes on NVDEC when the console has it (settings.ini hd_movie_hw). */
static int decoder_wanted(void)
{
#ifdef __SWITCH__
    return khdays_switch_settings()->hd_movie_hw ? 1 : 0;
#else
    const char *const v = getenv("KHDAYS_HD_DECODER");
    return v != NULL && strcmp(v, "sw") == 0 ? 0 : 1;
#endif
}

/* The software decoder's frame threads (settings.ini hd_movie_threads). */
static int threads_wanted(void)
{
#ifdef __SWITCH__
    const int n = khdays_switch_settings()->hd_movie_threads;
    return n < 1 ? 1 : n > 4 ? 4 : n;
#else
    const char *const v = getenv("KHDAYS_HD_THREADS");
    const int n = v != NULL ? atoi(v) : 2;
    return n < 1 ? 1 : n;
#endif
}

/* 1: the picture alone, its sound not played (settings.ini hd_movie_sound). */
static int silent_wanted(void)
{
#ifdef __SWITCH__
    return khdays_switch_settings()->hd_movie_sound ? 0 : 1;
#else
    return getenv("KHDAYS_HD_SILENT") != NULL;
#endif
}

/* The decoder's thread on the core nothing else of the port is pinned to. */
static void pin_decoder(void)
{
#ifdef __SWITCH__
    khdays_switch_sys_pin(3, "the HD video's decoder");
#endif
}

/* --- The thread ------------------------------------------------------------------------------------- */

/* Opens the file: the picture's reader and its first picture, then the sound's. Whether the video can
 * play -- if not, hd.why says why. The decoder thread. */
static int open_readers(void)
{
    const int hardware = KHDAYS_PIX_HW != AV_PIX_FMT_NONE && decoder_wanted();
    const AVStream *stream;
    double fps;
    int w, h;
    av_quiet();
    if (hardware && av_hwdevice_ctx_create(&hd.device, KHDAYS_HW_DEVICE, NULL, NULL, 0) < 0) {
        hd.device = NULL;
        log_present("movie hd: NVDEC would not open; the picture decodes in software");
    }
    if (!open_reader(&hd.video, hd.path, AVMEDIA_TYPE_VIDEO, hd.device != NULL, threads_wanted(), hd.device)) {
        snprintf(hd.why, sizeof(hd.why), "%s", hd.video.why);
        av_buffer_unref(&hd.device);
        return 0;
    }
    stream = hd.video.format->streams[hd.video.stream];
    w = stream->codecpar->width;
    h = stream->codecpar->height;
    if (w <= 0 || h <= 0) {
        snprintf(hd.why, sizeof(hd.why), "the picture has no size");
        return 0;
    }
    hd.info.width = w & ~1; /* NV12's chroma has one sample per two columns and two rows */
    hd.info.height = h & ~1;
    hd.pitch = (hd.info.width + 255) & ~255;
    fps = av_q2d(stream->avg_frame_rate);
    if (fps <= 0.0) {
        fps = av_q2d(stream->r_frame_rate);
    }
    hd.info.fps = fps > 0.0 ? fps : 0.0;
    hd.duration = hd.video.format->duration > 0 ? (double)hd.video.format->duration / (double)AV_TIME_BASE : 0.0;
    if (hd.from > 0.0 && !seek_reader(&hd.video, hd.from)) {
        log_present("movie hd: %s cannot be seeked to %.2f s", hd.path, hd.from);
    }
    while (hd.count == 0 && !atomic_load(&hd.video.ended)) { /* the first picture */
        if (!read_picture()) {
            return 0;
        }
    }
    if (hd.count == 0) {
        if (hd.why[0] == '\0') {
            snprintf(hd.why, sizeof(hd.why), "the file has no picture");
        }
        return 0;
    }
    hd.first_time = hd.pictures[0].time;
    /* the sound: the track's counts now, its own counted from them (the track's run on, video after video) */
    hd.sound_base_put = atomic_load(&sound_track.put);
    hd.sound_base_played = track_played(&sound_track);
    atomic_store(&sound_track.flush_to, (unsigned)atomic_load(&sound_track.write));
    atomic_store(&sound_track.flush_set, 1);
    audio_time_next = hd.from;
    hd.has_sound = 0;
    if (!silent_wanted()) {
        if (!open_reader(&hd.audio, hd.path, AVMEDIA_TYPE_AUDIO, 0, 0, NULL)) {
            log_present("movie hd: %s: no sound to play (%s)", hd.path, hd.audio.why);
        } else {
            hd.has_sound = 1;
            if (hd.from > 0.0) {
                (void)seek_reader(&hd.audio, hd.from - 0.1);
            }
            while (!atomic_load(&hd.audio.ended) && sound_queued() < SOUND_AHEAD) {
                if (!read_sound()) {
                    log_present("movie hd: %s: its sound ends where it cannot be decoded (%s)", hd.path, hd.why);
                    hd.why[0] = '\0';
                    break;
                }
            }
        }
    }
    hd.info.channels = hd.has_sound ? 2 : 0; /* stereo floats at the device's rate, whatever the file's */
    hd.info.rate = hd.has_sound ? OUT_RATE : 0;
    if (!hd.has_sound) {
        use_counter_clock(hd.first_time);
    }
    log_present("movie hd: %s: %dx%d, %.3f frames a second, %.1f s, the picture %s%s%s", hd.path, hd.info.width,
                hd.info.height, hd.info.fps, hd.duration, hd.hardware ? "on NVDEC" : "in software",
                hd.has_sound ? ", with its sound" : ", no sound",
                (hd.from > 0.0 || hd.end > 0.0) ? ", a part of it" : "");
    return 1;
}

static void close_readers(void)
{
    close_reader(&hd.video);
    close_reader(&hd.audio);
    av_buffer_unref(&hd.device);
}

/* The video's thread: opens the file, then keeps decoding ahead until it is told to stop or a picture
 * fails. */
static void *run(void *unused)
{
    (void)unused;
    pin_decoder();
    if (open_readers()) {
        hd.open_ok = 1;
        hd.status = 0;
    }
    pthread_mutex_lock(&opened_lock);
    hd.opened = 1;
    pthread_cond_broadcast(&opened_cv);
    pthread_mutex_unlock(&opened_lock);
    while (hd.open_ok && !atomic_load_explicit(&hd.stop, memory_order_acquire)) {
        int did = 0;
        if (!atomic_load_explicit(&hd.paused, memory_order_acquire)) {
            did = decode_ahead();
            if (did < 0) {
                pthread_mutex_lock(&lock);
                hd.status = -1;
                pthread_mutex_unlock(&lock);
                break;
            }
        }
        khdays_theater_music_tick(clock_now(), atomic_load(&hd.started), atomic_load(&hd.paused));
        if (!did) {
            struct timespec until;
            /* nothing to do: wait a little, or until woken */
            clock_gettime(CLOCK_MONOTONIC, &until);
            until.tv_nsec += 2 * 1000 * 1000;
            if (until.tv_nsec >= 1000000000L) {
                until.tv_sec += 1;
                until.tv_nsec -= 1000000000L;
            }
            pthread_mutex_lock(&lock);
            if (!atomic_load_explicit(&hd.stop, memory_order_acquire)) {
                pthread_cond_timedwait(&wake, &lock, &until);
            }
            pthread_mutex_unlock(&lock);
        }
    }
    close_readers();
    return NULL;
}

/* --- movie_hd.h: the video ------------------------------------------------------------------------- */

/* The sounds' rings, made once. 0 when memory is out. */
static int tracks_alloc(void)
{
    if (sound_track.ring == NULL) {
        sound_track.frames = 32768;
        sound_track.mask = sound_track.frames - 1;
        sound_track.ring = (float *)calloc((size_t)sound_track.frames * 2u, sizeof(float));
    }
    if (voice_track.ring == NULL) {
        voice_track.frames = 32768;
        voice_track.mask = voice_track.frames - 1;
        voice_track.ring = (float *)calloc((size_t)voice_track.frames * 2u, sizeof(float));
    }
    return sound_track.ring != NULL && voice_track.ring != NULL;
}

/* The video closed: its thread stopped and joined, its pictures freed, its state back to none. The
 * theater's music with it, unless `next_follows` (1: another video opens at once, as a scene's
 * videos do; 2: one may follow in a moment) and the schedules carry the music on (theater_music.c,
 * as movie_hd_win.c's close_video). */
static void close_video(int next_follows)
{
    khdays_theater_music_close(next_follows);
    atomic_store(&sound_track.on, 0);
    if (hd.thread_up) {
        atomic_store_explicit(&hd.stop, 1, memory_order_release);
        pthread_mutex_lock(&lock);
        pthread_cond_broadcast(&wake);
        pthread_mutex_unlock(&lock);
        pthread_join(hd.thread, NULL);
        hd.thread_up = 0;
    }
    if (hd.open_ok) {
        log_present("movie hd: the video showed %ld pictures, %ld late (passed over), its picture at most "
                    "%.1f ms off its clock",
                    hd.shown, hd.late, hd.worst_offset * 1000.0);
    }
    pthread_mutex_lock(&lock);
    for (int i = 0; i < hd.count; ++i) {
        free(hd.pictures[i].data);
    }
    for (int i = 0; i < hd.spare_count; ++i) {
        free(hd.spare[i].data);
    }
    free(hd.pictures);
    free(hd.spare);
    hd.pictures = hd.spare = NULL;
    hd.count = hd.capacity = hd.spare_count = hd.spare_capacity = 0;
    hd.decoded = 0;
    hd.taken = -1;
    hd.status = 2; /* no video is open */
    hd.open_ok = 0;
    hd.opened = 0;
    hd.why[0] = '\0';
    hd.path[0] = '\0';
    hd.hardware = hd.has_sound = 0;
    hd.first_time = hd.duration = hd.from = hd.end = hd.fade_in = hd.fade_out = hd.sound_start = 0.0;
    hd.still_set = hd.stalled_said = 0;
    hd.shown = hd.late = 0;
    hd.worst_offset = 0.0;
    pthread_mutex_unlock(&lock);
    atomic_store(&hd.stop, 0);
    atomic_store(&hd.started, 0);
    atomic_store(&hd.paused, 0);
    atomic_store(&hd.counter_clock, 0);
}

/* The container's name for one of the port's paths. On the Switch a relative one is the port's home on
 * the card (start.c's working folder), said here whole so the reader needs no working folder. Never with
 * "sdmc:": FFmpeg takes "name:" for a protocol ("Protocol not found"); a bare "/..." is its file protocol,
 * and newlib opens it on the card (libnx's default device). */
static void keep_path(char *out, size_t size, const char *path)
{
#ifdef __SWITCH__
    if (strncmp(path, "sdmc:/", 6) == 0) {
        snprintf(out, size, "%s", path + 5);
        return;
    }
    if (path[0] != '/' && strchr(path, ':') == NULL) {
        snprintf(out, size, "/switch/khdays/%s", path);
        return;
    }
#endif
    snprintf(out, size, "%s", path);
}

int khdays_hd_open(const char *path, KhdaysHdInfo *info, char *why, size_t size)
{
    return khdays_hd_open_part(path, 0.0, 0.0, info, why, size);
}

/* The part of an open before it waits: the thread started on the file. Returns 1, or 0 with `why`. */
static int open_begin(const char *path, double from, double until, char *why, size_t size)
{
    close_video(1);
    if (!tracks_alloc()) {
        snprintf(why, size, "out of memory for the video's sound");
        return 0;
    }
    hd.from = from > 0.0 ? from : 0.0;
    hd.end = until > hd.from ? until : 0.0;
    hd.fade_in = next_fade_in;
    hd.fade_out = next_fade_out;
    next_fade_in = next_fade_out = 0.0;
    keep_path(hd.path, sizeof(hd.path), path);
    if (pthread_create(&hd.thread, NULL, run, NULL) != 0) {
        hd.thread_up = 0;
        hd.path[0] = '\0';
        snprintf(why, size, "no thread for it");
        return 0;
    }
    hd.thread_up = 1;
    return 1;
}

/* The part after the thread has said it opened (opened or not). Returns 1, or 0 with `why`. */
static int open_complete(KhdaysHdInfo *info, char *why, size_t size)
{
    if (!hd.open_ok) {
        snprintf(why, size, "%s", hd.why[0] != '\0' ? hd.why : "it cannot be played");
        khdays_hd_close();
        return 0;
    }
    *info = hd.info;
    atomic_store(&sound_track.on, 0); /* its sound waits for the start */
    /* the Menu Overhaul's ways with the music (theater_music.c): asked here, long after the game's
     * thread has run khdays_mods_scan (rom.cpp) -- khdays_mod_installed caches its first answer
     * (installed.c), so no thread may ask it before the scan. The PC's window.c asks at its first
     * redraw, which there is after the scan; this is the Switch's own equivalent. */
    khdays_theater_music_overhaul(khdays_mod_installed(KHDAYS_MOD_MENU_OVERHAUL));
    /* the theater's music, from the schedule beside the video (music/<stem>.txt); the path the
     * reader opened (keep_path's) names its folder, so the card's own is found whatever the
     * caller's path spelled. As the PC: the music kept from the video before goes on here. */
    khdays_theater_music_open(hd.path);
    return 1;
}

int khdays_hd_open_part(const char *path, double from, double until, KhdaysHdInfo *info, char *why, size_t size)
{
    if (!open_begin(path, from, until, why, size)) {
        return 0;
    }
    pthread_mutex_lock(&opened_lock);
    {
        const unsigned long long wait_at = khdays_waits_begin(); /* waits.h: `movie open' */
        while (!hd.opened) {
            pthread_cond_wait(&opened_cv, &opened_lock); /* the thread always says so, opened or not */
        }
        khdays_waits_end(KHDAYS_WAITS_MOVIE, wait_at);
    }
    pthread_mutex_unlock(&opened_lock);
    return open_complete(info, why, size);
}

int khdays_hd_open_begin(const char *path, double from, double until, char *why, size_t size)
{
    return open_begin(path, from, until, why, size);
}

int khdays_hd_open_poll(KhdaysHdInfo *info, char *why, size_t size)
{
    int opened;
    pthread_mutex_lock(&opened_lock);
    opened = hd.opened;
    pthread_mutex_unlock(&opened_lock);
    if (!opened) {
        return 0;
    }
    return open_complete(info, why, size) ? 1 : -1;
}

void khdays_hd_fades(double in, double out)
{
    next_fade_in = in > 0.0 ? in : 0.0;
    next_fade_out = out > 0.0 ? out : 0.0;
}

void khdays_hd_start(void)
{
    if (!hd.open_ok || atomic_load_explicit(&hd.started, memory_order_acquire)) {
        return;
    }
    if (atomic_load_explicit(&hd.counter_clock, memory_order_acquire)) {
        pthread_mutex_lock(&lock);
        hd.counter_start = counter();
        pthread_mutex_unlock(&lock);
    }
    atomic_store_explicit(&hd.started, 1, memory_order_release);
    if (hd.has_sound) {
        atomic_store(&sound_track.on, 1);
    }
    pthread_mutex_lock(&lock);
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&lock);
}

void khdays_hd_pause(int pause)
{
    if (!hd.open_ok || (atomic_load_explicit(&hd.paused, memory_order_acquire) != 0) == (pause != 0)) {
        return;
    }
    pthread_mutex_lock(&lock);
    if (pause) {
        hd.paused_at = counter();
    } else {
        hd.paused_ticks += counter() - hd.paused_at;
    }
    atomic_store_explicit(&hd.paused, pause != 0, memory_order_release);
    pthread_mutex_unlock(&lock);
    if (hd.has_sound) {
        /* the sound's ring is left alone meanwhile: nothing more of it reaches the device */
        atomic_store(&sound_track.on, !pause && atomic_load_explicit(&hd.started, memory_order_acquire) ? 1 : 0);
    }
    pthread_mutex_lock(&lock);
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&lock);
}

void khdays_hd_close(void)
{
    close_video(0);
}

void khdays_hd_close_scene_end(void)
{
    close_video(2);
}

int khdays_hd_status(char *why, size_t size)
{
    int status;
    pthread_mutex_lock(&lock);
    status = hd.status;
    if (status == 0 && atomic_load_explicit(&hd.started, memory_order_acquire) && atomic_load(&hd.video.ended) &&
        (!hd.has_sound || atomic_load_explicit(&hd.counter_clock, memory_order_acquire))) {
        /* every picture is decoded; it has ended once the last one was taken and its time has passed */
        const double last = hd.count > 0 ? hd.pictures[hd.count - 1].time : hd.first_time;
        const double frame = hd.info.fps > 0.0 ? 1.0 / hd.info.fps : 0.0;
        if ((hd.count == 0 || hd.pictures[hd.count - 1].number == hd.taken) && clock_now() >= last + frame) {
            status = 1;
        }
    }
    if (status == -1 && why != NULL && size > 0) {
        snprintf(why, size, "%s", hd.why);
    }
    pthread_mutex_unlock(&lock);
    return status;
}

void khdays_hd_set_gain(float g)
{
    atomic_store(&gain, g);
}

int khdays_hd_picture_begin(KhdaysHdPicture *picture)
{
    double now, half;
    int pick = -1;
    pthread_mutex_lock(&lock);
    if (!hd.open_ok || hd.count == 0) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    now = clock_now();
    half = hd.info.fps > 0.0 ? 0.5 / hd.info.fps : 0.0;
    for (int i = 0; i < hd.count && hd.pictures[i].time <= now + half; ++i) {
        pick = i;
    }
    if (pick < 0 || hd.pictures[pick].number == hd.taken) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    for (int i = 0; i < pick; ++i) {
        if (hd.pictures[i].number != hd.taken) {
            ++hd.late; /* its time passed before a refresh took it: it was never shown */
        }
        keep_spare(hd.pictures[i]);
    }
    memmove(hd.pictures, hd.pictures + pick, (size_t)(hd.count - pick) * sizeof(Picture));
    hd.count -= pick;
    hd.taken = hd.pictures[0].number;
    ++hd.shown;
    if (atomic_load_explicit(&hd.started, memory_order_acquire)) {
        const double off = now - hd.pictures[0].time;
        if ((off < 0.0 ? -off : off) > hd.worst_offset) {
            hd.worst_offset = off < 0.0 ? -off : off;
        }
    }
    picture->width = hd.pictures[0].width;
    picture->height = hd.pictures[0].height;
    picture->pitch = hd.pictures[0].pitch;
    picture->luma = hd.pictures[0].data;
    picture->chroma = hd.pictures[0].data + (size_t)hd.pictures[0].pitch * (size_t)hd.pictures[0].height;
    picture->time = hd.pictures[0].time;
    picture->fps = hd.info.fps;
    picture->level = fade_level(hd.pictures[0].time);
    pthread_cond_broadcast(&wake); /* there is room ahead now: the thread decodes on */
    return 1;                      /* the lock stays held until khdays_hd_picture_done */
}

void khdays_hd_picture_done(void)
{
    pthread_mutex_unlock(&lock);
}

static uint8_t clamp8(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

int khdays_hd_picture_rgba(uint8_t **rgba, size_t *capacity, int *w, int *h)
{
    int found = 0;
    pthread_mutex_lock(&lock);
    for (int i = 0; i < hd.count && !found; ++i) {
        const Picture *p = &hd.pictures[i];
        size_t need;
        if (p->number != hd.taken) {
            continue;
        }
        found = 1;
        need = (size_t)p->width * (size_t)p->height * 4u;
        if (*capacity < need) {
            uint8_t *grown = (uint8_t *)realloc(*rgba, need);
            if (grown == NULL) {
                found = 0;
                break;
            }
            *rgba = grown;
            *capacity = need;
        }
        *w = p->width;
        *h = p->height;
        /* NV12: the luma, then the chroma at half the rows, U and V interleaved; BT.709 limited range
         * in 16.16 fixed point (Y' = 1.164 (Y - 16), R += 1.793 V, G -= 0.213 U + 0.533 V, B += 2.112 U) */
        for (int y = 0; y < p->height; ++y) {
            const uint8_t *luma = p->data + (size_t)y * (size_t)p->pitch;
            const uint8_t *chroma = p->data + (size_t)p->pitch * (size_t)p->height + (size_t)(y / 2) * (size_t)p->pitch;
            uint8_t *out = *rgba + (size_t)y * (size_t)p->width * 4u;
            for (int x = 0; x < p->width; ++x) {
                const int yy = 76284 * (luma[x] - 16);
                const int u = chroma[(x & ~1)] - 128, v = chroma[(x & ~1) + 1] - 128;
                out[4 * x + 0] = clamp8((yy + 117504 * v + 32768) >> 16);
                out[4 * x + 1] = clamp8((yy - 13954 * u - 34903 * v + 32768) >> 16);
                out[4 * x + 2] = clamp8((yy + 138392 * u + 32768) >> 16);
                out[4 * x + 3] = 255;
            }
        }
    }
    pthread_mutex_unlock(&lock);
    return found;
}

/* --- The sound thread (sound_output_switch.c) -------------------------------------------------------- */

int khdays_hd_sound_mix(int16_t *out, int count, unsigned *movie, unsigned *voice)
{
    unsigned m = 0, v = 0;
    if (sound_track.ring != NULL && atomic_load_explicit(&sound_track.on, memory_order_acquire)) {
        m = (unsigned)track_mix(&sound_track, out, count, atomic_load_explicit(&gain, memory_order_relaxed));
    }
    if (voice_track.ring != NULL && atomic_load_explicit(&voice_track.on, memory_order_acquire)) {
        v = (unsigned)track_mix(&voice_track, out, count, atomic_load_explicit(&voice_gain, memory_order_relaxed));
        if (v < (unsigned)count) {
            atomic_fetch_add_explicit(&voice_dry, 1u, memory_order_relaxed);
        }
    }
    *movie = m;
    *voice = v;
    return (m | v) != 0;
}

void khdays_hd_sound_pushed(unsigned movie, unsigned voice)
{
    sound_track.flight[sound_track.flight_w++ & 63u] = movie;
    voice_track.flight[voice_track.flight_w++ & 63u] = voice;
    if (movie != 0u) {
        atomic_fetch_add_explicit(&sound_track.pushed, (long long)movie, memory_order_acq_rel);
        atomic_fetch_add_explicit(&sound_track.inflight, (long long)movie, memory_order_acq_rel);
    }
    if (voice != 0u) {
        atomic_fetch_add_explicit(&voice_track.pushed, (long long)voice, memory_order_acq_rel);
        atomic_fetch_add_explicit(&voice_track.inflight, (long long)voice, memory_order_acq_rel);
    }
}

void khdays_hd_sound_freed(unsigned n)
{
    for (unsigned i = 0; i < n; ++i) {
        const unsigned m = sound_track.flight[sound_track.flight_r++ & 63u];
        const unsigned v = voice_track.flight[voice_track.flight_r++ & 63u];
        if (m != 0u) {
            atomic_fetch_sub_explicit(&sound_track.inflight, (long long)m, memory_order_acq_rel);
        }
        if (v != 0u) {
            atomic_fetch_sub_explicit(&voice_track.inflight, (long long)v, memory_order_acq_rel);
        }
    }
}

/* --- A voice over the game (khdays_hd_voice_play) --------------------------------------------------- */

static pthread_mutex_t voice_lock = PTHREAD_MUTEX_INITIALIZER; /* the voice's files and clock against a stop */

static struct {
    pthread_t thread;
    int thread_up;
    atomic_int stop, paused, done;
    char **files;      /* the paths (UTF-8) */
    char **names;      /* their videos' names ("hd007b"): the subtitles' */
    long long *began;  /* each file's: the track's put (frames) when it began */
    int count, begun;
    uint64_t quiet_since; /* when the last of it was heard (0: not yet) */
} voice;

/* One file's sound into the voice's track, a little ahead of the device, to its end or a stop. The
 * voice's thread. */
static void voice_file(const char *file, int nth)
{
    Reader r;
    double put = 0.0; /* seconds of sound put into the track */
    int primed = 0;   /* the first of it is in: a buffer not filled from here on is a gap */
    if (!open_reader(&r, file, AVMEDIA_TYPE_AUDIO, 0, 0, NULL)) {
        log_present("voice: no voice in %s (%s)", file, r.why);
        return;
    }
    pthread_mutex_lock(&voice_lock);
    if (nth < voice.count) {
        voice.began[nth] = atomic_load(&voice_track.put);
        voice.begun = nth + 1;
    }
    pthread_mutex_unlock(&voice_lock);
    atomic_store(&voice_track.on, 1);
    while (!atomic_load_explicit(&voice.stop, memory_order_acquire)) {
        const double queued =
            (double)(atomic_load(&voice_track.put) - voice_place(&voice_track)) / (double)OUT_RATE;
        int got, made, room;
        if (atomic_load_explicit(&voice.paused, memory_order_acquire) || queued >= SOUND_AHEAD ||
            track_room(&voice_track) < 4096) {
            usleep(10 * 1000);
            continue;
        }
        got = read_frame(&r, "the voice cannot be decoded");
        if (got < 0) {
            log_present("voice: %s: its sound cannot be decoded (%s); it ends there", file, r.why);
            break;
        }
        if (got > 0) {
            break; /* its end */
        }
        if (!make_swr(&r, r.frame)) {
            log_present("voice: %s: %s; it ends there", file, r.why);
            av_frame_unref(r.frame);
            break;
        }
        made = swr_convert(r.swr, (uint8_t **)&r.pcm, r.pcm_room, (const uint8_t **)r.frame->extended_data,
                           r.frame->nb_samples);
        av_frame_unref(r.frame);
        if (made < 0) {
            log_present("voice: %s: its sound cannot be converted; it ends there", file);
            break;
        }
        room = (int)track_room(&voice_track);
        if (made > room) {
            made = room;
        }
        if (made > 0) {
            track_put(&voice_track, r.pcm, made);
            put += (double)made / (double)OUT_RATE;
            if (!primed && put > 0.1) {
                primed = 1;
                atomic_store(&voice_dry, 0u);
            }
        }
    }
    close_reader(&r);
    log_present("voice: %s: %.1f s of its sound %s, ran dry %u times", file, put,
                atomic_load_explicit(&voice.stop, memory_order_acquire) ? "before it was stopped" : "to its end",
                atomic_load(&voice_dry));
}

/* The voice's thread: the files' sound one after another; the track plays on what it holds. */
static void *voice_run(void *unused)
{
    (void)unused;
    khdays_switch_sys_thread_watch("the movie's voice"); /* CPU2's census row (switch_sys.h) */
    for (int i = 0; i < voice.count && !atomic_load_explicit(&voice.stop, memory_order_acquire); ++i) {
        voice_file(voice.files[i], i);
    }
    atomic_store(&voice.done, 1);
    return NULL;
}

void khdays_hd_voice_stop(void)
{
    if (!voice.thread_up) {
        return;
    }
    atomic_store(&voice.stop, 1);
    pthread_join(voice.thread, NULL);
    voice.thread_up = 0;
    atomic_store(&voice_track.on, 0); /* what its ring still holds is not played */
    pthread_mutex_lock(&voice_lock);
    for (int i = 0; i < voice.count; ++i) {
        free(voice.files[i]);
        free(voice.names[i]);
    }
    free(voice.files);
    free(voice.names);
    free(voice.began);
    voice.files = voice.names = NULL;
    voice.began = NULL;
    voice.count = voice.begun = 0;
    voice.quiet_since = 0;
    pthread_mutex_unlock(&voice_lock);
}

void khdays_hd_voice_play(const char *const *paths, int count)
{
    int n = 0;
    khdays_hd_voice_stop();
    if (count <= 0 || !tracks_alloc()) {
        return;
    }
    {
        char **const files = (char **)calloc((size_t)count, sizeof(*files));
        char **const names = (char **)calloc((size_t)count, sizeof(*names));
        long long *const began = (long long *)calloc((size_t)count, sizeof(*began));
        if (files == NULL || names == NULL || began == NULL) {
            free(files);
            free(names);
            free(began);
            return;
        }
        for (int i = 0; i < count && paths[i] != NULL; ++i) {
            /* its video's name, for its subtitles: the path's file name without its extension */
            const char *base = paths[i];
            char *dot;
            char kept[1024];
            for (const char *p = paths[i]; *p != '\0'; ++p) {
                if (*p == '/' || *p == '\\') {
                    base = p + 1;
                }
            }
            keep_path(kept, sizeof(kept), paths[i]); /* as the container reads it */
            files[n] = strdup(kept);
            names[n] = strdup(base);
            if (files[n] == NULL || names[n] == NULL) {
                free(files[n]);
                free(names[n]);
                files[n] = names[n] = NULL;
                continue;
            }
            dot = strrchr(names[n], '.');
            if (dot != NULL) {
                *dot = '\0';
            }
            n++;
        }
        voice.files = files;
        voice.names = names;
        voice.began = began;
        voice.count = n;
        voice.begun = 0;
        voice.quiet_since = 0;
    }
    if (n == 0) {
        khdays_hd_voice_stop();
        return;
    }
    atomic_store(&voice.stop, 0);
    atomic_store(&voice.done, 0);
    atomic_store(&voice.paused, 0);
    atomic_store(&voice_track.flush_to, (unsigned)atomic_load(&voice_track.write));
    atomic_store(&voice_track.flush_set, 1); /* the last voice's leftovers are not played */
    if (pthread_create(&voice.thread, NULL, voice_run, NULL) != 0) {
        log_present("voice: no thread for it");
        khdays_hd_voice_stop();
        return;
    }
    voice.thread_up = 1;
}

int khdays_hd_voice_clock(char *name, size_t size, double *seconds)
{
    int found = 0;
    pthread_mutex_lock(&voice_lock);
    if (voice.thread_up && voice.begun > 0) {
        const double heard = (double)voice_place(&voice_track) / (double)OUT_RATE;
        int file = 0;
        for (int i = 0; i < voice.begun; ++i) {
            if ((double)voice.began[i] / (double)OUT_RATE <= heard) {
                file = i;
            }
        }
        snprintf(name, size, "%s", voice.names[file] != NULL ? voice.names[file] : "");
        *seconds = heard - (double)voice.began[file] / (double)OUT_RATE;
        if (*seconds < 0.0) {
            *seconds = 0.0;
        }
        found = 1;
    }
    pthread_mutex_unlock(&voice_lock);
    return found;
}

int khdays_hd_voice_speaking(void)
{
    int speaking = 0;
    pthread_mutex_lock(&voice_lock);
    if (voice.thread_up) {
        const double unheard =
            (double)(atomic_load(&voice_track.put) - voice_place(&voice_track)) / (double)OUT_RATE;
        if (!atomic_load(&voice.done) || atomic_load(&voice.paused) || unheard > 0.0) {
            voice.quiet_since = 0;
            speaking = 1;
        } else {
            /* the last word heard: a moment's silence after it, as the theater leaves */
            if (voice.quiet_since == 0) {
                voice.quiet_since = counter();
            }
            speaking = counter() - voice.quiet_since < 700000000ull;
        }
    }
    pthread_mutex_unlock(&voice_lock);
    return speaking;
}

void khdays_hd_voice_pause(int pause)
{
    if (!voice.thread_up) {
        return;
    }
    atomic_store(&voice.paused, pause != 0);
    atomic_store(&voice_track.on, pause ? 0 : 1); /* its ring is left alone meanwhile */
}

void khdays_hd_voice_set_gain(float g)
{
    atomic_store(&voice_gain, g);
}
