#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Installs the pre-push hook that runs scripts/check-no-game-data.sh on every push.
set -euo pipefail
root="$(git rev-parse --show-toplevel)"
hook="${root}/.git/hooks/pre-push"
cat > "${hook}" <<'HOOK'
#!/usr/bin/env bash
# git gives "<local ref> <local sha> <remote ref> <remote sha>" per pushed ref
zero=0000000000000000000000000000000000000000
while read -r _ local_sha _ remote_sha; do
    [[ "${local_sha}" == "${zero}" ]] && continue
    if [[ "${remote_sha}" == "${zero}" ]]; then
        range="origin/main..${local_sha}"
    else
        range="${remote_sha}..${local_sha}"
    fi
    "$(git rev-parse --show-toplevel)/scripts/check-no-game-data.sh" "${range}" || exit 1
done
HOOK
chmod +x "${hook}"
git config merge.ours.driver true   # .gitattributes: README.md keeps this fork's version in merges
echo "installed ${hook} and the README merge driver"
