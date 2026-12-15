#!/usr/bin/env bash
# Long soak of the client-side SDK against the real service, with a resource sampler next to it.
#
#   tools/soak/run.sh KEY_FILE DURATION_SECONDS [LIVE_KEYS] [churn|nochurn] [OUT_DIR]
#
# Runs `live_check soakkeys` (LIVE_KEYS keys on one factory, evaluations, tracks and optional key churn) and
# samples the process once a minute (SAMPLE_SECONDS) from /proc: resident memory, threads, open files.
# Writes OUT_DIR/{live.log,samples.csv} and then OUT_DIR/{summary.json,summary.md,junit.xml} through
# tools/soak/analyze.py. Linux only (needs /proc). Exits non-zero when the soak or a limit fails.
#
# Limits are environment variables, read by analyze.py:
#   WARMUP_SECONDS          samples before this are ignored for trends (default: 10% of the run, at least 600,
#                           capped at half the run)
#   RSS_SLOPE_MB_PER_HOUR   fail above this memory growth; 0 reports it without failing (default 0)
#   THREADS_GROWTH          fail when threads grow by more than this after warm-up (default 8)
#   FDS_GROWTH              fail when open files grow by more than this after warm-up (default 8)
#   WALL_LIMIT_SECONDS      stop the soak this many seconds after this script started (build included) and still
#                           analyze what was sampled; 0 means no limit. Set it below the CI stage timeout, which
#                           discards everything when it kills a run.
set -euo pipefail
script_start=$(date +%s)
wall_limit=${WALL_LIMIT_SECONDS:-0}
truncated=0
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
key_file=${1:?path to a file holding the client-side SDK key}
duration=${2:?duration in seconds}
live_keys=${3:-50}
churn=${4:-churn}
out=${5:-$repo/soak-out}
sample=${SAMPLE_SECONDS:-60}
mkdir -p "$out"
: >"$out/live.log"
echo "elapsed_s,epoch,rss_kb,threads,fds" >"$out/samples.csv"

"$here/../live_check/run.sh" "$key_file" "soak-device" soakkeys "$duration" "$live_keys" "$churn" >"$out/live.log" 2>&1 &
pid=$!
start=0
echo "soak: pid $pid, ${duration}s, $live_keys keys, $churn, samples every ${sample}s -> $out"

# run.sh builds first and then execs the soak, so the pid is the soak only once /proc/PID/exe says so.
while kill -0 "$pid" 2>/dev/null; do
    case $(readlink "/proc/$pid/exe" 2>/dev/null || true) in *live_check) break ;; esac
    now=$(date +%s)
    if [ "$wall_limit" -gt 0 ] && [ $((now - script_start)) -ge "$wall_limit" ]; then
        echo "soak: wall limit of ${wall_limit}s reached during build, stopping live_check and analyzing what was sampled"
        truncated=1
        kill -TERM "$pid" 2>/dev/null || true
        break
    fi
    sleep 2
done
start=$(date +%s)
while kill -0 "$pid" 2>/dev/null; do
    now=$(date +%s)
    rss=$(awk '/^VmRSS:/ {print $2}' "/proc/$pid/status" 2>/dev/null || true)
    threads=$(awk '/^Threads:/ {print $2}' "/proc/$pid/status" 2>/dev/null || true)
    fds=$(find "/proc/$pid/fd" -mindepth 1 -maxdepth 1 2>/dev/null | wc -l | tr -d ' ')
    if [ -n "$rss" ]; then echo "$((now - start)),$now,$rss,$threads,$fds" >>"$out/samples.csv"; fi
    if [ "$wall_limit" -gt 0 ] && [ "$truncated" -eq 0 ] && [ $((now - script_start)) -ge "$wall_limit" ]; then
        echo "soak: wall limit of ${wall_limit}s reached, stopping live_check and analyzing what was sampled"
        truncated=1
        kill -TERM "$pid" 2>/dev/null || true
    fi
    sleep "$sample"
done
status=0
wait "$pid" || status=$?
echo "soak: live_check exited with $status"
tail -n 5 "$out/live.log" | sed 's/^/  /'
# A run stopped on purpose is judged on its last progress line, since live_check prints PASS or FAIL only at the end.
if [ "$truncated" -eq 1 ]; then status=0; fi

analyze=0
python3 "$here/analyze.py" "$out" "$duration" "$status" "$truncated" || analyze=$?
[ "$status" -eq 0 ] && [ "$analyze" -eq 0 ]
