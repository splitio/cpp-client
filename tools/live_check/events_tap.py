#!/usr/bin/env python3
"""A tap between the SDK and the events service: forwards every request to the real service (or answers 200 with
--no-forward) and prints what it carried, so a live run can show what really reaches Harness.

    events_tap.py PORT [--no-forward] [--upstream https://events.split-stage.io/api]

Point the SDK at it with SPLIT_LIVE_EVENTS_URL=http://127.0.0.1:PORT. Only the structure is printed: the path, the
HTTP status of the real service, and for impressions the flags with their impression counts and keys, for counts the
per-flag totals, for events the event types. The Authorization header is forwarded and never printed.
"""
import json
import sys
import time
import urllib.error
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

UPSTREAM = "https://events.split-stage.io/api"
FORWARD = True
START = time.time()


def summarize(path, body):
    try:
        data = json.loads(body) if body else None
    except ValueError:
        return "(not json, %d bytes)" % len(body)
    if path.endswith("/testImpressions/bulk"):
        total = sum(len(f["i"]) for f in data)
        parts = []
        for f in data:
            labels = sorted({str(i.get("r")) for i in f["i"]})
            props = sum(1 for i in f["i"] if i.get("properties"))
            pts = sum(1 for i in f["i"] if i.get("pt"))
            parts.append("%s x%d labels=%s pt=%d props=%d keys=%s" % (
                f["f"], len(f["i"]), labels, pts, props, sorted({i["k"] for i in f["i"]})[:4]))
        return "impressions=%d [%s]" % (total, "; ".join(parts))
    if path.endswith("/testImpressions/count"):
        return "counts " + ", ".join("%s rc=%s" % (c["f"], c["rc"]) for c in data["pf"])
    if path.endswith("/events/bulk"):
        types = {}
        for e in data:
            types[e["eventTypeId"]] = types.get(e["eventTypeId"], 0) + 1
        return "events=%d %s" % (len(data), types)
    if path.endswith("/metrics/usage"):
        keep = {k: v for k, v in data.items() if k in ("iQ", "iDe", "iDr", "eQ", "eD", "spC", "seC", "skC", "sL", "tR")}
        return "usage " + json.dumps(keep)
    if "/keys/" in path:
        return "unique keys: " + json.dumps(data)[:300]
    return "%s %s" % (type(data).__name__, json.dumps(data)[:200])


class Tap(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length") or 0)
        body = self.rfile.read(length)
        if self.headers.get("Content-Encoding") == "gzip":
            import gzip
            body = gzip.decompress(body)
        path = self.path
        status = 200
        if FORWARD:
            request = urllib.request.Request(UPSTREAM + path, data=body, method="POST")
            for name in ("Authorization", "Content-Type", "SplitSDKVersion", "SplitSDKMachineIP",
                         "SplitSDKMachineName", "SplitSDKImpressionsMode"):
                if self.headers.get(name):
                    request.add_header(name, self.headers[name])
            try:
                with urllib.request.urlopen(request, timeout=20) as response:
                    status = response.status
            except urllib.error.HTTPError as error:
                status = error.code
            except Exception as error:  # noqa: BLE001
                status = 599
                print("upstream error %s" % error, flush=True)
        mode = self.headers.get("SplitSDKImpressionsMode", "-")
        print("[wall %d ms] POST %s -> %s mode=%s %s" % (int(time.time() * 1000), path, status if FORWARD else "local-200",
                                                       mode, summarize(path, body)), flush=True)
        self.send_response(status if FORWARD else 200)
        self.send_header("Content-Length", "0")
        self.end_headers()

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    port = int(sys.argv[1])
    if "--no-forward" in sys.argv:
        FORWARD = False
    if "--upstream" in sys.argv:
        UPSTREAM = sys.argv[sys.argv.index("--upstream") + 1]
    print("tap on %d, forwarding=%s upstream=%s" % (port, FORWARD, UPSTREAM), flush=True)
    ThreadingHTTPServer(("127.0.0.1", port), Tap).serve_forever()
