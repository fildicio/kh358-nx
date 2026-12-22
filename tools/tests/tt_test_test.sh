#!/bin/sh
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); mkdir -p "$root/build/tests"
cc -Wall -Wextra -fsanitize=address,undefined -o "$root/build/tests/tt_test_test" "$root/tools/tests/tt_test_test.c" "$root/port/host/switch/tt_test.c"
"$root/build/tests/tt_test_test"
