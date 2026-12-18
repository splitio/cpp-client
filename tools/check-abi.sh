#!/usr/bin/env bash
# Compares the binary interface of each shared library with its last release, and fails when a change that keeps the
# soname breaks the ABI (versions/README.md: a patch release must preserve it).
#
#   tools/check-abi.sh                 compare with each library's newest release tag (split-<library>-v*)
#   tools/check-abi.sh <git-ref>       compare every library with that ref instead
#
# Needs Linux (ELF), libabigail's abidiff (apt install abigail-tools), CMake, Ninja and a C++ compiler. Both trees are
# built shared, with debug information, and only the types declared in include/ are compared, so internal classes
# can change freely. Added symbols are allowed; a removed or changed symbol, or a changed public type (the size or
# layout of Config, for example), fails the check unless the library's soname changed too, which happens on a minor
# bump before 1.0.0 and on a major bump afterwards. The full abidiff report is printed either way.
#
# One exception is recorded: 0.1.1 made Config opaque and kept the 0.1 soname (changelogs/commons.md), so a change
# from a v0.1.0 tag to a 0.1.1 working tree is reported but allowed. Add no others; bump the soname instead.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
base_override="${1:-}"
work="$(mktemp -d /tmp/split-abi.XXXXXX)"
trap 'git -C "$root" worktree remove --force "$work/base-src" >/dev/null 2>&1 || true; rm -rf "$work"' EXIT

command -v abidiff >/dev/null || { echo "ERROR: abidiff not found (apt install abigail-tools)" >&2; exit 2; }
command -v readelf >/dev/null || { echo "ERROR: readelf not found (binutils)" >&2; exit 2; }

build() {  # build <source dir> <build dir>
    cmake -S "$1" -B "$2" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_SHARED_LIBS=ON \
        -DSPLIT_BUILD_TESTS=OFF -DSPLIT_OPENFEATURE=OFF -DSPLIT_WARNINGS_AS_ERRORS=OFF >"$2.configure.log" 2>&1 ||
        { tail -n 60 "$2.configure.log" >&2; return 1; }
    cmake --build "$2" --target split_commons split_client_side split_server_side --parallel >"$2.build.log" 2>&1 ||
        { tail -n 60 "$2.build.log" >&2; return 1; }
}

library_file() {  # library_file <build dir> <target>: the real file, not a symlink
    find "$1" -name "lib$2.so.*" -type f | sort | tail -n 1
}

soname() { readelf -d "$1" | sed -n 's/.*Library soname: \[\(.*\)\].*/\1/p'; }

base_ref() {  # base_ref <tag prefix>
    if [[ -n "$base_override" ]]; then
        echo "$base_override"
    else
        git -C "$root" describe --tags --abbrev=0 --match "$1-v*" HEAD 2>/dev/null || true
    fi
}

echo "== building the working tree"
build "$root" "$work/head"

status=0
built_ref=""
for entry in commons:split-commons client_side:split-client-side server_side:split-server-side; do
    library="${entry%%:*}"
    ref="$(base_ref "${entry#*:}")"
    target="split_$library"
    if [[ -z "$ref" ]]; then
        echo "== $target: no release tag ${entry#*:}-v* to compare with, skipped"
        continue
    fi
    if [[ "$ref" != "$built_ref" ]]; then
        echo "== building $ref"
        git -C "$root" worktree remove --force "$work/base-src" >/dev/null 2>&1 || true
        rm -rf "$work/base" "$work/base.configure.log" "$work/base.build.log"
        git -C "$root" worktree add --detach "$work/base-src" "$ref" >/dev/null
        build "$work/base-src" "$work/base"
        built_ref="$ref"
    fi
    old="$(library_file "$work/base" "$target")"
    new="$(library_file "$work/head" "$target")"
    if [[ -z "$old" || -z "$new" ]]; then
        echo "ERROR: $target: shared library not found (base: '${old}', head: '${new}')" >&2
        status=1
        continue
    fi
    old_soname="$(soname "$old")"
    new_soname="$(soname "$new")"
    echo "== $target: $ref ($old_soname) -> working tree ($new_soname)"
    set +e
    abidiff --no-added-syms --drop-private-types \
        --headers-dir1 "$work/base-src/include" --headers-dir2 "$root/include" "$old" "$new"
    result=$?
    set -e
    # abidiff's exit status is a bit mask: 1 error, 2 usage, 4 ABI change, 8 incompatible ABI change.
    if ((result & 3)); then
        echo "ERROR: $target: abidiff failed (status $result)" >&2
        status=1
    elif ((result & 12)) && [[ "$ref" == *-v0.1.0 && "$(tr -d '[:space:]' <"$root/versions/$library")" == 0.1.1 ]]; then
        echo "== $target: ABI changed with the soname kept ($new_soname): the recorded 0.1.0 -> 0.1.1 exception"
    elif ((result & 12)) && [[ "$old_soname" == "$new_soname" ]]; then
        echo "ERROR: $target: the ABI changed but the soname stayed $new_soname; bump the minor version before" \
            "1.0.0 (the major from 1.0.0 on), or undo the change (versions/README.md)" >&2
        status=1
    elif ((result & 12)); then
        echo "== $target: ABI changed with a new soname ($old_soname -> $new_soname): allowed"
    else
        echo "== $target: ABI compatible"
    fi
done
exit "$status"
