#!/usr/bin/env bash
# Remove the submodule clones that an interrupted job left broken in a reused
# workspace, so that the next "git submodule update" clones them again.
#
# A job cancelled while actions/checkout clones a submodule leaves the git
# directory of that submodule (.git/modules/<name>) without a HEAD commit.
# actions/checkout cleans only the working tree of the superproject, and git
# does not clone again a submodule whose git directory exists, so every later
# job on the same runner fails in "git submodule sync" or "git submodule
# update".
#
# Run it after the superproject is checked out (it reads .gitmodules) and
# before the submodules are updated.
#
# Usage: repair-submodule-clones.sh [<superproject directory>]
set -u

cd "${1:-.}" || exit 0
[[ -d .git/modules && -f .gitmodules ]] || exit 0

# The runner may not own the workspace: do not let git refuse to look at it.
git_() { git -c safe.directory='*' "$@"; }

has_head_commit() { git_ --git-dir="$1" rev-parse -q --verify 'HEAD^{commit}' >/dev/null 2>&1; }

# If the check fails on the superproject too, it cannot tell a broken clone
# from a good one: remove nothing.
if ! has_head_commit .git; then
   printf '::warning::Cannot check the submodule clones of %s; leaving them as they are\n' "$PWD"
   exit 0
fi

# A clone is broken when its git directory, or the one of a submodule nested in
# it, has no HEAD commit, or when its working directory refers to a git
# directory that does not exist. The git directory itself is checked first: a
# job interrupted before git wrote its config leaves it without one.
is_broken_clone() {
   local gitdir="$1" path="$2" config target
   if [[ -d "${gitdir}" ]]; then
      has_head_commit "${gitdir}" || return 0
      while IFS= read -r config; do
         has_head_commit "$(dirname "${config}")" || return 0
      done < <(find "${gitdir}" \( -name objects -o -name refs -o -name logs -o -name hooks -o -name info -o -name worktrees \) -prune \
                  -o -name config -type f -print)
      return 1
   fi
   [[ -f "${path}/.git" ]] || return 1
   target=$(sed -n 's/^gitdir: //p' "${path}/.git")
   [[ "${target}" == /* ]] || target="${path}/${target}"
   [[ ! -d "${target}" ]]
}

found=0
while read -r key path; do
   name=${key#submodule.}
   name=${name%.path}
   case "/${name}/${path}/" in
   *//* | */../* | */./*)
      printf 'Skipping submodule %s with unsafe path %s\n' "${name}" "${path}"
      continue
      ;;
   esac
   if is_broken_clone ".git/modules/${name}" "${path}"; then
      printf '::warning::Removing the broken clone of submodule %s (%s)\n' "${name}" "${path}"
      rm -rf -- ".git/modules/${name}" "${path}"
      found=1
   fi
done < <(git_ config -f .gitmodules --get-regexp '^submodule\..*\.path$')

if [[ "${found}" == 0 ]]; then
   printf 'No broken submodule clone in %s\n' "$PWD"
fi
