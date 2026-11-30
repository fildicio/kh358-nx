# T09 — Generated-artifact hygiene (the ~380k-line blobs)

Tiny, optional, but it protects every future review: the B2 working diff was ~192,000
changed lines, of which the two regenerated blobs alone were ~383,000 written lines
(`port/host/render/generated/compose2d_cs.h`: 326,804 lines; `port/switch/shaders/
compose2d.comp.glsl`: 56,013). Every shader tweak rewrites them and buries the real change.

## Do (pick one; (a) is the safe default)

(a) `.gitattributes`:
        port/host/render/generated/*_cs.h linguist-generated
        port/switch/shaders/*.comp.glsl linguist-generated
    plus a note in CONTRIBUTING.md: review the hand-written `port/shaders/compose2d.hlsl`
    and `scripts/gen-switch-sources.sh`/`gen-dksh.py` output regenerates the blobs — do not
    read their diffs.

(b) Only if the build provably regenerates them: drop the two blobs from git and let
    `build-switch.sh` regen at build time. Verify a clean checkout builds before choosing
    this — if anything hand-touched the generated files, (b) loses history of it.

## Acceptance

The next shader commit's diff shows the `.hlsl` change (and a few hundred generated lines at
most), not 380,000.

Related, same spirit (HANDOFF item 11): `hd_3d_ds_cache` without `hd_3d_ds_lean` shows a
35.1–37.8 ms stall outside the GPU. Not the shipping combination — but if a wait exists
there, the full combination may pay it too. A one-run A/B, only if curious.
