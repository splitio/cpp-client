#!/usr/bin/env bash
# Outage behaviour against the real staging service: the SDK runs through a local proxy that cuts and restores the
# path on a timetable, and `live_check outage` checks what a device would see. The service itself is not touched.
#
#   tools/live_check/outage.sh KEY_FILE MATCHING_KEY [SCENARIO]
#
#   warm  (default)  ready, then 30 s silent link, 30 s refused, then back for 60 s   (total 150 s)
#   cold             link dead at start for 45 s, then back for 75 s: a failed first sync       (total 120 s)
#
# Needs the same setup as run.sh (builds live_check). Prints the proxy's timetable and the SDK's view side by side.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
key_file=${1:?path to a file holding the client-side SDK key}
matching=${2:?matching key (device identity)}
scenario=${3:-warm}
port=${OUTAGE_PROXY_PORT:-18777}
case "$scenario" in
    warm) schedule="pass:25,blackhole:30,refuse:30,pass:65"; seconds=150 ;;
    cold) schedule="blackhole:25,refuse:20,pass:75"; seconds=120 ;;
    *) echo "scenario must be warm or cold" >&2; exit 2 ;;
esac
python3 "$here/outage_proxy.py" "$port" "$schedule" &
proxy=$!
trap 'kill $proxy 2>/dev/null || true' EXIT
sleep 1
SPLIT_LIVE_PROXY="http://127.0.0.1:$port" "$here/run.sh" "$key_file" "$matching" outage "$seconds"
