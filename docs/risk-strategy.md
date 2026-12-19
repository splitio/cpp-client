# Risk strategy

Draft of 10 November 2026, written for the first device customer (RDK/EntOS, C++20, GCC about 11). It lists what
could go wrong with this SDK on a device, how likely and how bad that is, what we have already done about it, and
what is still open. Evidence points to `docs/qualification-results.md`; nothing here is a new measurement.

How to read the ratings. **Likelihood** is how likely the problem is to reach a customer device given the work
already done (low, medium, high). **Impact** is the harm if it does (low: a wrong log line; medium: a feature
misbehaves; high: wrong treatment, crash or hang in the host application, data loss). Ratings are judgement, not
measurement. Entries are ordered by likelihood times impact, highest first.

| # | Risk | Likelihood | Impact | State |
|---|---|---|---|---|
| 1 | The SDK crashes, hangs or slows down the host application | low | high | mostly covered |
| 2 | A flag evaluates to a different treatment than the other SDKs give | low | high | covered, known gaps |
| 3 | Resource use on a small device (memory, threads, disk, battery) | medium | high | measured once, soak only one hour |
| 4 | Network or service failure leaves the device in a bad state | medium | medium | covered against a mock |
| 5 | Platform and toolchain differences (the customer's compiler and device; x86-64 now runs in CI) | medium | high | x86-64 covered in CI, device toolchain **not covered** |
| 6 | Release and support: CI does not run on its own, no rollback or versioning plan | high | medium | **open** |
| 7 | Public API changes after release | medium | medium | review needed |
| 8 | Hostile or corrupt input (responses, cache file, local files) | low | high | fuzzed, hours not days |
| 9 | Dependencies and supply chain | low | high | pinned, no audit |
| 10 | Security weakness (TLS, key handling, logging) | low | high | first pass done, 9 hardening items, no independent review |

## 1. The SDK crashes, hangs or slows down the host application

The host is a set-top box application the SDK must never hurt.

Done:

- Public calls do not throw for bad input; creation throws `SdkError` by design and `TryCreate` returns the error as a
  value. `tests/host_safety_test.cpp` covers hostile keys, flag names, attributes, 1 MB strings, NaN, every call after
  `Destroy()`, throwing listeners, `Destroy()` while eight threads evaluate.
- AddressSanitizer, UndefinedBehaviorSanitizer and LeakSanitizer (GCC 11, Clang 18) and ThreadSanitizer (Clang 18)
  runs are clean on the full suite. Real bugs found this way were fixed (a `Flush()` that reported delivery too
  early; a leak in the Configs parser).
- Fork handling is tested: a child process does not inherit running SDK threads (see the fork findings).
- Fuzzing found real undefined behaviour (a float to int64 cast out of range, undefined on x86-64) and it is fixed.

Open:

- The longest soak is one hour (healthy network, one device key, no outages). Slow leaks, descriptor leaks and
  timer drift need 24 hours or more.
- Behaviour when memory runs out is an OOM kill, not an exception; not tested on a real device.

Mitigation: run a 24-hour soak (the `soak` example that produced the one-hour run, device profile) before the
first customer build, covering outages and reconnects as well as a healthy network.

## 2. A flag evaluates to a different treatment than the other SDKs give

Done:

- The shared conformance suite (310,777 cases) passes.
- Differential testing against the Python SDK: about 520,000 cases earlier, then about 600,000 more with cycles,
  invalid regular expressions, NaN and infinity, large segments and varied partitions. No differences apart from the
  documented ones below. Two real differences were found and fixed earlier (Unicode digits, semver numerals), and a
  third today (`\uXXXX` in regular expressions).
- Mutation testing shows which parts of the evaluator the tests do not pin down; the gaps found were closed with
  tests (see the mutation section of the qualification results).

Known gaps, all documented and none fixed:

- Regular expressions use PCRE2, not Python's `re`. Some patterns differ. The SDK rejects the ones it can detect
  (`\g`, back references above group 999); a few valid-in-one-dialect patterns still disagree.
- A match that exceeds the PCRE2 limits (match steps, depth, heap) is "no match", where Python would keep going.
- Python's `repr()` of a string escapes every non-printable code point; the C++ code escapes only control
  characters up to U+00A0. It matters only when a list or object attribute is turned into text for a string matcher
  and holds such characters. Found during mutation triage on 10 November 2026; not fixed.
- Very long strings are limited (see the differential notes).

Mitigation: keep the differential run in the release checklist with a fresh seed range; decide whether to fix the
`repr()` gap (needs a Unicode printable table).

## 3. Resource use on a small device

Done: memory measured at 13 MB (100 flags), 30 MB (1,000) and 104 MB (5,000), about 20 kB per flag at peak, mostly
allocator slack; five threads while running, one after `Destroy()`; every queue is bounded by `Config`; a device
profile build exists with size and polling defaults.

Done on 18 November 2026: a heaptrack run of the live-check soak (staging, 50 keys, key churn, Linux arm64 container,
25 minutes, 429,305 evaluations, 0 control) shows a peak live heap of 10 MB and 119 KB still allocated at exit, against
110 KB for the same binary exiting right after start-up. So the heap does not retain memory across 58 million
allocations and about 180 key churns. The earlier growth in resident memory (about 25 MB an hour with churn) is
therefore not memory the SDK still holds; the likeliest cause is the C library's allocator keeping freed memory
(per-thread arenas). Tested the same day with two identical 25-minute runs (staging, 50 keys, key churn, Linux arm64
containers, one run after the other starting together): the default glibc settings grew at 33.0 MB an hour after the
5-minute warm-up (32.2 MB to 43.8 MB), and `MALLOC_ARENA_MAX=2` at 6.6 MB an hour (27.6 MB to 31.2 MB). That is
consistent with the allocator explanation and points to arena fragmentation, but it is one run of each, so it is not
proof; the slope also still shows a small rise with the setting on. Threads and file descriptors were stable in both
(no growth in threads, 0 to 2 in descriptors). One run recorded 1 slow evaluation in 545,338 (the other 0 in 544,559);
the host was busy with builds at the time, which is the likely cause but was not checked. The fix for a host that
cares is to set `MALLOC_ARENA_MAX` (or use another allocator); the SDK itself does not change.
The Harness soak pipeline also completed a 30-minute run (#3, success, all trend checks passed); its numbers are in the
run log and artifacts upload is not set up yet.

Open:

- The measurement is one run on arm64 Linux in a container. No measurement on the real device, and none after the
  latest changes.
- No soak longer than 30 minutes has completed on Harness; the stage timeout there is still 1 hour.
- Disk use of the persistent cache has not been measured over time.
- CPU and battery cost of polling and streaming are not measured.

Mitigation: agree a memory and CPU budget with the customer; add the footprint run to the release checklist; run it on
the device.

## 4. Network or service failure leaves the device in a bad state

Done: outage tests (service down, hangs mid-response, refuses connections) against the mock service; a live check
against the staging service passes after the latest changes (client-side and server-side flavors); `Destroy()`
returns promptly with the service unreachable. On 11 November the client-side SDK was also run against the real
staging service through a proxy that cut the path (silent link, refused connections, and a cold start during the
outage): evaluations never changed or slowed, and the SDK recovered by itself in about 20 s.

Open:

- A device that stays "not ready" after a failed first sync is the subject of open question 3 (a cap was applied as a
  default; the customer has not confirmed it).
- The wording and level of the "timed out" and usage-statistics ERROR lines logged on `Destroy()` are a judgement call
  and may alarm an operator reading device logs.
- No signal tells the application that syncing has stalled for a long time.
- `Flush(5 s)` returned after 15 to 22 s on a silent link, against its documented "at most `timeout`". Fixed: it
  now returns in about 5 s (re-checked against staging); data that was cut off stays queued and may be delivered twice.
  Still to do: run the new concurrency under a thread sanitizer on Linux.

Mitigation: decide the stalled-sync signal and the log wording with the customer before release.

## 5. Platform and toolchain differences

Done: arm64 native on macOS, and arm64 Linux in containers with GCC 11, GCC 12, GCC 13 and Clang 18, C++17 and
C++20, Debug and Release. The public headers compile with `-fno-exceptions`.

Done on x86-64 (17 November 2026): the Harness pipeline `cpp_client_ci` runs on Harness Cloud Linux VMs declared
`arch: Amd64` (x86-64 CPUs in virtual machines, not emulated). Runs #10 (default profile) and #11 (full nightly
profile) both passed: GCC 11 and 13, Clang 18, C++17 and C++20, none and ASan + UBSan, ThreadSanitizer, the whole
conformance suite, OpenFeature, and static and shared installed-package checks. The earlier Rosetta runs are kept in
qualification results as history. The CPU model of the runner is not recorded in the logs.

Open:

- The customer's real toolchain, C library and kernel are unknown; their RDK build is not reproduced. A cloud VM is not
  their device.
- Windows and big-endian are not supported or tested; 32-bit and musl are untested. `.github/workflows/ci.yml`
  describes a Windows job, but that workflow has never run and the Harness pipeline has no Windows stage.

The Redis consumer is built and tested in CI by the `redis_consumer` stage (single node, sentinel, cluster and TLS
fixtures from `tools/redis-fixtures.sh`; run #12 passed in 2 m 49 s). The other jobs still use `SPLIT_REDIS=OFF`, and
Redis is a server-side feature that the client-side product does not use.

Mitigation: ask the customer for compiler, libc and a sample build; add a cross-compile check; record `uname -m` and the CPU
model in the CI logs.

## 6. Release and support

Done: the Harness pipeline `cpp_client_ci` exists and has passed on both profiles (runs #10 and #11), and a soak
pipeline `cpp_client_soak` exists.

Open, and the highest likelihood on this list: neither pipeline has a trigger, so the checks run only when someone
starts them (no run on a pull request push, no nightly schedule). There is no written release checklist, versioning or
compatibility policy, no rollback plan for a bad release on devices, and no support process or owner named.

Mitigation: add a pull request trigger and a nightly schedule to `cpp_client_ci`; `docs/release-process.md` (draft)
turns the README release gates into steps and lists the rollback, support, vulnerability-report and advisory decisions
that belong to the owner; agree who answers a device problem report.

## 7. Public API changes after release

Done: `TryCreate` and `CreateResult` were added without breaking the throwing constructors; shared-library tests check
that internal symbols do not leak.

Reviewed on 18 November 2026 for the client-side headers: `docs/public-api-review.md` lists 5 changes to make before
the headers are frozen (`[[nodiscard]]`, an extensible `SdkError::Kind`, the 27 overloads (now one function per call), one misnamed `Status` field,
a table of clamped, rejected and logged fields) and 5 comment fixes; none is applied yet. The server-side headers and
`openfeature.hpp` have not been reviewed.

Open: remote evaluation
(open question 2) may add an option; whether the customer builds with exceptions is unanswered.

Mitigation: freeze and review the public headers before the first customer release; record the decision on the open
questions.

## 8. Hostile or corrupt input

Done: seven libFuzzer targets (response bodies, push events, local definition files, regular expressions and semantic
versions, the evaluator, the persistent cache, the HTTP layer), each run for an hour on 10 November 2026 after the
fixes; findings so far were fixed and kept as regression inputs. Hostile-response tests cover oversized and malformed
bodies. A damaged cache file is one of the fuzzed inputs.

Open: runs of a day or more; the Redis modes are not fuzzed; fuzzing does not cover the real TLS stack.

## 9. Dependencies and supply chain

Done: every fetched dependency (nlohmann json, PCRE2, hiredis, OpenFeature, abseil) is pinned to a release with a
SHA-256 hash; libcurl and zlib come from the system.

Open: no list of licences or known vulnerabilities per release; no check for new advisories; system libcurl and zlib
versions on the device are the customer's, not ours.

Mitigation: add a dependency and licence table and an advisory check to the release checklist.

## 10. Security weakness

Open: no security review has been run on the code (TLS verification, certificate pinning, SDK key handling, log
scrubbing, the cache file permissions). Individual pieces have tests (the log scrubbers are fuzzed, pinning has
tests) but nothing looks at the whole.

A first pass was done on 18 November 2026 (`docs/security-review.md`): a manual read of the HTTP layer, the device cache
and the streaming size limits by the maintainer's AI assistant, not an independent review. It found nothing remotely
exploitable but 9 hardening items; S1 (no minimum TLS version), S2 (redirects keep the SDK headers and skip pinning) and
S3 (cache temporary file created before its permissions are set) should be fixed before a customer build. The evaluator,
regex, JSON, threading, fork, Redis and OpenFeature code were not read.

Mitigation: fix S1 to S3, then get a review of the rest by someone who did not write it.

## Decisions needed from the owner

1. Whether to prepare the 24-hour soak now.
2. Which of risks 5, 6 and 10 to take on before the first customer build (CI triggers and the
   fixes for security findings S1 to S3 are now the cheapest large reductions; x86-64, hosted CI and a Redis CI job
   are done).
3. Whether the `repr()` gap in risk 2 is worth fixing or only documenting.
4. The stalled-sync signal and the destroy log wording (risk 4), and the "not ready" cap (open question 3), which need
   an answer from the customer.
