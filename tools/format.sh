#!/usr/bin/env bash
# Formats the C++ sources with clang-format, using the repository's .clang-format.
#
#   tools/format.sh           rewrite files in place
#   tools/format.sh --check   change nothing; exit 1 and list the files that need formatting
#
# Generated files (src/core/unicode_tables.cpp) are skipped.
set -euo pipefail

cd "$(dirname "$0")/.."

CLANG_FORMAT="${CLANG_FORMAT:-clang-format}"
if ! command -v "$CLANG_FORMAT" >/dev/null 2>&1; then
    echo "clang-format not found. Install it (for example 'pip install clang-format') or set CLANG_FORMAT." >&2
    exit 2
fi

mode=write
if [ "${1:-}" = "--check" ]; then
    mode=check
fi

failed=0
while IFS= read -r file; do
    case "$file" in
        src/core/unicode_tables.cpp) continue ;;
    esac
    if [ "$mode" = check ]; then
        if ! "$CLANG_FORMAT" "$file" | diff -q "$file" - >/dev/null; then
            echo "needs formatting: $file"
            failed=1
        fi
    else
        "$CLANG_FORMAT" -i "$file"
    fi
done < <(git ls-files 'include/*' 'src/*' 'tests/*' 'examples/*' | grep -E '\.(cpp|hpp|h)$')

exit "$failed"
