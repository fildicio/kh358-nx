# The theater's music over the HD videos, on the Switch

Branch `fix-theater-music` — the HD cutscenes' own music (`music/hdNNN.txt`'s cues and the
`bgm_NNN.ogg` beside them on the SD) now plays on the Switch as it already does on the PC.

## Root cause

Nothing on the Switch drove it. The music is one portable file (`port/host/movies/theater_music.c`,
shared with the PC), but its three hooks were PC-only: `movie_hd_win.c` opened/ticked/closed it with
the video, `window.c` gave it the log and the Menu Overhaul's behaviour, and `sound_output.c` played
its tracks on a real SDL3 audio device. The Switch player (`movie_hd_switch.c`) said so in its own
comment — "What it leaves out is the theater's music" — and `close_video` even discarded the PC's
`next_follows` argument, which the from/to carry-over between videos is built on. The SDL3 shim had
no audio streams at all (and not even `SDL_CompareAndSwapAtomicPointer`, which the music's track
bookkeeping uses).

## Files changed

| File | What |
| --- | --- |
| `port/host/movies/theater_music.c` | one line: the cue-start message, now `hdNNN cue <track> at frame N (%.1f s into it)` |
| `port/host/switch/include/SDL3/SDL.h` | `SDL_CompareAndSwapAtomicPointer`; the audio-stream surface (`SDL_OpenAudioDeviceStream`, `SDL_PutAudioStreamData`, `SDL_SetAudioStreamGain`, pause/resume/destroy) |
| `port/host/switch/music_stream.c`, `music_stream.h` | **new**: those streams over the sound thread's mix — a feeder thread per stream decoding into a ring of 48 kHz stereo (resampled as the samples are put in), `khdays_music_stream_mix` adding every open ring to each buffer with its gain |
| `port/host/switch/movie_hd_switch.c` | drives the music as `movie_hd_win.c` does: `khdays_theater_music_tick(clock_now(), started, paused)` in the player loop, `khdays_theater_music_close(next_follows)` first in `close_video`, `khdays_theater_music_open(hd.path)` after a successful open |
| `port/host/switch/window_switch.c` | its log lines (`theater music: …` in the session log), the Menu Overhaul's behaviour at start-up, and `khdays_theater_music_poll()` per frame |
| `port/host/switch/sound_output_switch.c` | `khdays_music_stream_mix` in the sound thread's mix (after the video's own sound and the menu cues); `khdays_sound_output_set` now forwards the volume categories as the PC's does (nothing calls it yet — the Switch has no volume settings — so behaviour is unchanged) |
| `port/switch/CMakeLists.txt` | `../host/movies/theater_music.c`, `../host/movies/music_schedule.c`, `../host/switch/music_stream.c` |
| `port/tests/theater_music_test.c`, `port/tests/theater_music_fake/stb_vorbis.c` | **new**: the host test and its fake decoder |

Nothing else changed: `music_schedule.c` (the cue parser) is the PC's own, and the decoding is the
stb_vorbis already linked through `khdays-sound` — no new library.

## How the sync works

The video clock is the master (`clock_now()`: the sound the device has played, else the monotonic
counter less the pauses). Each `tick` asks the schedule which cue the clock's frame falls in and
starts its track **seeked to the sample that frame stands at** — `(frame - cue.first) / rate *
track_rate` — so a cue that comes while the pause menu is up starts on the resume, at the resume's
frame, and a video opened late into a cue is put in step at once. After that the music free-runs at
the track's own rate; the pause menu holds the stream (`SDL_PauseAudioStreamDevice`), the resume
plays it on. Volume ramps become the stream's gain every tick. `to`/`from field` keeps the same
stream across `close(1)` → `open` (the same track playing, no reseek); `to stop` or no next video
fades it out. No `music/hdNNN.txt` beside the video means nothing is scheduled, nothing plays, the
log says `opened, no music schedule` — default behaviour untouched.

On the PC the tracks play on SDL3 streams of their own; here `music_stream.c` is that surface: the
track's feed callback decodes on a **thread of its own** (never the sound thread) into a ring of
32768 stereo frames at 48 kHz, resampled linearly as the samples are put in (the same resample the
game's own mix takes). The sound thread only reads the rings and adds them, gained and saturated,
to each buffer of the device — the same path the mp4's own AAC sound takes (`sound_output_switch.c`).

## Test

`port/tests/theater_music_test.c`, run on a Mac (no Switch hardware, no shader rebuild):

```
cc -std=gnu17 -I port/host/switch/include -I port/host/switch -I port/tests/theater_music_fake \
   port/host/switch/music_stream.c port/host/movies/theater_music.c port/host/movies/music_schedule.c \
   port/tests/theater_music_test.c -lpthread -o theater_music_test && ./theater_music_test
```

It plays a whole pair of videos over the real `theater_music.c`, `music_schedule.c` and
`music_stream.c`, with the fake decoder of `theater_music_fake/stb_vorbis.c` (a tone that records
its seeks): the cue starting at its frame 33 and the seek its late start owes (4410 samples of
44100 for 3 frames of 30 fps), the ramp's 75 % level showing in the mixed samples, the pause's
silence and the resume, the track looping back to its sample 1000, `to field` → `from field`
carrying the same track into the next video with no new seek, the fade-out at the end, and a video
with no schedule playing nothing. A first check mixes a known ramp through a stream alone — put
cut in two, so the frames the resample keeps between puts must come out in order — because a flat
test tone cannot show a frame-order fault. All checks pass.

## Risks

- **CPU**: the Ogg decode runs on the music's own thread. The threads are pinned (game core 0,
  window core 1, sound core 2, video decoder core 3), so the feed thread lands wherever the OS
  takes it and can cost a little of a busy core. Vorbis at 44.1 kHz stereo is a small load on a
  1 GHz A57, and one track plays at a time, but a stutter under a heavy scene would come from
  here — see the log's timing notes below.
- **Memory**: one stream is 32768 × 2 ch × 4 B ≈ 256 KB, plus the decoder's own buffers (stb_vorbis
  asks for some MB only while a track is open). At most 4 streams exist at once (the table in
  `music_stream.c`) but the schedules use one or two.
- **The mix's latency**: a stream's ring is filled ~0.7 s ahead; the seek at cue start is done at
  the tick, so the sound comes one small ring-fill later than the frame — a few tens of ms, the
  same order as the video's own sound ring. Nothing measures this on hardware yet.
- **Volumes**: `khdays_sound_output_set` is wired but nothing calls it (no volume settings on the
  Switch yet), so the music plays at the master level 1.0, as the video's sound does.

## What to look for in the log

One line per cue started (session log, `theater music: ` prefix):

```
theater music: hd023 cue bgm_023 at frame 90 (3.0 s into it)
```

Also useful: `hdNNN: opened, its music schedule read (from …, to …)` (or `no music schedule`),
`the music <track> goes on from the video before` (carry-over worked), `fades out after … s`
(end), and `no video took the music on` / `cannot be read` (a schedule that points at a missing
`.ogg`). A scene that changes video should show `closed (a video follows, …)` and no fade-out
between its parts. If a scene's music is out of step with the picture, the cue line's frame vs the
video's frame at that moment is the first thing to compare.
