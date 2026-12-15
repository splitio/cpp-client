#!/usr/bin/env bash
# Differential test against the Python SDK: generate random flags and inputs, record what the Python
# SDK evaluates for each, and run the C++ evaluator over the same cases.
#
#   tools/differential/run.sh [seeds] [first-seed]
#
# Environment:
#   PYTHON_CLIENT  checkout of the Python SDK        (default ../../later-add/python-client)
#   CONFORMANCE    shared conformance suite          (default ../../later-add/rust-client/conformance)
#   VENV           venv with the Python SDK's deps   (default ~/.cache/split-diff-venv; created if missing)
#   BUILD          CMake build dir with split_conformance (default build-dev)
#   GEN_ARGS       extra gen_cases.py options, e.g. --dialect-differences --cases 20
#   OUT            where cases go                    (default ~/.cache/split-diff/run)
#
# Exit status is non-zero when any random case differs from Python or a robust case crashes the C++ SDK.
set -euo pipefail
cd "$(dirname "$0")/../.."

SEEDS="${1:-300}"
FIRST="${2:-1}"
PYTHON_CLIENT="${PYTHON_CLIENT:-$PWD/../../later-add/python-client}"
CONFORMANCE="${CONFORMANCE:-$PWD/../../later-add/rust-client/conformance}"
VENV="${VENV:-$HOME/.cache/split-diff-venv}"
BUILD="${BUILD:-build-dev}"
OUT="${OUT:-$HOME/.cache/split-diff/run}"

if [ ! -x "$VENV/bin/python" ]; then
    python3 -m venv "$VENV"
    "$VENV/bin/pip" install --quiet requests pyyaml docopt bloom-filter2 pytest
fi
cmake --build "$BUILD" --target split_conformance -j8 >/dev/null

"$VENV/bin/python" tools/differential/gen_cases.py --python-client "$PYTHON_CLIENT" --conformance "$CONFORMANCE" \
    --out "$OUT" --seeds "$SEEDS" --first-seed "$FIRST" ${GEN_ARGS:-}
status=0
"$BUILD/split_conformance" "$OUT" --only random || status=$?

# Cases the Python SDK itself fails on (robust_*) have no answer to compare with; the C++ SDK only has to
# survive them: a crash or hang, not a mismatch, fails the run.
robust=0
limit=$(command -v timeout || command -v gtimeout || true)
${limit:+$limit 600} "$BUILD/split_conformance" "$OUT" --only robust >/dev/null 2>&1 || robust=$?
if [ "$robust" -ge 124 ]; then
    echo "robust cases: the C++ SDK crashed or hung (exit $robust)"
    status=1
else
    echo "robust cases: the C++ SDK survived them"
fi
exit $status
