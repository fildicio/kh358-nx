#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# seq_jobs.h under ThreadSanitizer; five sabotages must fail (s3: 1223c's own fault, s4: 1230c's); sequence_switch.c's window side takes no job lock.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); h="$root/port/host/switch"; out="$root/build/tests/seq_jobs"
mkdir -p "$out/s1" "$out/s2" "$out/s3" "$out/s4" "$out/s5"
b() { cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=thread -I "$2" "$root/tools/tests/seq_jobs_test.c" -o "$out/$1"; }
b test "$h"; "$out/test"
sed 's/atomic_store_explicit(&s->state, state, memory_order_release)/atomic_store_explicit(\&s->state, state, memory_order_relaxed)/' "$h/seq_jobs.h" > "$out/s1/seq_jobs.h"
sed 's/return atomic_compare_exchange_strong_explicit(.*/(void)was; khdays_seq_give(s, to); return 1;/' "$h/seq_jobs.h" > "$out/s2/seq_jobs.h"
sed 's/^        khdays_seq_wake_clear(wake);/        (void)0;/' "$h/seq_jobs.h" > "$out/s3/seq_jobs.h"
sed 's/define KHDAYS_SEQ_WAKE_AUTOCLEAR 0/define KHDAYS_SEQ_WAKE_AUTOCLEAR 1/' "$h/seq_jobs.h" > "$out/s4/seq_jobs.h"
sed 's/ || \*run < KHDAYS_SEQ_URGENT_RUN/ || *run >= 0/' "$h/seq_jobs.h" > "$out/s5/seq_jobs.h"
for s in s1 s2 s3 s4 s5; do
    cmp -s "$h/seq_jobs.h" "$out/$s/seq_jobs.h" && { echo "$s changed nothing"; exit 1; }
    b t$s "$out/$s"
    if perl -e 'alarm 30; exec @ARGV' "$out/t$s" >/dev/null 2>&1; then echo "sabotage $s not caught"; exit 1; fi
done
grep -q "job_lock" "$h/sequence_switch.c" && { echo "the job lock is back"; exit 1; }
echo "seq_jobs_test.sh: PASS (5 sabotages caught)"
