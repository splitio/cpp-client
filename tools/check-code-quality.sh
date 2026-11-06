#!/usr/bin/env bash
# Checks the structural rules in CONTRIBUTING.md.
#
#   tools/check-code-quality.sh            fail on any NEW violation
#   tools/check-code-quality.sh --update   rewrite the baseline of known violations
#
# Rules
#   1. Layering: src/core includes nothing from src/runtime, src/sdk or src/openfeature, and uses no
#      threads, files or network; src/runtime includes nothing from src/sdk or src/openfeature.
#   2. Function size and complexity (needs `lizard`: pip install lizard): at most 60 lines of code and
#      cyclomatic complexity 15. Functions that already exceed this are listed in
#      tools/code-quality-baseline.txt; the list may only shrink.
set -euo pipefail

cd "$(dirname "$0")/.."

BASELINE=tools/code-quality-baseline.txt
MAX_NLOC=60
MAX_CCN=15
status=0

# --- 1. Layering -------------------------------------------------------------------------------
check_absent() {
    local description=$1 pattern=$2
    shift 2
    if matches=$(grep -rnE "$pattern" "$@" 2>/dev/null); then
        echo "layering violation: $description"
        echo "$matches" | sed 's/^/    /'
        status=1
    fi
}

check_absent "src/core must not depend on runtime, sdk or openfeature" \
    '#include "(runtime|sdk|openfeature)/' src/core
check_absent "src/core must stay free of threads, files and network" \
    '#include <(thread|mutex|condition_variable|atomic|fstream|filesystem)>|curl' src/core
check_absent "src/runtime must not depend on sdk or openfeature" \
    '#include "(sdk|openfeature)/' src/runtime

# --- 2. Function size and complexity -----------------------------------------------------------
LIZARD="${LIZARD:-lizard}"
if ! command -v "$LIZARD" >/dev/null 2>&1; then
    echo "lizard not found (pip install lizard, or set LIZARD)." >&2
    # A check that silently does not run is worse than none: fail in CI.
    if [ -n "${CI:-}" ]; then exit 2; fi
    echo "skipping the function size check." >&2
    exit "$status"
fi

# One line per offending function, without line numbers so that the baseline survives edits.
current=$("$LIZARD" src include -l cpp -x '*/unicode_tables.cpp' -w -L "$MAX_NLOC" -C "$MAX_CCN" 2>/dev/null |
    sed -E 's/^([^:]+):[0-9]+: warning: ([^ ]+) has .*/\1 \2/' | sort -u || true)

if [ "${1:-}" = "--update" ]; then
    printf '%s\n' "$current" | sed '/^$/d' >"$BASELINE"
    echo "baseline rewritten: $(wc -l <"$BASELINE" | tr -d ' ') functions above the limits"
    exit 0
fi

new=$(comm -13 <(sed '/^$/d' "$BASELINE" | sort -u) <(printf '%s\n' "$current" | sed '/^$/d') || true)
if [ -n "$new" ]; then
    echo "functions above ${MAX_NLOC} lines of code or complexity ${MAX_CCN} that are not in the baseline:"
    echo "$new" | sed 's/^/    /'
    echo "Split them. Do not add to the baseline."
    status=1
fi

fixed=$(comm -23 <(sed '/^$/d' "$BASELINE" | sort -u) <(printf '%s\n' "$current" | sed '/^$/d') || true)
if [ -n "$fixed" ]; then
    echo "baseline entries that are now within the limits (run tools/check-code-quality.sh --update):"
    echo "$fixed" | sed 's/^/    /'
fi

[ "$status" -eq 0 ] && echo "code quality checks passed"
exit "$status"
