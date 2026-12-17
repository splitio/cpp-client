#!/usr/bin/env python3
"""Reads a soak run (samples.csv, live.log) and decides whether it passed.

    analyze.py OUT_DIR DURATION_SECONDS LIVE_CHECK_EXIT_STATUS

Writes OUT_DIR/summary.json, summary.md and junit.xml and prints the summary. Exit status 1 when a limit fails.
The limits come from the environment, see tools/soak/run.sh. Uses only the standard library.
"""
import csv
import json
import os
import re
import sys
from xml.sax.saxutils import quoteattr


def slope_per_hour(points):
    """Least-squares slope of (seconds, value) points, in value units per hour."""
    n = len(points)
    if n < 3:
        return None
    mean_x = sum(x for x, _ in points) / n
    mean_y = sum(y for _, y in points) / n
    denominator = sum((x - mean_x) ** 2 for x, _ in points)
    if denominator == 0:
        return None
    return sum((x - mean_x) * (y - mean_y) for x, y in points) / denominator * 3600.0


def last_progress(log):
    """The last 't=...s evaluations=... controls=... ' line of live_check, as numbers."""
    found = None
    for line in log.splitlines():
        if re.search(r"\bt=\d+s evaluations=", line):
            found = line
    if found is None:
        return {}
    values = {k: int(v) for k, v in re.findall(r"\b(evaluations|controls|slow|churns|not_ready|tracked)=(\d+)", found)}
    mode = re.search(r"mode=(\S+)", found)
    if mode:
        values["mode"] = mode.group(1)
    return values


def main():
    out, duration, status = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    truncated = len(sys.argv) > 4 and sys.argv[4] == "1"
    limit_slope = float(os.environ.get("RSS_SLOPE_MB_PER_HOUR", "0"))
    limit_threads = int(os.environ.get("THREADS_GROWTH", "8"))
    limit_fds = int(os.environ.get("FDS_GROWTH", "8"))
    default_warmup = min(max(600, duration // 10), duration // 2)
    warmup = int(os.environ.get("WARMUP_SECONDS", str(default_warmup)))

    with open(os.path.join(out, "samples.csv"), newline="") as handle:
        rows = [{k: int(v) for k, v in row.items()} for row in csv.DictReader(handle) if row.get("rss_kb")]
    with open(os.path.join(out, "live.log"), errors="replace") as handle:
        log = handle.read()

    after = [r for r in rows if r["elapsed_s"] >= warmup]
    summary = {
        "duration_s": duration,
        "samples": len(rows),
        "warmup_s": warmup,
        "samples_after_warmup": len(after),
        "live_check_exit": status,
        "progress": last_progress(log),
    }
    checks = []

    summary["truncated"] = truncated
    final_line = next((l for l in reversed(log.splitlines()) if " soakkeys: " in l), "")
    if truncated:
        # Stopped on purpose at the wall limit: live_check never printed its verdict, so judge the last progress line.
        progress = summary["progress"]
        clean = bool(progress) and all(progress.get(k, 1) == 0 for k in ("controls", "slow", "not_ready"))
        checks.append(("live_check_clean_until_stopped", clean, f"stopped at the wall limit; last progress {json.dumps(progress)}"))
    else:
        checks.append(("live_check_reports_pass", status == 0 and " PASS soakkeys" in final_line, final_line or "no final line"))

    if len(after) >= 3:
        slope = slope_per_hour([(r["elapsed_s"], r["rss_kb"] / 1024.0) for r in after])
        summary["rss_mb_first"] = round(after[0]["rss_kb"] / 1024.0, 1)
        summary["rss_mb_last"] = round(after[-1]["rss_kb"] / 1024.0, 1)
        summary["rss_mb_max"] = round(max(r["rss_kb"] for r in after) / 1024.0, 1)
        summary["rss_slope_mb_per_hour"] = None if slope is None else round(slope, 2)
        within = limit_slope <= 0 or slope is None or slope <= limit_slope
        note = "report only" if limit_slope <= 0 else f"limit {limit_slope} MB/h"
        checks.append(("rss_slope", within, f"{summary['rss_slope_mb_per_hour']} MB/h ({note})"))
        for name, key, limit in (("threads_stable", "threads", limit_threads), ("fds_stable", "fds", limit_fds)):
            growth = after[-1][key] - min(r[key] for r in after)
            summary[f"{key}_growth"] = growth
            checks.append((name, growth <= limit, f"grew by {growth}, limit {limit}"))
    else:
        checks.append(("enough_samples", False, f"{len(after)} samples after the {warmup}s warm-up, need 3"))

    ok = all(passed for _, passed, _ in checks)
    summary["passed"] = ok
    summary["checks"] = [{"name": n, "passed": p, "detail": d} for n, p, d in checks]
    with open(os.path.join(out, "summary.json"), "w") as handle:
        json.dump(summary, handle, indent=2)

    lines = [f"# Soak {'PASS' if ok else 'FAIL'}", "", f"Duration {duration}s, {len(rows)} samples, warm-up {warmup}s.", ""]
    lines += [f"- {'ok  ' if p else 'FAIL'} {n}: {d}" for n, p, d in checks]
    lines += ["", f"Last progress: `{json.dumps(summary['progress'])}`"]
    for key in ("rss_mb_first", "rss_mb_last", "rss_mb_max", "rss_slope_mb_per_hour"):
        if key in summary:
            lines.append(f"- {key}: {summary[key]}")
    text = "\n".join(lines) + "\n"
    with open(os.path.join(out, "summary.md"), "w") as handle:
        handle.write(text)

    cases = []
    for name, passed, detail in checks:
        body = "" if passed else f"<failure message={quoteattr(detail)}/>"
        cases.append(f'  <testcase classname="soak" name={quoteattr(name)}>{body}</testcase>')
    failures = sum(1 for _, p, _ in checks if not p)
    with open(os.path.join(out, "junit.xml"), "w") as handle:
        handle.write(f'<testsuite name="soak" tests="{len(checks)}" failures="{failures}">\n' + "\n".join(cases) + "\n</testsuite>\n")

    print(text)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
