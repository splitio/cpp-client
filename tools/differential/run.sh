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
#   OUT            where cases go                    (default ~/.cache/split-diff/run)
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
    --out "$OUT" --seeds "$SEEDS" --first-seed "$FIRST"
"$BUILD/split_conformance" "$OUT" --only random
