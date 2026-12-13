# Qwen 4 as a helper for coding agents (allowed by the user, 13 Dec)

Local Qwen 4 (via cline) may be used for mechanical work to save tokens. Command (from any directory):

    command cline --act --data-dir "$HOME/.cline/qwen-data" -P ollama-local -m qwen4-cline \
      --auto-approve true --compaction basic --thinking medium -c <working dir> "Read <task file> and do exactly what it says. You are in act mode."

`--act` is required (without it cline stays in plan mode and cannot write).

## Use it for
- Parsing logs into tables (per-window stats, top-N lists, grep surveys of a big log).
- Running the host tests/scripts and summarising pass/fail lines.
- Boilerplate: settings-parse/echo/template additions copied from a sibling setting, mechanical renames, doc tables.
- Reading many files to answer one narrow question ("which functions call X?").

## Never for
- Switch builds, cmake/ninja on port/switch, shader work, anything touching the SD card, other worktrees, git history (no reset/clean/rm -rf/force).
- Correctness-critical logic (the lever's equality guards, bit-exact tests): you write and review those yourself.

## How
- Put the job in a TASK.md under evidence/qwen/ with exact commands, "stop at the first error", "no rm", "write only inside evidence/qwen/".
- Read and verify Qwen's output yourself before relying on it (re-check one number against the source).
- Mention in the report which numbers/files came from Qwen.
