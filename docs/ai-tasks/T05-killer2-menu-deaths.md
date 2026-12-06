# T05 — Killer #2: the menu deaths (dead-queue raise from khdays_compose2d_nx_submit)

Status: open but bounded. Four symbolized reports, 18:07–20:03 on 29 Nov — **all predating
the band-base alignment fix** (the killer-#1 class). None since; unproven either way.
HANDOFF item 15: no performance number is worth taking until the game survives a session.

## The decision tree

(a) **T02's menu soak produced no new report** → likely the same root as killer #1 (all four
    reports came from pre-fix binaries). Run one more long menu-heavy session on the current
    NRO; if it also stays clean, mark closed-with-confidence in HANDOFF and re-open on any
    new report. Cheap — costs nothing but play time.
(b) **It dies AND a BMP was dumped** → the dump's fence held: read what the compose held
    (empty command panel? the 18:07 log's symptom: the attack menu missing?), with the
    desc/pages pairs guaranteed by the small-files-first fix.
(c) **It dies with NO BMP** → the fault is before the dump's fence. Build a diagnostic
    libdeko3d: the input validation exists but is `#ifdef DEBUG`
    (deko3d `cmd_bind_common.cpp:18` → `checkBuffers` returns `DkResult_MisalignedData`) —
    **silent in release**, the exact error class that cost an evening on 29 Nov. A DEBUG
    libdeko3d NRO names the fault at record time instead of dying in the queue.

Only after (c), bisect: `1856ba21` ↔ `1aa94431` (base in `../khdays-bisect-base`), one long
menu session per binary.

## Free cross-checks

- The deko3d-leak hypothesis: if T04's truthful print shows free memory really falling with
  session length AND menu frames record >1 KiB control chunks (big compose lists), the
  `dkCmdBufClear` leak (T06) could be the poison — the patched deko3d would prove it in one
  run. Weak so far (a 9780-frame session with menu sections survived), but free to watch.
- Keep one DEBUG/validation libdeko3d NRO standing after this closes: it short-circuits the
  next crash evening (two evenings were spent finding what it prints for free).

## Acceptance

Either (a) closed after two clean soaks, or a reproduced death with a named binary and the
raise's cause as a HANDOFF paragraph.
