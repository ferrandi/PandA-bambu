#!/usr/bin/env bash
# Check repair-submodule-clones.sh on local repositories: the broken clones of
# an interrupted checkout are removed and cloned again, an intact clone is left
# as it is.
#
# Usage: test-repair-submodule-clones.sh [<repair script>]
set -eu

repair=$(realpath "${1:-$(dirname "$0")/repair-submodule-clones.sh}")
work=$(mktemp -d)
trap 'rm -rf "${work}"' EXIT
export GIT_CONFIG_NOSYSTEM=1 HOME="${work}" GIT_AUTHOR_NAME=test GIT_AUTHOR_EMAIL=test@example.com \
   GIT_COMMITTER_NAME=test GIT_COMMITTER_EMAIL=test@example.com
git_() { git -c protocol.file.allow=always "$@"; }

for name in a b c d; do
   git init -q "${work}/${name}"
   git -C "${work}/${name}" commit -q --allow-empty -m initial
done
git init -q "${work}/super"
cd "${work}/super"
for name in a b c d; do
   git_ submodule add --quiet "../${name}" "deps/${name}"
done
git commit -qm initial

failures=0
check() {
   local what="$1"
   shift
   if ! "$@"; then
      printf 'FAIL: %s\n' "${what}"
      failures=$((failures + 1))
   fi
}
inode() { stat -c %i "$1"; }

intact=$(inode .git/modules/deps/a/config)
# Interrupted before git wrote the config: an empty git directory.
rm -rf .git/modules/deps/b
mkdir .git/modules/deps/b
# Interrupted while fetching: HEAD refers to an invalid branch, no object.
rm -rf .git/modules/deps/c/objects/* .git/modules/deps/c/refs/heads/*
printf 'ref: refs/heads/.invalid\n' >.git/modules/deps/c/HEAD
# Git directory removed by hand, the working directory still refers to it.
rm -rf .git/modules/deps/d

output=$(bash "${repair}" "$PWD")
printf '%s\n' "${output}"
check 'intact clone a removed' test "$(inode .git/modules/deps/a/config)" = "${intact}"
for name in b c d; do
   check "broken clone ${name} not reported" grep -q "broken clone of submodule deps/${name} " <<<"${output}"
done
check 'intact clone a reported' test -z "$(grep 'deps/a ' <<<"${output}")"
check 'submodule update failed' git_ submodule update --init --quiet
for name in a b c d; do
   check "submodule ${name} not checked out" git -C "deps/${name}" rev-parse -q --verify 'HEAD^{commit}' >/dev/null
done
check 'second run found a broken clone' grep -q 'No broken submodule clone' <<<"$(bash "${repair}" "$PWD")"

if [[ "${failures}" != 0 ]]; then
   exit 1
fi
printf 'repair-submodule-clones: passed\n'
