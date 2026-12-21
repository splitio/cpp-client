#!/usr/bin/env bash
# Build one product archive, then install it on top of the minimum, a compatible, and an incompatible
# commons archive. Compatible combinations build and run a real consumer; the incompatible one must not configure.
set -euo pipefail

product="${1:-}"
case "$product" in
    client_side | server_side) ;;
    *) echo "usage: $0 client_side|server_side" >&2; exit 2 ;;
esac

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
work="$(mktemp -d /tmp/split-version-compatibility.XXXXXX)"
original_commons="$(tr -d '[:space:]' <"$root/versions/commons")"
restore() {
    status=$?
    trap - EXIT
    printf '%s\n' "$original_commons" >"$root/versions/commons"
    if [[ "$status" -ne 0 ]]; then
        for log in "$work"/*.log; do
            [[ -f "$log" ]] || continue
            printf '\n--- %s ---\n' "$log" >&2
            tail -n 80 "$log" >&2 || true
        done
        printf 'ERROR: %s compatibility failed; logs preserved at %s\n' "$product" "$work" >&2
    else
        rm -rf "$work"
    fi
    exit "$status"
}
trap restore EXIT

IFS=. read -r major minor patch <<<"${original_commons%%-*}"
if [[ "$original_commons" == *-* ]]; then
    # A prerelease already has a lower precedence than the numeric release; append an identifier for the compatible build.
    compatible="${original_commons}.1"
    incompatible="$major.$((minor + 1)).0"
elif [[ "$major" == 0 ]]; then
    compatible="$major.$minor.$((patch + 1))"
    incompatible="$major.$((minor + 1)).0"
else
    compatible="$major.$((minor + 1)).0"
    incompatible="$((major + 1)).0.0"
fi
if [[ "$product" == client_side ]]; then
    sample="$root/examples/client-side-package-consumer"
else
    sample="$root/examples/offline"
fi

# The product records the original commons as its minimum compatible dependency.
cmake -S "$root" -B "$work/build-product" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSPLIT_BUILD_TESTS=OFF -DSPLIT_OPENFEATURE=OFF
cmake --build "$work/build-product" --target split_commons "split_$product" --parallel
product_archive="$("$root/tools/package-release.sh" "$product" "$work/build-product" "$work/product-archive")"

for version in "$original_commons" "$compatible" "$incompatible"; do
    printf '== %s with commons %s ==\n' "$product" "$version"
    printf '%s\n' "$version" >"$root/versions/commons"
    safe_version="${version//./_}"
    build_dir="$work/build-commons-$safe_version"
    cmake -S "$root" -B "$build_dir" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DSPLIT_BUILD_TESTS=OFF -DSPLIT_OPENFEATURE=OFF \
        -DSPLIT_CLIENT_SIDE=OFF -DSPLIT_SERVER_SIDE=OFF
    cmake --build "$build_dir" --target split_commons --parallel
    commons_archive="$("$root/tools/package-release.sh" commons "$build_dir" "$work/commons-$safe_version")"

    prefix="$work/prefix-$safe_version"
    mkdir -p "$prefix"
    tar -C "$prefix" -xzf "$commons_archive"
    tar -C "$prefix" -xzf "$product_archive"
    consumer_dir="$work/consumer-$safe_version"
    log="$work/consumer-$safe_version.log"
    if [[ "$version" == "$incompatible" ]]; then
        if cmake -S "$sample" -B "$consumer_dir" "-DCMAKE_PREFIX_PATH=$prefix" >"$log" 2>&1; then
            echo "ERROR: $product accepted incompatible commons $version" >&2
            exit 1
        fi
        if ! grep -q 'split-commons' "$log" || ! grep -q "$original_commons" "$log" || ! grep -q "$version" "$log"; then
            echo "ERROR: $product did not report the requested and installed commons versions" >&2
            exit 1
        fi
    else
        cmake -S "$sample" -B "$consumer_dir" "-DCMAKE_PREFIX_PATH=$prefix" >"$log" 2>&1
        cmake --build "$consumer_dir" --parallel >>"$log" 2>&1
        ctest --test-dir "$consumer_dir" --output-on-failure >>"$log" 2>&1
    fi
done
printf 'PASS: %s compatibility with commons %s, %s, and rejected %s\n' \
    "$product" "$original_commons" "$compatible" "$incompatible"
