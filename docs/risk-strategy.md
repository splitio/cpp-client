# Risk strategy

Draft of 10 November 2026, written for the first customer (Comcast, RDK/EntOS, C++20, GCC about 11). It lists what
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
| 5 | Platform and toolchain differences (x86-64, Comcast's compiler) | medium | high | **not covered** |
| 6 | Release and support: no hosted CI, no rollback or versioning plan | high | medium | **open** |
| 7 | Public API changes after release | medium | medium | review needed |
| 8 | Hostile or corrupt input (responses, cache file, local files) | low | high | fuzzed, hours not days |
| 9 | Dependencies and supply chain | low | high | pinned, no audit |
| 10 | Security weakness (TLS, key handling, logging) | low | high | **no review run** |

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

Open:

- The measurement is one run on arm64 Linux in a container. No measurement on the real device, and none after the
  latest changes.
- Disk use of the persistent cache has not been measured over time.
- CPU and battery cost of polling and streaming are not measured.

Mitigation: agree a memory and CPU budget with Comcast; add the footprint run to the release checklist; run it on
the device.

## 4. Network or service failure leaves the device in a bad state

Done: outage tests (service down, hangs mid-response, refuses connections) against the mock service; a live check
against the staging service passes after the latest changes (client-side and server-side flavors); `Destroy()`
returns promptly with the service unreachable. On 11 November the client-side SDK was also run against the real
staging service through a proxy that cut the path (silent link, refused connections, and a cold start during the
outage): evaluations never changed or slowed, and the SDK recovered by itself in about 20 s.

Open:

- A device that stays "not ready" after a failed first sync is the subject of open question 3 (a cap was applied as a
  default; Comcast has not confirmed it).
- The wording and level of the "timed out" and usage-statistics ERROR lines logged on `Destroy()` are a judgement call
  and may alarm an operator reading device logs.
- No signal tells the application that syncing has stalled for a long time.
- `Flush(5 s)` returned after 15 to 22 s on a silent link, against its documented "at most `timeout`". Fixed: it
  now returns in about 5 s (re-checked against staging); data that was cut off stays queued and may be delivered twice.
  Still to do: run the new concurrency under a thread sanitizer on Linux.

Mitigation: decide the stalled-sync signal and the log wording with Comcast before release.

## 5. Platform and toolchain differences

Done: arm64 native on macOS, and arm64 Linux in containers with GCC 11, GCC 12, GCC 13 and Clang 18, C++17 and
C++20, Debug and Release. The public headers compile with `-fno-exceptions`.

Open:

- **x86-64 has never run natively.** Undefined behaviour that the hardware hides on arm64 shows up there (the float
  cast above is an example).
- Comcast's real toolchain, C library and kernel are unknown; their RDK build is not reproduced.
- Windows and big-endian are not supported or tested; 32-bit is untested.
- The Redis build and the OpenFeature variants are not covered by the runs above.

Partly done: GCC 11 (C++20) and Clang 18 on x86-64 under Rosetta pass, including ASan and UBSan (see qualification results). Still open: ThreadSanitizer on x86-64 and real hardware.

Mitigation: a native x86-64 runner (`tools/x86-check.sh` runs the whole matrix on one, including TSan); ask Comcast for compiler, libc and a sample build; add a cross-compile check.

## 6. Release and support

Open, and the highest likelihood on this list: there is no hosted CI (deferred), so the checks in this repository run
only when someone runs them. There is no written release checklist, versioning or compatibility policy, no rollback
plan for a bad release on devices, and no support process or owner named.

Mitigation: turn on hosted CI (the workflow is in PR 33, deferred by the owner); write a release checklist from the runs in
`docs/qualification-results.md`; agree who answers a device problem report.

## 7. Public API changes after release

Done: `TryCreate` and `CreateResult` were added without breaking the throwing constructors; shared-library tests check
that internal symbols do not leak.

Open: the public API review (`CONTRIBUTING.md`) has not been done for the whole surface; remote evaluation
(open question 2) may add an option; whether Comcast builds with exceptions is unanswered.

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
versions on the device are Comcast's, not ours.

Mitigation: add a dependency and licence table and an advisory check to the release checklist.

## 10. Security weakness

Open: no security review has been run on the code (TLS verification, certificate pinning, SDK key handling, log
scrubbing, the cache file permissions). Individual pieces have tests (the log scrubbers are fuzzed, pinning has
tests) but nothing looks at the whole.

Mitigation: run a security review of the diff before the first release.

## Decisions needed from the owner

1. Whether to prepare the 24-hour soak now.
2. Which of risks 5, 6 and 10 to take on before the first customer build (a native x86-64 runner, hosted CI and a
   security review are the three cheapest large reductions).
3. Whether the `repr()` gap in risk 2 is worth fixing or only documenting.
4. The stalled-sync signal and the destroy log wording (risk 4), and the "not ready" cap (open question 3), which need
   an answer from Comcast.
