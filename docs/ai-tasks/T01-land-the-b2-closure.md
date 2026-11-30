# T01 — Land the B2 closure (commit the three days of verified work)

Size: ~30 min. Do this first — the fix set is proven on hardware (29 Nov 23:13 run) but sits
uncommitted (HANDOFF's own rule: commit before any experiment that could lose it).

## Do

1. `port/host/switch/compose2d_deko3d.c:1280` — the comment says "the 30 Nov canary run"; that
   run is **29 Nov 23:13** (every evidence file is `*-1129-*`). One-word fix.
2. Build: the usual `scripts/build-switch.sh` — the NRO must build clean. Note size + md5.
3. Commit exactly the verified set (leave the evidence dirs and crash logs on disk, untracked):
       git add HANDOFF.md \
               port/host/render/generated/compose2d_cs.h \
               port/host/switch/compose2d_deko3d.c \
               port/shaders/compose2d.hlsl \
               port/switch/shaders/compose2d.comp.glsl \
               port/switch/shaders/quads2d.frag.glsl \
               scripts/b2-analyze.py scripts/b2-band-head.py scripts/b2-corners.py \
               scripts/b2-front.py scripts/b2-where.py
   Message names the content and its proof, e.g.:
   "B2 closure: sticking band head compared, dump writer small-files-first + hd gating,
    Tiles barrier + RT unbind, canary/echo bits. Verified on hardware 29 Nov 23:13:
    9780 frames clean, scene 5 at f1606, canary ff00ff at slot 1."
4. Deploy the fresh NRO to the card the usual way (`scripts/package-switch.sh` or the direct
   copy) + md5 check, as every session does.

## Verify / Acceptance

- `git status` shows only the untracked evidence dirs; `git log -1` shows the commit.
- The card's NRO md5 matches the build.

Note: the audit once suspected a `dump_busy` lock race — retracted: the set is under the lock
(`compose2d_deko3d.c:1600`), the unlocked clear is benign. No change there.
