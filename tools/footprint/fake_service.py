#!/usr/bin/env python3
"""A stand-in for the Harness client-side service, for measuring the SDK's memory.

Serves N synthetic flags on the first /splitChanges request and nothing afterwards, one empty
membership list per key, and accepts every post. Usage: fake_service.py PORT N_FLAGS

The flags are shaped like real ones, not minimal: three conditions each (a whitelist of ten keys, a
segment rollout with two partitions, and a default rollout), a configuration string and a flag set.
"""
import json
import os
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse


def matcher(kind, field=None, data=None, attribute=None):
    m = {"keySelector": {"trafficType": "user"}, "matcherType": kind, "negate": False}
    if attribute:
        m["keySelector"]["attribute"] = attribute
    if field:
        m[field] = data
    return m


def condition(kind, m, partitions, label):
    return {
        "conditionType": kind,
        "matcherGroup": {"combiner": "AND", "matchers": [m]},
        "partitions": partitions,
        "label": label,
    }


def flag(i):
    return {
        "trafficTypeName": "user",
        "name": f"flag_{i}",
        "trafficAllocation": 100,
        "trafficAllocationSeed": i,
        "seed": i,
        "status": "ACTIVE",
        "killed": False,
        "defaultTreatment": "off",
        "changeNumber": 10,
        "algo": 2,
        "configurations": {"on": json.dumps({"color": "blue", "limit": i, "text": "x" * 60})},
        "sets": ["s1"],
        "conditions": [
            condition(
                "WHITELIST",
                matcher("WHITELIST", "whitelistMatcherData", {"whitelist": [f"user-{i}-{k}" for k in range(10)]}),
                [{"treatment": "on", "size": 100}],
                "whitelisted",
            ),
            condition(
                "ROLLOUT",
                matcher("IN_SEGMENT", "userDefinedSegmentMatcherData", {"segmentName": "s1"}),
                [{"treatment": "on", "size": 50}, {"treatment": "off", "size": 50}],
                "in segment s1",
            ),
            condition("ROLLOUT", matcher("ALL_KEYS"), [{"treatment": "off", "size": 100}], "default rule"),
        ],
    }


def main():
    port, n = int(sys.argv[1]), int(sys.argv[2])
    first = json.dumps(
        {"ff": {"d": [flag(i) for i in range(n)], "s": -1, "t": 10}, "rbs": {"d": [], "s": -1, "t": -1}}
    ).encode()
    memberships = json.dumps({"ms": {"k": [{"n": "s1"}]}, "ls": {"k": [], "cn": 1}}).encode()

    class Handler(BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.0"

        def _send(self, body=b""):
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            url = urlparse(self.path)
            if url.path.endswith("/splitChanges"):
                since = int(parse_qs(url.query).get("since", ["-1"])[0])
                if since == -1:
                    return self._send(first)
                empty = {"ff": {"d": [], "s": since, "t": since}, "rbs": {"d": [], "s": -1, "t": -1}}
                return self._send(json.dumps(empty).encode())
            if url.path.startswith("/api/memberships/"):
                return self._send(memberships)
            self._send(b"{}")

        def do_POST(self):
            self.rfile.read(int(self.headers.get("Content-Length", 0)))
            self._send()

        def log_message(self, *args):
            pass

    # Loopback by default; FAKE_SERVICE_HOST=0.0.0.0 serves another container, so the probe can run under a
    # memory limit without the server's own memory counting against it.
    ThreadingHTTPServer((os.environ.get("FAKE_SERVICE_HOST", "127.0.0.1"), port), Handler).serve_forever()


if __name__ == "__main__":
    main()
