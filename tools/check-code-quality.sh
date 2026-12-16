#!/usr/bin/env bash
# Checks the structural rules in CONTRIBUTING.md.
#
#   tools/check-code-quality.sh            fail on any NEW violation
#   tools/check-code-quality.sh --update   rewrite the baseline of known violations
#
# Rules
#   1. Layering: src/core includes nothing from src/runtime or src/sdk, and uses no threads,
#      files or network; src/runtime includes nothing from src/sdk.
#      The shared layers include nothing from src/server_side or src/client_side, and those two include
#      nothing from each other (they are separate libraries; see ARCHITECTURE.md).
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

check_absent "src/core must not depend on runtime or sdk" \
    '#include "(runtime|sdk)/' src/core
check_absent "src/core must stay free of threads, files and network" \
    '#include <(thread|mutex|condition_variable|atomic|fstream|filesystem)>|curl' src/core
check_absent "src/runtime must not depend on sdk" \
    '#include "sdk/' src/runtime
# The shared layers (core, runtime, sdk) are built into the commons library that both products link; they
# reach flavor-specific code only through interfaces (runtime/flavor.hpp, sdk/edition.hpp), never by include.
check_absent "src/core, src/runtime and src/sdk must not include src/server_side or src/client_side" \
    '#include "(server_side|client_side)/' src/core src/runtime src/sdk
check_absent "src/server_side must not include src/client_side" '#include "client_side/' src/server_side
check_absent "src/client_side must not include src/server_side" '#include "server_side/' src/client_side

# Regenerating with the pinned Unicode data must reproduce the checked-in tables exactly. Hosts with another
# Unicode version skip this check rather than generating different tables; the generator refuses to write in that case.
set +e
unicode_output=$(python3 tools/gen_unicode_tables.py --check 2>&1)
unicode_status=$?
set -e
if [ "$unicode_status" -eq 77 ]; then
    printf '%s\n' "$unicode_output"
elif [ "$unicode_status" -ne 0 ]; then
    printf '%s\n' "$unicode_output" >&2
    status=1
else
    printf '%s\n' "$unicode_output"
fi

# --- 2. Function size and complexity -----------------------------------------------------------
LIZARD_REQUESTED="${LIZARD:-}"
LIZARD="${LIZARD:-lizard}"
if ! command -v "$LIZARD" >/dev/null 2>&1; then
    echo "lizard not found: '$LIZARD' (pip install lizard, or set LIZARD)." >&2
    # A check that silently does not run is worse than none: fail in CI, and when LIZARD was set on
    # purpose to a path that does not work.
    if [ -n "${CI:-}" ] || [ -n "$LIZARD_REQUESTED" ]; then exit 2; fi
    echo "skipping the function size check." >&2
    exit "$status"
fi

# `-i` keeps lizard's exit status at 0 however many warnings it prints, so a non-zero status means lizard
# itself failed (bad arguments, crash, unreadable sources) and must not be read as "no violations".
lizard_err=$(mktemp)
trap 'rm -f "$lizard_err"' EXIT
if ! lizard_out=$("$LIZARD" src include -l cpp -x '*/unicode_tables.cpp' -w -i 1000000 -L "$MAX_NLOC" -C "$MAX_CCN" \
    2>"$lizard_err"); then
    echo "code quality check failed: '$LIZARD' exited with an error, so the function size check did not run." >&2
    sed 's/^/    /' "$lizard_err" >&2
    exit 2
fi

# One line per offending function, without line numbers so that the baseline survives edits.
current=$(printf '%s\n' "$lizard_out" |
    sed -E -n 's/^([^:]+):[0-9]+: warning: ([^ ]+) has .*/\1 \2/p' | sort -u)

# A baseline that lists functions while lizard reported none means lizard did not analyse the sources.
if [ "${1:-}" != "--update" ] && [ -z "$current" ] && [ -n "$(sed '/^$/d' "$BASELINE")" ]; then
    echo "code quality check failed: '$LIZARD' reported no functions above the limits, but $BASELINE lists some." >&2
    echo "    lizard probably did not analyse src/ and include/; refusing to pass." >&2
    exit 2
fi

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
