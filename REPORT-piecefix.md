# REPORT-piecefix: the GPU side of pic_piece_lean, audited against the CPU model

Branch `piecefix2`. Scope: `port/switch/shaders/onescreen_piece.comp.glsl` and every host surface
that feeds it (`onescreen_deko3d.c`/`.h`), checked line by line against the CPU model
(`pic_piece.h`, `pic_buckets.h`, `bin_tiles`/`split_tiles`) and against the proven siblings
(`onescreen_lean.comp.glsl`, the generated `onescreen.comp.glsl`, commits `9c70f636`/`10e294db`).

## Verdict: no defect found with certainty -- no fix made (nothing to fix without guessing)

Every suspect class in the brief was checked and MATCHES the CPU model and/or the proven lean
sibling. The run68 blank is not attributable to the piece pass: pic_quads was flipping in the same
windows and was later confirmed to blank on its own; run71's "on" windows had 0 animated pictures.
Nothing proves the piece pass guilty, and nothing proves it working -- so no code was changed.

### Evidence (each suspect, file:line, checked)

1. **Shader bindings / descriptors** -- `onescreen_piece.comp.glsl:11-79` declares SSBO 0 `shapes`
   (the lists buffer), SSBO 2 `pieces_1` (the 32-word `KhdaysPiece` records), UBO 0 `Params`, images
   0-7, samplers 0-1. The host binds `buffers[5] = {shapes, keys, pieces, hd, ov}` at Compute slots
   0-4 (`onescreen_deko3d.c:1868-1888`), images via `describe()` at `AT_DESCRIPTORS` (call sites
   `1840-1849`, out_picture = slot 4 = `nx.picture[slot]`, shader binding 4), one sampler set at
   `AT_SAMPLERS` (`1886`). Identical to `onescreen_lean.comp.glsl`'s proven contract apart from the
   pieces SSBO, which matches the generated shader's binding 2 exactly (`onescreen.comp.glsl:170-173`
   uses the same slice indexing).
2. **Uniform block std140 vs the host struct** -- glslang reflection of the compiled shader puts
   every `Params` field at the word `onescreen_deko3d.h:60-85`'s `KHDAYS_PARAM_WORD` pins assert
   (55 words, `sizeof` pinned). The block is byte-identical to `onescreen_lean.comp.glsl`'s.
3. **Params upload offset 0xb00** -- `AT_PARAMS_PIECE = 0xb00` (`onescreen_deko3d.c:127`), 0x100
   words: no overlap with `AT_CMD = 0x1000` or any other pool region; `nx.fixed` is
   `DkMemBlockFlags_CpuUncached` (`:352`) so no cache flush is needed; the copy (`:1826-1833`)
   writes the real params and then `piece_p->split_lean`.
4. **List buffer offset / count** -- the lists buffer layout is
   `[shape words][bins][split list][keys][pieces]` (`:1685-1698`); `to->lists = only_shape_bytes/4`
   is the bins base (`:1744`) and the shader's `Params.lists + tile` reads match `bin_tiles`'
   two tables (`bins[t]` / `bins[tiles+1+t]`, `:1071-1087`); `piece_p->split_lean =
   only_shape_bytes/4 + bin_words + split_words_n - split_piece` (`:1832`) points at the piece
   slice list, which `split_tiles` writes as the split list's last words (`:1269-1274`). The
   pieces' records are uploaded at `pieces_at = ALIGN(keys_at + key_bytes, 0x100)` with
   `PIECE_BYTES = 128` = the shader's `index * 32` words (`onescreen_piece.comp.glsl:325`).
5. **Dispatch size** -- `dkCmdBufDispatchCompute(cmdbuf, params->scale, params->scale, split_piece)`
   (`:2139`), the lean/walk/slim dispatches' exact shape; it runs also with `raster_on`, and the
   `else` at `:2160` is only the no-list fallback. Barriers at `:1881` and `:2162`.
6. **Output image binding** -- `describe(4, &nx.picture[slot])` (`:1844`) = shader binding 4
   `out_picture` (`onescreen_piece.comp.glsl:74`).
7. **Missing barrier** -- none missing: the piece pass writes only its own tiles (comment `:2132`),
   like the lean pass it replaces.
8. **Shader never compiled/loaded** -- load and code-room lines exist and match the siblings'
   pattern (`:397-400`, `:337-357`); run68/run71 both log
   `pic_piece_lean's shader (onescreen_piece.comp, 114432 bytes) ready`.
9. **uam miscompile shapes** -- the walk region (`onescreen_piece.comp.glsl:302-369`) is the
   shared text with lean plus `animated_at`, and the CPU test compiles that exact text as C++:
   491,520 texels, 491,425 exact, 95 within one 8-bit level, 0 failures
   (`tools/tests/pic_piece_test.cpp`). Scratch is not a silent-blank class: deko3d throttles or
   `DK_ERROR`s (`third-party/deko3d/source/maxwell/gpu_compute.cpp:91-102`).

## New check (build-time, sabotage must FAIL)

`scripts/check-gl2d-bindings.py` (the build's **bindings-check**, run by `scripts/build-switch.sh`)
now also audits the piece family against `onescreen_deko3d.c`/`.h`:

- `onescreen_piece.comp.glsl`'s declared bindings and names against a contract that names what the
  host binds in each slot (buffers 0/2, UBO 0, images 0-7, samplers 0-1);
- the `Params` block's std140 word offsets against the header's `KHDAYS_PARAM_WORD` pins (a field
  reordered or inserted fails the build instead of silently corrupting neighbours);
- the fixed pool's regions (`AT_*`): evaluated, 0x100-aligned uniform copies, pairwise disjoint,
  inside `FIXED_BYTES` -- a params copy moved onto another's words fails;
- 15 call-site patterns in `onescreen_deko3d.c` (the `buffers[5]` table's order, the piece
  dispatch's uniform extent `AT_PARAMS_PIECE`, `piece_p->split_lean`, the pieces' upload, the
  descriptor/sampler sets, the shader's load and code room).

`tools/tests/pic_piece_test.sh` gained section (4): the check must PASS on the tree, and four
sabotage copies must FAIL it (verified):

| sabotage | caught as |
|---|---|
| `sab_bind`: the pieces' SSBO moved to binding 3 | "declares ssbo 'pieces_1' at binding 3 -- not in the contract" |
| `sab_word`: a `Params` field dropped | "Params.scale3d compiles to cbuffer word 39, the host says 40" |
| `sab_at`: `AT_PARAMS_PIECE` moved to 0x800 | "AT_PARAMS_LI (0x800..0x900) overlaps AT_PARAMS_PIECE" |
| `sab_list`: `piece_p->split_lean` line dropped | "the call for the piece list's offset is GONE" |

## Test output

```
$ bash tools/tests/pic_piece_test.sh
pic_piece_test: 491520 texels, 491425 exact, 95 within one level, 0 failures
pic_piece_test.sh: sab_plain build FAILS as required
pic_piece_test.sh: sab_box build FAILS as required
pic_piece_test.sh: sab_blend build FAILS as required
pic_piece_test.sh: sab_bind check FAILS as required
pic_piece_test.sh: sab_word check FAILS as required
pic_piece_test.sh: sab_at check FAILS as required
pic_piece_test.sh: sab_list check FAILS as required
pic_piece_test.sh: PASS
```

`pic_piece_lean` stays default off (`profile_switch.c` initializer `0, /* pic_piece_lean:`, asserted
by the test).

## Build output

`bash scripts/build-switch.sh` (devkitpro/devkita64 Docker, as designed) -- exit 0:

```
[326/326] Linking CXX executable khdays.elf
tls-check: PASS, 305 thread-pointer call sites, the probe's pair present
dksh-check: PASS, 93 modules, all headers sane, no unproven driver constbufs
bindings-check: PASS, 8 shader stages audited, every declared binding has its emitter call
diag-hooks-check: PASS
Built /Users/filippo/Desktop/khdays-port-piecefix2/build-switch/khdays.nro
exit=0
```

Environment note (not a repo defect): the Docker VM is 8.3 GB shared with other worktrees' builds;
uam occasionally gets OOM-killed while compiling the largest generated shaders (a silent non-zero
exit from `gen-dksh.py`). Compiling with the VM free (or retrying, ninja keeps finished outputs)
converges; nothing in the tree is wrong.
