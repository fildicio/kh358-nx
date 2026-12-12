# The theater's music over the HD videos, on the Switch

Branch `fix-theater-music` — the HD cutscenes' own music (`music/hdNNN.txt`'s cues and the
`bgm_NNN.ogg` beside them on the SD) now plays on the Switch as it already does on the PC.

## The architect's review (12 Dec): fixes and the options taken

- **Point 1 (the mods cache).** `khdays_mod_installed` caches its first answer (`installed.c`), and
  the window thread's first loop iteration runs before the game's `khdays_mods_scan` (rom.cpp) —
  a look there would cache "not installed" for the whole session. **Option taken: ask where a video
  opens** (`khdays_hd_open_part`, just before `khdays_theater_music_open`), which runs long after
  the scan. The other option (re-evaluate in the poll once the scan is done) needs a scan-done
  signal that `installed.c` does not expose; this one touches no runtime code and keeps the PC's
  timing semantics (set up before the first video, never before the scan).
- **Point 2 (the sound thread must not block).** The sound thread carries the whole game's audio;
  the feeder thread holds the stream's lock while it resamples a put (thousands of frames). **Option
  taken: `pthread_mutex_trylock` in `khdays_music_stream_mix`** — a stream whose feed is mid-put is
  skipped for that buffer (a 5 ms gap of music, the review's own trade) and the gain is an atomic
  float read outside any lock. The lock-free SPSC ring was the alternative; the trylock is the
  smallest change that removes every blocking path from the sound thread, and the skip window is
  only the resample's few hundred µs once per ring refill. The feeder is also pinnable now:
  `khdays_music_stream_set_thread_init` (music_stream.h) runs at the head of the feed thread and
  `sound_output_switch.c` sets it to `khdays_switch_sys_pin(2, ...)` — the Ogg decode lands beside
  the sound thread on core 2, never on the game's core 0 (HANDOFF "Threads").
- **Point 3 (NULL dereference).** `SDL_PutAudioStreamData` read `s->channels` before its NULL check;
  the check now comes first (concept: validate before you dereference).
- **Point 4 (the test).** Extended, see "Test" below; it also compiles against the Switch's SDL shim
  header, not real SDL, and the `-DMUSIC_SABOTAGE` build (the frame kept between puts dropped) must
  be caught — `tools/tests/theater_music_test.sh` gates both, and the test is registered in the
  CTest list (`khdays-theater-music`) beside `khdays-music-schedule-test`.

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
| `port/host/switch/movie_hd_switch.c` | drives the music as `movie_hd_win.c` does: `khdays_theater_music_tick(clock_now(), started, paused)` in the player loop, `khdays_theater_music_close(next_follows)` first in `close_video`, `khdays_theater_music_open(hd.path)` after a successful open — and `khdays_theater_music_overhaul(khdays_mod_installed(...))` just before it (review point 1) |
| `port/host/switch/window_switch.c` | its log lines (`theater music: …` in the session log) and `khdays_theater_music_poll()` per frame — no `khdays_mod_installed` here (review point 1) |
| `port/host/switch/sound_output_switch.c` | `khdays_music_stream_mix` in the sound thread's mix (after the video's own sound and the menu cues); the music feed threads pinned to core 2 via `khdays_music_stream_set_thread_init`; `khdays_sound_output_set` now forwards the volume categories as the PC's does (nothing calls it yet — the Switch has no volume settings — so behaviour is unchanged) |
| `port/switch/CMakeLists.txt` | `../host/movies/theater_music.c`, `../host/movies/music_schedule.c`, `../host/switch/music_stream.c` |
| `port/tests/theater_music_test.c`, `port/tests/theater_music_fake/stb_vorbis.c` | the host test and its fake decoder (extended per review point 4) |
| `tools/tests/theater_music_test.sh` | the host test's runner: the plain build must PASS, `-DMUSIC_SABOTAGE` must FAIL |
| `port/CMakeLists.txt` | `khdays-theater-music` in the CTest list beside `khdays-music-schedule-test` (POSIX hosts) |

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
with no schedule playing nothing — with the output silent afterwards. A first check mixes a known
ramp through a stream alone — put cut in two, so the frames the resample keeps between puts must
come out in order — because a flat test tone cannot show a frame-order fault. Per review point 4
the stream checks grew: the resample round-trip at **44.1 kHz and 48 kHz** (one put vs cuts of odd
sizes must mix sample-for-sample equal, and the ramp rise then fall), pause/resume continuing the
sequence (1,2,3, hold, 4,5,6 — no restart), and a destroy from **inside** the feed's callback
returning within 500 ms. `tools/tests/theater_music_test.sh` builds it plain (must pass) and with
`-DMUSIC_SABOTAGE` — which drops the frame the resample keeps between puts (the class of bug the
flat tone hid) — and requires the test to fail it (it does: 3 checks, every run). The test is also
in the CTest list as `khdays-theater-music`. All checks pass.

## Risks

- **CPU**: the Ogg decode runs on the music's own thread, pinned beside the sound thread on core 2
  (`khdays_music_stream_set_thread_init` → `khdays_switch_sys_pin`) so it never lands on the game's
  core 0. Core 2 also carries the compose helper, so a heavy scene could make the feed late — the
  ring's 0.7 s of margin covers that, and if the sound thread finds a feed mid-put it simply skips
  that stream for one 5 ms buffer (review point 2's trylock: a gap of music, never of the game's
  sound).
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
