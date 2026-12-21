#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
REPO_NAME="${NEXORA_REPO_NAME:-nexora-linux}"
for command in git gh; do command -v "$command" >/dev/null 2>&1 || { echo "Missing $command. Install Git and GitHub CLI." >&2; exit 1; }; done
gh auth status >/dev/null 2>&1 || { echo "Run gh auth login first." >&2; exit 1; }
cd "$ROOT"
if git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    if git remote get-url origin >/dev/null 2>&1; then echo "Existing origin detected; refusing to push." >&2; exit 1; fi
else
    git init --initial-branch=main
fi
git add -A
# Refuse to publish anything that looks like a secret.
if git diff --cached --name-only | grep -Eiq '(^|/)(\.env(\..*)?|id_(rsa|ed25519).*|.*\.(pem|key|p12|pfx|gpg|kdbx)|secrets.*)$'; then
    git reset -q
    echo "Refusing to publish: files that look like secrets are staged." >&2
    exit 1
fi
if ! git diff --cached --quiet; then
    git -c user.name="NEXORA Linux" -c user.email="nexora@users.noreply.github.com" commit -m "Initial NEXORA Linux prototype"
fi
gh repo create "$REPO_NAME" --private --source "$ROOT" --remote origin --push --description "Arch-based Linux prototype with XFCE and native tools"
printf '\nPrivate repository created and pushed.\n'
