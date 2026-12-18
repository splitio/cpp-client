#!/usr/bin/env bash
# Compares the binary interface of each shared library with its last release, and fails when a change that keeps the
# soname breaks the ABI (versions/README.md: a patch release must preserve it).
#
#   tools/check-abi.sh                 compare with each library's newest release tag (split-<library>-v*)
#   tools/check-abi.sh <git-ref>       compare every library with that ref instead
#   tools/check-abi.sh --allow-missing skip a library that has no release tag yet, instead of failing
#
# A library with no release tag reachable from HEAD fails the check, so a clone without tags (a shallow CI checkout,
# for example) cannot pass without comparing anything. Run `git fetch --tags --unshallow` first, or pass
# --allow-missing before a library's first release.
#
# Needs Linux (ELF), libabigail's abidiff (apt install abigail-tools), CMake, Ninja and a C++ compiler. Both trees are
# built shared, with debug information, and only the types declared in include/ are compared, so internal classes
# can change freely. Added symbols are allowed; a removed or changed symbol, or a changed public type (the size or
# layout of Config, for example), fails the check unless the library's soname changed too, which happens on a minor
# bump before 1.0.0 and on a major bump afterwards. The full abidiff report is printed either way.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
base_override=""
allow_missing=0
for arg in "$@"; do
    case "$arg" in
        --allow-missing) allow_missing=1 ;;
        -*) echo "ERROR: unknown option $arg" >&2; exit 2 ;;
        *) base_override="$arg" ;;
    esac
done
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

libraries="commons:split-commons client_side:split-client-side server_side:split-server-side"

# Fail before the long build when a library has nothing to compare with.
if ((!allow_missing)); then
    for entry in $libraries; do
        if [[ -z "$(base_ref "${entry#*:}")" ]]; then
            echo "ERROR: split_${entry%%:*}: no release tag ${entry#*:}-v* reachable from HEAD to compare with; run" \
                "'git fetch --tags --unshallow', pass a ref, or pass --allow-missing before the first release" >&2
            exit 1
        fi
    done
fi

echo "== building the working tree"
build "$root" "$work/head"

status=0
built_ref=""
for entry in $libraries; do
    library="${entry%%:*}"
    ref="$(base_ref "${entry#*:}")"
    target="split_$library"
    if [[ -z "$ref" ]]; then
        # Only reachable with --allow-missing: the check above has already failed otherwise.
        echo "== $target: no release tag ${entry#*:}-v* to compare with, skipped (--allow-missing)"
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
