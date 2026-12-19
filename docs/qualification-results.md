# Qualification results

> **Note on type names (12 November 2026).** This file is a historical log and is not rewritten. The runs below
> were made before the Dart-style API and refer to `ClientSideFactory` (and, for the server side, to
> `split::SplitFactory`). Those types were replaced by `split::client_side::SplitFactory` and
> `split::server_side::SplitFactory`; the runs themselves were not repeated under the new names. See the README for
> the current API.

A running log of the runs that qualify the SDK for production. Each entry says what ran, on what, and
what it does not show. See `docs/device-check-results.md` for the device-profile build and size runs.

All runs: Docker on an arm64 host (native, not emulated), Debug build, warnings as errors,
`tools/docker-check.sh`, Redis off. Debug build unless the row says Release. The first two rows ran without the shared conformance suite mounted,
so they cover the unit and mock-service tests only. Rows marked "with conformance" mount the suite
at `../rust-client/conformance` inside the container, which registers the `split_conformance` ctest target.

| Date | Compiler / OS | Standard | Sanitizer | Result |
| --- | --- | --- | --- | --- |
| 3 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | ASan + UBSan | First run: tests passed, **LeakSanitizer reported a leak** in the Configs parser. Fixed in `5dc8706`; second run clean. |
| 3 Nov 2026 | Clang 18.1.3, Ubuntu 24.04 | C++17 | ASan + UBSan | 3 of 3 ctest targets pass, no sanitizer report. |
| 3 Nov 2026 | Clang, Ubuntu 24.04 | C++17 | TSan | Clean (run earlier the same day). |
| 3 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | ASan + UBSan, with conformance | 4 of 4 ctest targets pass, including `split_conformance`. |
| 3 Nov 2026 | GCC 13.3, Ubuntu 24.04 | C++17 | ASan + UBSan, with conformance | 4 of 4 ctest targets pass. `split_conformance` took 110 s here against 1.7 s on GCC 11 and `split_tests` 252 s against 67 s; the slowdown is unexplained (not a failure, host load is the likely cause). |
| 3 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | ASan + UBSan, with conformance and `host_safety_test` | 4 of 4 ctest targets pass. |
| 3 Nov 2026 | Clang, Ubuntu 24.04 | C++17 | TSan, with conformance and `host_safety_test` | 3 of 3 ctest targets pass, no race reported. |
| 3 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | None, **Release** (optimized, `NDEBUG`), warnings as errors | 3 of 3 ctest targets pass, including `split_conformance`. |
| 3 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | TSan | **Not usable**: 258 reports, all traced to or consistent with the GCC 11 TSan false positive below. |
| 3 Nov 2026 | GCC 12.3, Ubuntu 22.04 | C++20 | TSan, with conformance | First run: one race, in the test harness (`runtime_delivery_test.cpp` wrote `delay_ms` without the lock). Fixed in the test; second run: 3 of 3 pass, no report. |
| 4 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | ASan + UBSan + LeakSanitizer, `split_tests` run directly (no conformance mounted) | 271 tests, 0 failed, 6 skipped (external fixtures). Includes the fork tests; the multi-threaded fork stress test is skipped under ASan (finding below). |
| 4 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | None, **Release** | The fork tests (`split_tests fork_`), 100 consecutive runs, each about 80 forks including the stress test: 0 failures. |
| 4 Nov 2026 | Apple clang 17, macOS arm64 (not Docker), Debug, default standard | default | None | Full ctest, 3 of 3 pass, including the fork tests. |
| 4 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | None, **Release**, `ctest -j4` run repeatedly, before the `Flush` fix | **Failed in 2 of the first 3 runs**: `user_consent_declined_records_nothing_but_the_listener_still_sees_impressions` (finding below). |
| 4 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | None, **Release**, `ctest -j4` run 10 times, after the fix | 10 of 10 pass, including conformance. The test above 150 times on its own: 0 failures. |
| 4 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | ASan + UBSan + LSan, with conformance, after the fix | 4 of 4 ctest targets pass, no sanitizer report. |
| 4 Nov 2026 | Clang 18, Ubuntu 24.04 | C++17 | ASan + UBSan, no conformance mounted, after the `Flush` fix | 3 of 3 ctest targets pass, no sanitizer report. |
| 4 Nov 2026 | GCC 13.3, Ubuntu 24.04 | C++17 | None (Debug), no conformance mounted, after the `Flush` fix | 2 of 2 ctest targets pass. |
| 5 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | None, **Release**, and ASan + UBSan + LSan, after the device polling default and first-sync cap change | `split_tests` run directly: 281 tests, 0 failed, 6 skipped, in both builds. Release `split_conformance`: 310,777 passed, 0 failed. Not repeated on Clang, GCC 13, TSan or macOS. |
| 5 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | None, **Release**, and ASan + UBSan + LSan, after adding `TryCreate` | `split_tests` run directly: 285 tests, 0 failed, 6 skipped, in both builds. Release `split_conformance`: 310,777 passed, 0 failed. The public headers also compile with `-fno-exceptions` (C++17 and C++20, `-Wall -Wextra -Werror`), and a `-fno-exceptions` program linked against the library gets a bad key back as a value. Not repeated on Clang, GCC 13, TSan or macOS. |
| 5 Nov 2026 | GCC 13.3, Ubuntu 24.04 | C++17 | None (plain), after `TryCreate`, the polling default and the `Client` host-safety tests | 3 of 3 ctest targets pass, including conformance. |
| 5 Nov 2026 | Clang 18, Ubuntu 24.04 | C++17 | ASan + UBSan, same tree | 4 of 4 ctest targets pass, including conformance. |
| 5 Nov 2026 | Clang 18, Ubuntu 24.04 | C++17 | TSan, same tree | 3 of 3 ctest targets pass, including conformance, no race reported. A first attempt in a container with Docker's default seccomp profile crashed at start-up ("personality(ADDR_NO_RANDOMIZE) failed"); that is TSan being unable to disable address randomization there, not an SDK result. The pass is from a container with `seccomp=unconfined`. |
| 5 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | Packaging check (install and `find_package`) | Static, shared and the three shared-library isolation tests pass. Not run: OpenFeature variants, macOS, Windows. |
| 4 Nov 2026 | Clang 18, Ubuntu 24.04 | C++17 | TSan, first run with the fork tests | **Failed**: four fork tests died with "ThreadSanitizer: starting new threads after multi-threaded fork is not supported" (finding below). |
| 4 Nov 2026 | Clang 18, Ubuntu 24.04 | C++17 | TSan, `die_after_fork=0`, fork stress test skipped, with conformance, outage tests and the `Flush` fix | 3 of 3 ctest targets pass, no race reported. |
| 4 Nov 2026 | GCC 11.4, Ubuntu 22.04 | C++20 | ASan + UBSan + LSan, with conformance and the outage tests | 4 of 4 ctest targets pass, no sanitizer report. |
| 4 Nov 2026 | Apple clang 17, macOS arm64 (not Docker), Debug | default | None | Full ctest, 3 of 3 pass, including the outage tests. |

## Finding: Flush() could report "delivered" while a batch was still being sent

The Release flake above was a real SDK bug, not a test race. The delivery thread takes a batch off the impressions
queue and then posts it. `Flush()` ran `SyncImpressions` on the caller's thread; when the delivery thread already held
the only batch, the queue looked empty, `Flush()` returned true at once, and the post had not finished. A host that
calls `Flush()` just before powering a device off could lose that batch while being told it was sent. Events, counts
and unique keys had the same gap. It showed up when granting consent woke the delivery thread at the same moment
a test called `Flush()`.

Reproduced deterministically by `flush_waits_for_a_send_the_delivery_thread_already_has_in_flight`, which holds the
impressions post open at the mock server and checks that `Flush()` does not return until it is released. It failed
3 of 3 runs before the fix. The fix is one send lock per kind of data in `DataSync`, held from taking a batch until its
post ends, so a concurrent `Flush()` waits and then sees what is really left. A `Flush()` can now wait for another
thread's post. That wait was first bounded only by the post's own HTTP timeouts; it now stops at the flush deadline (see
the `Flush(timeout)` fix below). `Destroy()` was not affected, because it joins the delivery thread before its final flush.

## Finding: ThreadSanitizer does not support the fork tests

The fork tests were added after the last TSan run, so the first TSan run with them on Linux Clang failed four of them. Two
causes, both in TSan and not in the SDK:

- TSan kills a process that starts a thread after a fork of a multi-threaded process. The fork tests create a new
  factory in the child, which is the supported way to use the SDK after `fork()`. `CMakeLists.txt` now sets
  `TSAN_OPTIONS=die_after_fork=0` for the tests under TSan, and the single-threaded fork tests pass.
- `fork_while_threads_use_the_sdk` forks while other threads run. The child then died inside the TSan runtime (a SEGV
  with no SDK frame, "nested bug in the same thread", exit status 66). The test is skipped under TSan, as it already is
  under ASan, and runs without a sanitizer (100 consecutive runs, 0 failures).

So TSan covers the fork guard only for the single-threaded case. The multi-threaded fork case rests on the Release
runs, not on a race detector.

## Outage tests

`tests/runtime_outage_test.cpp` drives a client-side factory against a mock service that can fail, hang or send damaged
data. It covers: an outage after ready (the SDK keeps the flags it has, keeps trying, and picks up a new version when
the service returns); a service that never answers (`BlockUntilReady` times out, evaluation returns control within 200 ms,
`Destroy()` returns within 4 s); a response that is not JSON, is cut off, is empty or has the wrong shape (the SDK never
becomes ready or crashes, and recovers on the next attempt; after ready it keeps its flags); and a service that flips
between healthy and failing. It found no SDK defect, but showed how long a device can stay not ready after a failed
first sync (open question 3 in `docs/open-questions.md`).

## Finding: AddressSanitizer's allocator is not fork-safe

The fork stress test (`fork_while_threads_use_the_sdk`: other threads evaluate and create factories while the
test forks 40 times) hung intermittently in the child under ASan, on macOS and on Linux GCC 11. A gdb backtrace of
the hung Linux child showed its sync thread inside `__sanitizer::StaticSpinMutex::LockSlow` in the allocator,
while the main thread waited to join it. No SDK frame held anything. The lock was held by a parent thread at the
moment of `fork()`; that thread does not exist in the child. glibc's `malloc` registers fork handlers, and the
same test passed 100 consecutive runs without a sanitizer. So the test is skipped under ASan (documented in the
test); the single-threaded fork test still runs under every sanitizer. TSan with this test was not run (GCC 11's
TSan is unusable, see below).

## Finding: the ASan fork test hangs on GCC 11, not because of test order

Found 6 November 2026 while adding the attribute-rules tests. With the new file `tests/core_attribute_rules_test.cpp`
placed early in the `split_tests` list, the Linux ASan build (GCC 11) hung 5 times out of 5 in
`fork_inherited_factory_returns_control_and_child_factory_works`; with the file last it passed. The test order only
changed the odds. The real cause is the one in the finding above: GCC 11's libsanitizer does not make its allocator and
stack-depot locks fork-safe, so when a parent thread (the SDK's sync thread) holds one at the moment of `fork()`, the
child spins on it forever (`__sanitizer::StaticSpinMutex::LockSlow` in the atfork child handler, seen with gdb). It
shows in about 0.5 to 1% of runs (Harness run XbOTlVbWTpikpeW51qGqew). The test is therefore skipped under ASan on GCC
older than 12 (reported as `skip`); it still runs under ASan on GCC 13 and Clang, and everywhere without ASan. The
file order in `CMakeLists.txt` no longer matters for this.

## Finding: GCC 11 leaks braced-list elements when a later element throws

`Json x = {{"a", f()}, {"b", g()}}` leaks the already-built elements if `g()` throws, on GCC 11.
Found by the first ASan run in `core/configs.cpp` (matcher data and partitions). Rule for new code:
call anything that can throw before the braced list, then put the results in it.

## Finding: GCC 11's ThreadSanitizer reports false races on timed condition-variable waits

On GCC 11.4 (Ubuntu 22.04) TSan gave 258 reports: "double lock of a mutex" inside `condition_variable::wait`, and
data races where both sides hold the same mutex (for example `Health::SetReady` against `WaitReady`). The
likely cause is that GCC 11's `libtsan` does not intercept `pthread_cond_clockwait`, which libstdc++ uses for
`WaitFor` and `WaitUntil`, so TSan misses the unlock and relock. This is a diagnosis from the evidence, not
confirmed against the GCC bug tracker: the same tests on GCC 12.3 (same OS, same C++20) report none of them, and
Clang TSan was already clean. So TSan results for this SDK come from GCC 12 and Clang, not from GCC 11. The
product code itself, built with GCC 11, is covered by the ASan, UBSan and Release runs above.

## Memory footprint (first measurement)

`tools/footprint/run.sh` runs a `ClientSideFactory` against a fake service on localhost that serves N synthetic flags,
waits for ready, evaluates every flag five times, and reads resident memory from `/proc/self/status`. Run on
4 Nov 2026: GCC 11.4, Ubuntu 22.04, arm64 native Docker, device profile (`SPLIT_DEVICE_PROFILE=ON`), `MinSizeRel`,
C++20, streaming off, no disk cache, default queue sizes. The flags are about 1.4 kB of JSON each (a ten-key whitelist,
a segment rollout, a default rule, a configuration string).

| Flags | JSON served | Resident, before the SDK | Resident, ready | Peak | Resident, after 5 rounds of evaluations | Threads |
| --- | --- | --- | --- | --- | --- | --- |
| 100 | 133 kB | 8.1 MB | 13.0 MB | 13.0 MB | 13.1 MB | 5 |
| 1,000 | 1.3 MB | 8.1 MB | 29.7 MB | 30.8 MB | 31.4 MB | 5 |
| 5,000 | 6.6 MB | 8.1 MB | 104.4 MB | 110.9 MB | 116.7 MB | 5 |

What this shows:

- Memory grows linearly with the flag count, at about 20 kB per flag at its peak. **That figure is mostly memory the
  allocator keeps after parsing, not what the SDK holds; see "Where the memory goes" below.**
- Evaluating adds memory because impressions are queued (about 12 MB after 25,000 evaluations at 5,000 flags).
  The queue is bounded by `Config` (10,000 impressions by default), so this stops growing.
- Memory is not given back to the system after `Destroy()` (glibc keeps the heap), so a process that creates and
  destroys factories will not shrink.
- The SDK uses five threads once running and one after `Destroy()`.

### Where the memory goes (5 November 2026)

`tools/footprint/probe.cpp` now also prints glibc's live bytes and the resident size after `malloc_trim(0)`. Same
machine, build and fake service as above.

| Flags | Resident, ready | Live heap, ready | Resident after `malloc_trim` | Peak |
| --- | --- | --- | --- | --- |
| 1,000 | 29.7 MB | 3.8 MB | 14.8 MB | 30.8 MB |
| 5,000 | 104.4 MB | 17.7 MB | 29.2 MB | 110.8 MB |

- **What the SDK holds once synced is small:** about 3.5 kB per flag live (about 2.6 times the flag's JSON), or about
  4.2 kB per flag resident once the allocator hands freed memory back. At 5,000 flags that is 17.7 MB live.
- **The rest is a peak while the first sync parses the response, and glibc keeps it afterwards.** Parsing the 7.0 MB
  response into a JSON tree on its own costs about 47 MB (6.7 times the text; measured separately with
  `nlohmann::json::parse`), on top of the body held in memory. The remaining part of the roughly 100 MB peak was not
  broken down.
- **Resident stays high after the sync** (104 MB at 5,000 flags) until `malloc_trim` runs; the SDK does not call it.
- **Under a memory limit the peak is what matters.** The probe ran in a container with a cgroup limit, the fake
  service in another container so its memory does not count (exit 137 is the kernel's OOM kill):

  | Flags | Limit | Result |
  | --- | --- | --- |
  | 5,000 | 128 MB | completes |
  | 5,000 | 96 MB | **killed** |
  | 5,000 | 64 MB | **killed** |
  | 1,000 | 48 MB | completes |
  | 1,000 | 32 MB | completes (peak 30.7 MB) |
  | 1,000 | 24 MB | **killed** |

  A kill is SIGKILL: the SDK cannot catch it and the host application dies with it. On Linux an allocation that does
  not fit usually ends this way, not as `std::bad_alloc`, so "behaviour when allocation fails" is mostly this case. The
  steady state would fit in a smaller limit; the first sync is what does not. Tracked as question 4 in
  `docs/open-questions.md`.
- The default `Config::device_max_response_bytes` is 8 MB, so a 5,000-flag response of 7.0 MB is close to the cap. What
  a larger response does was not tested here.

Caveats: synthetic flags, glibc on arm64 only, one response (the fake service does not page), and Docker's
`OOMKilled` flag is sticky between runs, so the exit code was used.

What it does not show: the flags are synthetic, so real flags may cost more or less; the host process's own memory is
not included beyond the 8 MB baseline; there was no memory limit, so behaviour at a limit (what happens when an
allocation fails) is untested; and nothing ran on a device or under RDK/EntOS libraries.

## Live service check (staging, 5 November 2026)

`tools/live_check` is a small program that links the SDK like an application and talks to the real staging service
(`*.split-stage.io`) with a client-side key read from a protected file. Run on macOS arm64 (Apple clang, Release,
device profile), so it says nothing about Linux, a device or GCC. The staging environment had 19 flags.

| Check | Result |
| --- | --- |
| Ready (flags and memberships) | About 1.4 to 2.0 s from a cold start. |
| Same 19 flags, one device key, against the official JavaScript browser SDK (`@splitsoftware/splitio-browserjs`) | 19 of 19 treatments identical. |
| 30 device keys x 19 flags (570 evaluations) against the same JavaScript SDK | 570 of 570 identical. The percentage rollouts and the three-way split came out mixed across keys (for example `rsdk_rollout` on for 10 of 30), so bucketing agrees. |
| Streaming connects | The SDK reached streaming mode about 3 s after ready and stayed there. |
| Flag change over streaming | Killing and restoring `experiment-pendulum` in Staging-onboarding: the SDK fired `kSdkUpdate` for the flag and the treatment changed `on` to `off` and back to `on`, each seen within the few seconds between the change and my next look; the treatment changed 0.1 to 0.2 s after the update event (the watcher checks every 200 ms). End-to-end latency from the change was not measured. |
| Flag change over polling (streaming off, 5 s period) | Same kill and restore: both changes were seen. |
| Membership change over streaming | Adding the device key to segment `rsdk_beta_users`: `kSdkUpdate` for the segment, and `rsdk_segment` changed `off` to `on` within about 10 s. The removal was not watched long enough to see the SDK react (the service itself took 10 to 20 s to drop the key from `/memberships`). |
| Segment rule, positive side | Keys `seg-1` and `seg-2` (members) evaluate `on` with label "in segment rsdk_beta_users" on both SDKs; non-members `off`. |
| `Track` plus `Flush` | Both returned success. The event and impressions have **not** been confirmed in the staging UI yet. |
| Wrong SDK key | The service answered 400 (flags) and 401 (events). The SDK never became ready, evaluated to `control`, nothing threw, and it returned within the limit. |
| Service unreachable | `BlockUntilReady` threw `kTimeout`, evaluation answered `control` in under 200 ms, nothing else threw. |
| Empty SDK key or device key | `TryCreate` returned an error value. |

The first comparison used keys with no attributes, so the flags that depend on attributes, semver, a whitelist or a
rule-based segment (`rsdk_attr`, `rsdk_attr_misc`, `rsdk_semver`, `rsdk_whitelist`, `rsdk_rbs`) were "off" for every
key. A second comparison read those flags' rules from the service and chose inputs that should and should not match
(`live_check rules`: 28 attribute cases and a whitelist check, run for two device keys, against the same JavaScript SDK):

| Rule | Cases | Result |
| --- | --- | --- |
| Whitelist (device key `mayank` on, another key off) | 2 | Identical, and as expected. |
| Attribute in a list (`plan`), text compare | 4 | Identical, including `Premium` (case-sensitive, off). |
| Number (`age >= 18`) | 5 | Identical (before 6 Nov: 4, the decimal value differed). |
| Boolean (`paying`), including the text `"true"` | 3 | Identical. |
| Date (`signup >= 2026-01-01`) | 2 | Identical (before 6 Nov: 1, the millisecond value differed). |
| Set (`roles` contains any of admin, ops) | 3 | Identical. |
| Semver (`app_version >= 2.1.0`), incl. `2.10.0`, `3.0.0-beta`, `2.1.0-rc1`, `not-a-version` | 6 | Identical. |
| Rule-based segment (`country` in FR, DE) | 5 | Identical, including lower case `fr` (off). |

The first run found two differences from the browser SDK. The matcher engine had followed the server SDKs: a
decimal attribute never matched a numeric rule, and a date attribute was read as seconds. On 6 November 2026 the
client-side SDK was changed to follow the browser SDK (see `docs/client-side-parity.md`, "Attribute rules"). The
server-side SDK is unchanged. Rerun on macOS against staging after the change: all 28 cases and the whitelist check are
identical to the JavaScript SDK, with no differences.

### Attribute rules for the client-side SDK (6 November 2026)

| Check | Result |
| --- | --- |
| New unit tests (`tests/core_attribute_rules_test.cpp`, 8 tests) | 5 failed before the change (browser rules); all pass after. The server-rule tests passed before and after. |
| Flavor test and device end-to-end test (`runtime_flavor_test`, `runtime_device_test`) | Pass. The device test evaluates decimal and millisecond date attributes through a real `ClientSideFactory` against the mock service. |
| macOS Debug, full suite | 288 tests, 0 failed. `split_conformance` passed (the server rules are unchanged). |
| Linux Release (GCC 11.4), ctest | 3 of 3 passed, including conformance. |
| Linux ASan + UBSan + LSan (GCC 11.4) | `split_tests` 302 tests, 0 failed, 6 skipped, with the new test file listed last. See the finding "the ASan fork test hangs on GCC 11, not because of test order". |
| Live `rules` against staging (macOS) | 28 cases and the whitelist check, all identical to the JavaScript SDK. |

Not run at the time: TSan and the Linux live run (both done later, see "Linux live run after the attribute-rules change"), and the persistent-cache path against a real cache file (the
cache is parsed with the same options as the network path, which the code shows but no test exercises).

Impressions were off for the JavaScript run, so nothing compares impression contents.

Changes I made to the staging data (project `onboarding`, environment `Staging-onboarding`, through the `harness-qa0`
tools), all reverted: I killed and restored the flag `experiment-pendulum` four times, and added and removed the key
`cpp-live-check-1` in the segment `rsdk_beta_users` twice. The segment holds its original members (`seg-1`, `seg-2`)
and the flag is not killed.

A mistake worth recording: my first streaming timing runs showed no updates, and I almost concluded the service does
not push to client-side streams. The cause was my test harness: background processes started from the same shell
call were killed when the call returned. A raw capture of the stream, kept alive properly, showed the service sends
`SPLIT_KILL`, `SPLIT_UPDATE` and membership messages, and the SDK handles them.

Two things seen in the logs, fixed afterwards (6 November 2026):

- Destroying the factory while the streaming auth request was in flight logged two ERROR lines ("Exception raised
  while authenticating", "error performing sse auth request"). That was the SDK aborting its own request. It is now
  quiet. Test: `runtime_delivery_test` (destroy during auth logs no error). The test failed before the fix.
- With a rejected key, the flush on destroy retried the 401 about five times in four seconds. A 401 or 403 now stops
  the retry loop for the rest of that flush. Test: `runtime_delivery_test` (rejected key is posted once, not
  retried; it was eight posts before the fix).
- Verification: macOS Debug full suite (278 tests) passed. Linux Release and ASan builds (GCC, `split-fork-dbg`)
  passed with conformance. Not rerun: TSan.

### Linux live run (6 November 2026)

Same `live_check` program, built with GCC 11.4 in the device profile (MinSizeRel, Ubuntu 22.04 container on an arm64
host, so not a device), run against staging with the fixes above. The key was copied in for the run and deleted.

| Mode | Result |
|---|---|
| `discover` | Ready in 1.6 s, 19 flags, evaluations as on macOS. |
| `rules` | (Before the attribute-rules change.) Same two differences from the browser SDK as on macOS (decimal attribute, date attribute); everything else matched. Rerun on Linux after the change: see the next section. |
| `track` | Ready, event queued, streaming up, `Flush` delivered everything. |
| `negative` | Empty keys give error values; a bad key never becomes ready and returns within 20 s; an unreachable service gives `control` instantly and the wait times out with `kTimeout`. With the rejected key the impressions post was sent once (it was about five times before the fix). |

Two small things seen in this run, not fixed:

- On destroy, the last request (usage stats) can be cut off by the flush deadline and logs
  "Error posting runtime stats: ... Callback aborted" at ERROR. It is the same kind of noise as the auth line fixed
  above. Staging answered each request in 1 to 2 seconds, so a destroy took about five seconds, which is the whole
  `flush_timeout`.
- With a rejected key the destroy warning says "timed out" although the flush stopped early because of the 401.
  The wording is misleading, the behaviour is right.

### Linux live run after the attribute-rules change, and a one-hour soak (6 November 2026)

Same program and container as above (GCC 11.4, device profile, Release, arm64 host), built from the tree with the
attribute-rules change, against staging. The key file was mounted read-only and never copied into the container.

| Mode | Result |
|---|---|
| `rules` | Ready in 3.6 s. All 28 cases and the whitelist check gave the expected treatment and label; no `MISMATCH` line. This includes the decimal and the millisecond-date attributes that differed before the change. |
| `track` | Ready, event queued, streaming up, `Flush` delivered everything. |
| `negative` | Same results as before: empty keys give error values, a bad key never becomes ready and returns within 20 s, an unreachable service gives `control` instantly and the wait times out. |
| `soak` 3600 s (evaluating every flag about every 50 ms, streaming) | At the last reading I captured (53 minutes in): 1.2 million evaluations, 18.5 MB resident (18.2 MB after the first minutes), 9 threads, still on streaming. No growth in memory or threads. The container removed itself at the end, so the final readings were not kept. |

The soak was one hour, one device key, a healthy network. It does not cover outages, reconnect storms or hours of
flag changes.

Clang 18 ThreadSanitizer (`tools/docker-check.sh ubuntu:24.04 17 thread clang`, C++17) on the same tree: 2 of 2 ctest
targets passed.

The usage-stats "Callback aborted" ERROR on destroy (see above) appears on Linux too and is still not fixed.

## Fuzzing (6 November 2026)

`tests/fuzz/` has six libFuzzer targets for everything that parses bytes from outside the process. They use
libFuzzer from Clang, so there is no new dependency. `tools/fuzz.sh [SECONDS [OUT_DIR]]` builds them with Clang
and AddressSanitizer + UBSan in a container and runs each, starting from the seed corpus in `tests/fuzz/corpus`.
See `cmake/fuzz.cmake` for the manual commands.

| Target | Covers |
|---|---|
| `fuzz_api_parsers` | Flag, segment and membership response bodies |
| `fuzz_push` | SSE events, base64, gzip and zlib payloads, bitmaps, key lists |
| `fuzz_definitions` | Flag and rule-based-segment definitions, localhost JSON, YAML, legacy and segment files |
| `fuzz_matchers` | Regular expressions and semantic versions (also checks that `Compare` is antisymmetric) |
| `fuzz_evaluator` | Random flag and rule-based-segment definitions evaluated for random keys and attributes under both attribute-rule sets; `Evaluate` must not throw or hang and must answer the same twice |
| `fuzz_cache` | A damaged, truncated or hostile persistent cache file (raw, and patched so it passes the validity checks), including parsing the flags it holds |

First run, 600 s per target: `fuzz_api_parsers` 6.3 million runs, `fuzz_push` 9.3 million and `fuzz_matchers` 14.6
million, no findings. `fuzz_definitions` found two bugs, both in the localhost YAML reader, both fixed with a
test that failed first:

- A stray `}` inside a `[...]` list made the reader loop without moving, growing the list until the process ran out
  of memory (a 109-byte input). It now throws `ParseError`. Test: `core_localhost_test`
  (stray closer in a flow sequence).
- Invalid UTF-8 in a YAML file made nlohmann's `dump()` throw a `type_error`, which is not a `ParseError` and so
  escaped the parser. The two `dump()` calls now replace invalid bytes, as the other call sites do. Test:
  `core_localhost_test` (invalid UTF-8).

The same family of bug was in the persistent attribute store: one attribute with invalid UTF-8 made the whole save
fail silently (caught, so no crash) and none of the attributes survived a restart. Fixed the same way. Test:
`runtime_device_push_test` (attribute with invalid UTF-8); it failed before the fix.

After the fixes, a second run of 300 s per target (2.7 million, 4.1 million, 2.2 million and 7.3 million runs) found
nothing.

Third run, all six targets, 600 s each, on the tree with the fixes: `fuzz_api_parsers` 6.2 million runs, `fuzz_push`
12.1 million, `fuzz_definitions` 1.4 million, `fuzz_matchers` 20.8 million, `fuzz_evaluator` 12.2 million and
`fuzz_cache` 6.2 million. No findings. The three inputs behind the fixes above are kept as regression seeds
(`tests/fuzz/corpus/definitions/regress_*`).

This is minutes of fuzzing from a small corpus on one machine. It finds shallow bugs, not deep ones, and does not
cover the HTTP layer (see "Hostile responses" below for tests of that). Run it longer (for example
`tools/fuzz.sh 3600`) before a release, and keep the grown corpus.

## Hostile responses (6 November 2026)

`tests/runtime_outage_test.cpp` already covered a service that fails, hangs, truncates, sends text, nothing, or the
wrong JSON shape. Added, each against a real `ClientSideFactory` and the loopback mock service: an endless
redirect (302 to the same address), a body announced as gzip that is not gzip, a 1 MB header value, a body ten
times the response size limit (80 MB against the 8 MB default), and a body that arrives one byte every 20 ms.
For the first four the SDK never becomes ready from the bad answer, keeps the flags it already has, and recovers
when the service does. For the slow drip, evaluation returns `control` in under 200 ms and `Destroy()` returns
within 4 s. All passed on the first run, so these are regression tests, not bug finds.

## Static analysis (6 November 2026)

`tools/analyze.sh` runs clang-tidy 18 (bugprone, clang-analyzer, performance, a few cert checks) and cppcheck over
`src/` and `include/` in a container. It reports; it is not a gate yet. Result: 93 clang-tidy notes and 7 cppcheck
notes in project code, none a defect on reading:

- 56 `performance-enum-size` (enums could use a smaller type) and 8 `performance-inefficient-vector-operation`
  (missing `reserve`), 4 `performance-unnecessary-value-param`: style and speed, not correctness.
- 14 `bugprone-empty-catch`: deliberate, the SDK must not throw into the host; worth a comment at each.
- `cert-err33-c` on `snprintf` results (output sizes are fixed), `cert-err34-c` on an `atoi` of text produced by
  `to_chars`, `bugprone-assignment-in-if-condition` in the Redis redirect loop, and cppcheck `accessMoved` in the
  dispatcher (the handlers are cleared after being moved out on purpose).

## Coverage (6 November 2026)

`tools/coverage.sh` builds with GCC `--coverage` in a container, runs the unit tests and the conformance suite
(all 3 ctest targets pass), and reports per file with gcovr (`$HOME/.cache/split-coverage`). This build has the
Redis mode on, unlike the device profile, so the Redis files count against the totals.

| | Covered |
|---|---|
| Lines (`src/`, without the generated Unicode tables) | 88.7% (8,760 of 9,880) |
| Functions | 95.8% (1,310 of 1,367) |
| Branches | 50.1% (11,130 of 22,237) |

The branch figure is low mostly because every `try`, allocation and exception path counts as a branch; read it as
a pointer to files, not as a score. Files below 80% of lines: `runtime/localhost.cpp` 63% (localhost file
reading and watching), `runtime/pluggable.cpp` 68%, `runtime/consumer.cpp` 73% and `runtime/redis.cpp` 77% (both
Redis modes, which need a Redis server and are not part of the device profile), `runtime/configs.cpp` 73% (the
beta Configs client), `core/json.cpp` 73%, `core/unicode.cpp` 74%, `sdk/try_create.hpp` 51% and `runtime/fork.cpp`
40% (the fork tests do not run under this build). The client-side device path (`runtime/api`, `cache`, `sync`,
`push`, `delivery`, `recorder`, `core/evaluator`, `matcher`, `push`) is between 88% and 99%.

### Device profile, after adding tests (10 November 2026)

`DEVICE=1 tools/coverage.sh` builds with `-DSPLIT_DEVICE_PROFILE=ON` (no Redis). All 3 ctest targets pass.

| | Before tests | After tests |
|---|---|---|
| Lines | 89.2% (8,395 of 9,408) | 90.8% (8,586 of 9,456) |
| Functions | 96.2% | 96.9% |
| Branches | 50.6% | 51.8% |

| File | Before | After |
|---|---|---|
| `runtime/localhost.cpp` | 63% | 96% |
| `runtime/configs.cpp` | 73% | 94% |
| `core/json.cpp` | 73% | 99% |
| `core/unicode.cpp` | 78% | 98% |
| `sdk/try_create.hpp` | 51% | 52% (see below) |
| `runtime/consumer.cpp`, `runtime/pluggable.cpp` | 72%, 68% | unchanged (Redis and wrapper consumer modes) |
| `runtime/fork.cpp` | 40% | unchanged (needs a real `fork`, which the coverage build does not exercise) |

`try_create.hpp` is a template, and gcov counts each instantiation separately. The generic template is now tested
directly for all five outcomes (value, `SdkError` passed on, `bad_alloc`, other exception, non-exception); the
remaining uncovered lines are in instantiations for the other factories.

New tests: `tests/core_json_unicode_test.cpp`, `tests/runtime_localhost_test.cpp`, `tests/runtime_configs_test.cpp`,
`tests/sdk_try_create_test.cpp`. They cover behaviour that already worked, so unlike the Unicode fixes they did not
fail first.

## Differential testing against the Python SDK (10 November 2026)

`tools/differential/run.sh [seeds] [first-seed]` generates random flags, rule-based segments, segments and inputs
(every matcher type, attribute values of every kind, semver and regex edge cases, prerequisites and dependencies),
asks the Python SDK what each case evaluates to (through the conformance suite's own Python executor) and runs the
C++ evaluator over the same cases (`split_conformance`). Any difference is a failed case.

About 520,000 cases (seeds 1 to 300, then 10,000 to 19,999) now match. Two differences were found and fixed, each
with a test that failed before the fix:

- Python's `int()` reads any Unicode decimal digit (category Nd, for example Arabic-Indic or fullwidth digits). The
  C++ parser took ASCII digits only, so `"١٢٣"` was not a number where Python reads 123.
- A semver pre-release part that is `isnumeric()` is read with `int()` in Python. A Unicode decimal digit is
  therefore its value, and a numeric character `int()` cannot read (`²`, a CJK numeral) makes the version invalid.
  C++ rejected every non-ASCII numeric part and treated CJK numerals as text.

### Wider generator, later on 10 November 2026

The generator now also produces dependency and rule-based-segment cycles, regular-expression edge cases (invalid
patterns are checked per definition), NaN and infinite attribute values (carried as `$float` markers), very large
segments and whitelists, long strings, and a robustness pass for definitions the Python SDK itself fails on (the C++
SDK must only survive those). The runner treats two load failures as the same outcome. Partitions now vary: one,
two or three partitions, a single partition smaller than the whole range or of size zero, and sizes that do not add
up to 100.

| Run (seeds) | Cases recorded | Passed | Failed |
|---|---|---|---|
| First wide run | not kept | 355,181 | 24 |
| After the fixes, seeds 1 to 8000 | 472,176 | 473,311 | 0 |
| Varied partitions, seeds 30000 to 30199 | 8,003 | 8,040 | 0 |
| Varied partitions, seeds 40000 to 42999 | 118,613 | 119,063 | 0 |

(The runner counts a few extra pass lines per definition, so "passed" can be slightly above "recorded".) The 24 failures
of the first wide run led to the fix for `\uXXXX` and `\UXXXXXXXX` escapes in `MATCHES_STRING` patterns, which Python, JavaScript
and Rust accept and PCRE2 does not; they are rewritten to `\x{...}` (commit `4e4856b`, test `core_regex_test`).

Kept out of the comparison on purpose, because they are known dialect differences and not bugs: regular expressions
that behave differently in PCRE2 and Python's `re`, matches that exceed the PCRE2 limits (match steps 100,000, depth
10,000, heap 20 MiB), and strings longer than the long-string limit. The generator's `--dialect-differences` option
produces them for inspection.

## Fuzzing the HTTP layer (10 November 2026)

`tests/fuzz/fuzz_http.cpp` has three entry points: URL building, percent-encoding, certificate pinning and the log
scrubbers, checked against invariants; the SSE decoder with every event handed to the event parser; and a real
`HttpClient` (libcurl) talking over loopback to a server that answers with the fuzzer's bytes, as GET, GET by path,
POST and streamed GET. Redirects the response asks for are rewritten to point back at the loopback server.

A 10-minute run: 3,282,188 inputs, no crash, hang or out-of-memory finding. The first 2-minute run stopped on an
invariant of the target itself (it required a scrubbed log line to hold no part of a key made of repeated bytes,
which the mask's own last four characters can re-form); the check was narrowed to a key inside an ordinary log
line. That explanation was not reproduced directly.

## Longer fuzz runs (10 November 2026)

One hour per target, in a container (Clang, AddressSanitizer + UBSan, libFuzzer), several targets at a time
(`JOBS`, see `tools/fuzz.sh`); logs and findings are kept under `~/.cache/split-fuzz-long*/` on the machine that ran them.

| Target | Runs in one hour | Findings |
|---|---|---|
| `fuzz_api_parsers` | 51.3 million | none |
| `fuzz_push` | 91.1 million | none |
| `fuzz_matchers` | 116.3 million, and again 91.2 million after the fixes below | none (see the note on slow units) |
| `fuzz_evaluator` | 46.5 million | none |
| `fuzz_cache` | 12.4 million | none |
| `fuzz_http` | 7.7 million | none |
| `fuzz_definitions` | stopped by a finding, then 5.6 million on the fixed tree | one crash, fixed (below) |

The definitions target found **undefined behaviour** within the hour: a change number written as a float outside the
64-bit range (`{"ff":{"1d":[],"t":2222222222222222222222222}}`) was cast to `int64`. ARM saturates; x86-64 gives
`INT64_MIN`; the C++ standard leaves it undefined. `TruncateToInt64` (`src/core/pycompat.cpp`) now saturates and
returns 0 for NaN, and the localhost reader and the Configs reader use it. Tests: `core_pycompat_test`,
`core_localhost_test`. The input is kept as `tests/fuzz/corpus/definitions/regress_float_change_number_out_of_range`.
This is the kind of bug that would have shown only on a x86-64 device.

Slow units: the second run reported one "slow unit" artifact in each of `fuzz_matchers` and `fuzz_definitions`, both
"186 s" and both at the same minute. Two unrelated targets being slow for the same 186 s points at the host (the
container or the machine stalled while other jobs were running), not at the inputs. Confirmed afterwards: run on their own in the same build, the two inputs take 17 ms and 21 ms. Both artifacts were host stalls, not slow inputs.

What this does not show: fuzzing for hours finds shallow bugs in a small corpus; there is no coverage-guided run of the
TLS layer, the Redis modes or a full SDK instance on a real device.

## Mutation testing (10 November 2026)

`tools/mutation/mutate.py` changes one source file one small way at a time (flip a comparison, swap `&&` and `||`, move
a constant by one, remove a statement) in a private copy of the repository, then runs the tests that belong to that
file (and the conformance suite for the core files). A mutant that no test notices "survived", and points at a
behaviour nothing checks. A sample of up to 50 mutants per file was run.

| Step | Mutants | Killed | Kill rate |
|---|---|---|---|
| First run, 15 core files (`configs.cpp` and `events.cpp` were mapped to the wrong tests and are left out), valid mutants only | 674 | 474 | 70% |
| After the tests below, the same files | 675 | 548 | 81% |

Of the mutants that were in both runs (537), the survivors fell from 178 to 81. Per-file results after the new tests
include `fallback.cpp` 97%, `json.cpp` 97%, `semver.cpp` 96%, `int128.cpp` 94%, `matcher.cpp` 93%, `input.cpp` 93%,
`events.cpp` 93% (62% before), `hash.cpp` 86%. The weakest files left are `localhost.cpp` (53%, the YAML reader,
which the fuzzers and the differential runs cover but unit tests only partly), `model.cpp` (55%, mostly removed
validation calls; not triaged one by one) and `regex.cpp` (67%). Runtime files: `consumer.cpp` 52%,
`pluggable.cpp` 87%, `storage.cpp` 61%, `telemetry.cpp` 48%, `recorder.cpp` 43% with the wider test mapping
(26% with `runtime_recorder_test` alone), `fork.cpp` 14% (only 7 mutants, mapped to `fork_test.cpp` alone; not
investigated further). The samples differ between the first and second run, so file-by-file comparison is
approximate.

Many survivors are equivalent mutants (a `reserve()` size, a nesting depth that only matters beyond a limit, a bound
that PCRE2 enforces anyway) and are not worth a test. Real gaps found and closed with tests:

- `events.cpp` (the SDK_READY, SDK_UPDATE, timeout and from-cache rules) had no direct test: `core_events_test`.
- Boundaries of the numeric rules (`<=` equality), set rules (empty sets, non-string members), the boolean rule
  (whitespace, case, numeric expected value), and the matcher wire checks: `core_attribute_rules_test`.
- Nested rule-based segments with excluded keys, and single partitions that do not cover the range:
  `core_evaluator_test`.
- Murmur3 (32 and 128 bit) and the legacy hash at every tail length and over block boundaries, with the expected
  values taken from the Python SDK's own functions: `core_hash_test`.
- `Int128` against the compiler's 128-bit integer over several hundred values (decimal round trip, comparison, floor to a
  multiple, float conversion, 64-bit limits): `core_int128_test`. No bug was found.
- Impression time truncation before 1970, the Bloom filter, unique-key separators and restore limits, LRU bounds:
  `core_impressions_test`.
- Python `repr` of strings, lists and maps, and JSON conversion: `core_input_test`.
- Fallback treatment name characters and length limits and warning order: `core_fallback_test`.
- Limits of event types, flag sets and properties, semver pre-release order, float formatting, JSON escaping,
  regular-expression back-reference limit: the matching files.

**A real difference found while triaging:** Python's `repr()` of a string escapes every non-printable code point
(`\xad`, `\u200b`, `\u2028`, ...). `ReprStr` escapes only control characters and U+007F to U+00A0. It matters only
when an attribute that is a list or object is turned into text for a string matcher and holds such characters. Not
fixed; a Unicode "printable" table is needed. See `docs/risk-strategy.md`, risk 2.

What mutation testing does not show: it measures whether the tests notice a change, not whether the code is right,
and it ran on a sample.

## Tests added in this round (10 November 2026)

- `tests/runtime_consumer_edge_test.cpp` (consumer mode: retry once and uncertain writes, local cache TTL and size,
  prefetch, flush timeout on destroy, ready callback), the pluggable adapter checks, and the fork generation and
  abandon-after-fork checks in `tests/fork_test.cpp`.
- The unit tests listed under mutation testing above.

## Live service re-check (10 November 2026)

On the final tree (macOS arm64, Release, device profile, staging service, a device key of the form `parity-user-7`;
the SDK key is read from a file outside the repository and never printed):

| Mode | Result |
|---|---|
| `rules` (the attribute, semver, boolean, set, date and whitelist rules against the staging flags) | Ready in about 4 s, 30 result lines, 0 mismatches against the expected treatments, exit 0 |
| `track` | Ready in about 2.4 s; `Flush` delivered everything; streaming came up and periodic fetching stopped |
| `negative` | 7 of 7 pass: empty key and empty device key are error values, a bad key evaluates to `control` and never becomes ready, an unreachable service gives `control` at once and `kTimeout` from the wait, and `Destroy` returns within the limit |

Not repeated: the Linux live run and the one-hour soak (the earlier results above stand), the comparison against the
JavaScript browser SDK, and checking the dashboard for the tracked event and impressions. The log line at destroy
("Flushing queued data on destroy timed out; 1 impressions ... were not sent") appears in the `negative` run with
the service unreachable; its wording and level are one of the open decisions in `docs/risk-strategy.md`, risk 4.

## Outage behaviour against the real staging service (11 November 2026)

`tools/live_check/outage.sh` runs the client-side SDK against the real staging service through a local HTTP proxy
(`outage_proxy.py`) that cuts and restores the network path on a timetable. TLS runs end to end through the proxy, so
the service is never touched and no flag is changed; only the path between the device and the service is. The mode
`live_check outage` evaluates every flag every 250 ms and calls `Track` and `Flush(5 s)` every 15 s, and checks that
no treatment changes, no evaluation is slow (over 200 ms), nothing throws, `Flush` returns in time, `Destroy` returns,
and the SDK is ready and connected at the end. macOS arm64, Release, device profile, staging, device key
`parity-user-7`. The proxy and the SDK clocks are a few seconds apart (the SDK starts after the build step), so times
below are approximate.

Modes of the proxy: `blackhole` (new connections are never answered and open tunnels go silent, as when a link dies
without a reset) and `refuse` (nothing listens, open tunnels are reset).

| Scenario | Timetable | Result |
|---|---|---|
| Warm: ready, then outage | 25 s healthy, 30 s silent link, 30 s refused, then 65 s healthy | 11,141 evaluations: 0 changed, 0 slow (slowest pass over all 19 flags 158 microseconds), no exception. The SDK kept serving the flags it had. After the path came back it went to polling in about 20 s and back to streaming about 5 s later, with no restart. `Destroy` 4.1 s. |
| Cold: link dead at start | 25 s silent, 20 s refused, then 75 s healthy | Before ready, evaluation returned `control` at once (slowest pass 1.4 ms). The SDK became ready by itself about 20 s after the path came back (ready at 64.8 s) and went to streaming 3.5 s later. 4,417 evaluations, 0 wrong, no exception. `Destroy` 3.0 s. |

The first warm run was wrong and was discarded: `outage_proxy.py` waited for the clients to disconnect before moving to the
next mode (`wait_closed`), so the silent phase lasted over two minutes. It did show the finding below.

### Finding: `Flush(timeout)` does not stop at its timeout when the link is silent

With a silent link, `Flush(5 s)` took 22 s in the discarded run and 15.1 s in the corrected run, against the header's
"waiting at most `timeout`". The timeout is the deadline for waiting, but each kind of data (impressions, events,
impression counts, unique keys) is sent in turn and each post can wait for its own low-speed HTTP timeout (5 s here),
so the total is a multiple of the argument. When the connection is refused, `Flush` returns at once (0 ms). The data
that was not sent stays queued and was delivered by the next `Flush` after the path came back (2 s). It matches what
this record already says about `Flush` waiting for a post in flight, but it is a bigger overrun than that note implies,
and a host that calls `Flush(5 s)` before powering off can be held for 15 to 22 s on a dead link. Only a manual
`Flush()` call was affected; the SDK's own periodic delivery runs on its own thread and nobody waits for it.

**Fixed (11 November 2026).** `Flush(timeout)` now sends the four kinds at the same time, each under the caller's
deadline: a request still open at the deadline is cut off (libcurl total timeout set to the time left), and a wait for a
send already in flight on the delivery thread stops at the deadline too. What was cut off stays queued and goes with the
next flush or the periodic delivery. The 5 s connect and read timeouts are unchanged; they still govern the periodic
delivery. A cut-off post the service did receive can be delivered a second time (at-least-once, as before for a
retried batch). Tests: `flush_returns_at_its_deadline_when_the_service_does_not_answer` (a 500 ms flush against a
service that never answers returns in under 1.5 s, and the data is delivered by the next flush),
`flush_sends_the_kinds_at_the_same_time` (two posts answered a second late finish in under 1.8 s, not 2 s), and
`flush_stops_waiting_for_an_in_flight_send_at_its_deadline`. The first two failed before the fix. Full suite: 411
tests, 0 failed, 6 skipped. The thread-sanitizer binary could not be run on this Mac (it crashes at start-up before
any test), so the new concurrency is not yet checked under TSan.

Re-run of the warm scenario after the fix: with the link silent, `Flush(5 s)` returned after **5.0 s** (not delivered,
data kept), and **1 ms** when connections were refused; after the path came back the next flushes delivered (1.3 to
1.7 s). 11,084 evaluations, 0 changed, 0 slow, no exception, 0 flush overruns, `Destroy` 3.1 s. The SDK went back
to streaming by itself.

The healthy `Flush` took 4.6 s on the first call (a cold connection through the proxy to four hosts) and 0.7 to 2 s
afterwards.

What this does not show: only the client-side flavor and a single device key; macOS only (not Linux or a device); outages of a
few minutes, not hours; a partial outage (some hosts reachable, others not) or a slow link; the service's own outage
behaviour (this changes the path, not the service); no check that the events and impressions sent after recovery
reached the dashboard.

## Request timeout: cold starts against staging (11 November 2026)

When this was measured, `connection_timeout` defaulted to 1500 ms and the SDK replaced exactly that value with 5 s for
connect and read. The default is now 5000 ms and nothing is replaced: the public default matches what requests got, and
a 1500 ms set on purpose is used as it is. The reason recorded in the code came from another SDK, so it was measured
here. `live_check evaluate` was started 30 times at each
setting (a new process each time, so new connections; `SPLIT_LIVE_TIMEOUT_MS`), against staging with a client-side key,
macOS arm64, Release, device profile, streaming on, one second between starts. 1,501 ms stands for 1.5 s, because at the
time exactly 1,500 ms was replaced by 5 s. The time is from process start to ready.

| `connection_timeout` | Starts | Not ready | Starts with a timeout or connect error logged | Ready time: median / 90th percentile / slowest |
|---|---|---|---|---|
| 1,501 ms | 30 | 0 | 3 | 1.34 s / 1.80 s / 4.19 s |
| 3,000 ms | 30 | 0 | 0 | 1.38 s / 1.61 s / 1.91 s |
| 5,000 ms | 30 | 0 | 0 | 1.38 s / 1.56 s / 2.57 s |

At 1.5 s, 3 of 30 starts (10%) logged a timeout, and the slowest took 4.2 s to be ready because the first attempt
failed and was retried. At 3 s and 5 s no start failed. All starts became ready. A cold start takes about 1.2 to 1.4 s
here, so 1.5 s leaves almost no margin and 3 s is already safe on this network.

What this does not show: one network (a Mac on an office or home link, with the operating system's DNS cache warm),
one staging region, no packet loss, and not a device. A device on a mobile or congested link can be much slower, so the
default needs the customer's latency figures. The measurements say the 5 s default is generous here, not that it is right
for a device.

## Verification of the changes above (10 November 2026)

| Build | Result |
|---|---|
| macOS arm64, full unit suite and conformance (329 tests) | pass |
| Linux GCC 11, C++20, AddressSanitizer and UBSan | pass (3 of 3) |
| Linux Clang 18, C++17, ThreadSanitizer | pass (2 of 2) |
| Linux GCC 13, C++17, no sanitizer | pass (2 of 2) |

The GCC 11 build caught a compile error the macOS build did not (an ambiguous `Service({...})` brace
initializer in the new Configs runtime test); it was fixed before the runs above.

### After the fuzz, differential, mutation and new unit tests (10 November 2026, later)

| Build | Result |
|---|---|
| macOS arm64, full unit suite (394 tests) and conformance | pass |
| Linux GCC 11.4, C++20, AddressSanitizer and UBSan (`tools/docker-check.sh`, conformance not mounted) | pass (3 of 3) |
| Linux Clang 18, C++17, ThreadSanitizer | pass (2 of 2) |
| `tools/format.sh --check`, `tools/check-code-quality.sh` | pass |

The first GCC 11 attempt failed to compile `core_int128_test.cpp`: `-Wpedantic` rejects the compiler's `__int128` as a
type name. The test now declares it with `__extension__`. As with the earlier case, the macOS build did not catch it.

## Client-side live run: validation, impressions, outage, Linux soak (17 November 2026)

Staging, the client-side key of the `Staging-onboarding` environment, `tools/live_check` modes `validate`, `impressions`,
`multikey` and `outage`. The impressions runs went through `tools/live_check/events_tap.py`, a local tap that forwards
every request to the real events service and prints what it carried (structure only, never the key), so what the
service received is read from the wire and not only from the SDK's listener. Flags were not changed for these runs.

| Area | Result |
|---|---|
| Validation (Rust plan V-1 to V-19, T-2 to T-6) | 61 checks, 0 failed, macOS and Linux. Empty, 251-character and 250-character keys; empty, padded and mixed flag lists; event types of 80 and 81 characters and with `:`; traffic types empty and upper-case; NaN value; string, bool, int, double, null and list properties; 301 properties; properties over 32768 bytes; manager `Split("")`; calls after a client and after a factory `Destroy`. Each invalid call returns the safe value, logs the documented text at the documented level and records no impression. |
| Impressions in DEBUG | 5 calls, 5 impressions on the wire, each `pt` the time of the one before. A flush is accepted by the service. |
| Impressions in OPTIMIZED | 5 calls, the listener hears 5, the wire gets 1 impression and a count of `rc=4`. 100 calls give 1 impression and `rc=99`. |
| Impressions in NONE | The listener hears 5, no impression is posted, a count (`rc=5`) is, and the key is posted to `v1/keys/cs` on the telemetry host. |
| Labels | `default rule`, `whitelisted`, `in segment rsdk_beta_users` match the service's rules. A flag that does not exist records no impression and warns. With `labels_enabled=false` the label is absent in the listener and on the wire. |
| Properties | Carried to the listener and to the wire as a JSON string. |
| Interval | With a 2 s impressions period and no `Flush`, the post reached the service 2.4 s after the call. |
| Bulk size | 12,000 impressions with a bulk size of 5000 are posted as 5000, 5000 and 2000 (checked against a tap that does not forward). |
| `impressionsDisabled` flag | `rsdk_imp_off`: not in the impressions bulk, counted (`rc=3`), and the listener still hears it. |
| Outage, warm and cold | As on 11 November (see above), repeated after today's changes: 11,008 and 4,807 evaluations, 0 changed, 0 slow (slowest pass 520 and 628 microseconds), no exception, no flush overrun. The SDK keeps serving the flags it has, becomes ready by itself in the cold case (58 s, after the path is back), and returns to streaming without a restart. After a silent link it notices the dead stream after the 70 s idle timeout, goes to polling, and streaming comes back when the path does. |
| Linux soak | Ubuntu 24.04 in a container, 10 minutes, 211,508 evaluations of all flags, streaming: resident memory 18,684 kB at 32 s and 18,808 kB at 572 s, 10 threads throughout. |
| Multi-key | 5 keys on one factory with the right treatments and configs, 20 more keys ready in 1.2 s to 1.5 s, one client destroyed without harming the others (macOS and Linux, 28 checks). |

OPTIMIZED counts only the impressions that were deduped (`rc` is the number of calls minus the one sent), as in the
JavaScript SDK, Python and the Dart specification (13.2). The Rust test plan expects `rc` to equal the number of calls
(I-16); that is a Rust difference, not a C++ one.

Findings, fixed:

- A stream stopped by the SDK itself (a key added or dropped, or `Destroy`) logged `Streaming connection rejected with
  status 0` at error level and went through backoff. Fixed in `src/runtime/push.cpp`; test
  `device_streaming_renewing_the_token_for_a_key_logs_no_error` (2 error lines before the fix, none after).
- A membership or flag request that was still out when `Destroy` ran logged `Exception raised while fetching ...` at
  error level. Fixed in `src/client_side/memberships.cpp` and `src/runtime/sync.cpp`; test
  `device_destroy_during_a_membership_fetch_logs_no_error` (1 error line before, none after).
- The message for a call on a destroyed key's client now says that a destroyed client is one way to reach it.

A first Linux soak showed memory growing 8 MB a minute. It was the test tool: `live_check` kept every impression the
listener heard for its checks. It now keeps them only in the `validate` and `impressions` modes; the soak above is the
re-run, and the library was not changed for it.

Not covered by this round: a server-side key (so no server-side flavor on staging), the Python and Dart parity grid against
staging (the Python SDK needs a server-side key), proxy authentication and TLS inspection, a partial outage (some hosts
reachable, others not), and real devices.

## Client-side live run, part 2: parity, flag sets, events, network, many keys (17 November 2026)

Same staging environment and tools as the section above (`parity`, `flagsets`, `events`, `network`, `soakkeys`, with
`tools/live_check/events_tap.py` and `tools/live_check/auth_proxy.py`). Linux runs are Ubuntu 24.04 in a container
(OpenSSL libcurl); macOS uses the system libcurl (Secure Transport).

| Area | Result |
|---|---|
| Parity with the Dart SDK | 200 keys x 6 attribute sets x 19 flags = 22,800 evaluations through the C++ SDK and through the Dart SDK (`dart:stable`, same staging data): 0 differences in treatment, config, label and change number. |
| Flag sets | 21 checks, 0 failed: sets `backend` and `frontend`, a padded, an invalid and a duplicate name in the filter, flags outside the filter are `control`, and `Manager` lists only the filtered flags. |
| Events | Interval flush, flush on `Destroy`, event queue full (`eD=50` in the usage metrics) and impression queue full (`iDr=4000`) behave as specified. |
| Proxy authentication | Basic and Bearer work. Wrong or missing credentials: never ready, evaluation does not block, `Destroy` returns in 5 s. |
| Public-key pinning | A pin that matches the SDK host: ready. A wrong pin: refused (`SSL public key does not match pinned public key`), not ready, evaluation returns control. macOS and Linux. |
| Custom CA bundle | Linux: only an unrelated CA trusted gives "unable to get local issuer certificate" and the SDK stays not ready; the system bundle as the custom CA gives ready. macOS (Secure Transport): refused with a configuration error. See the finding below. |
| Events and telemetry hosts down | Refused connections and a server that accepts and never answers: the SDK stays ready, evaluation is never blocked (20 to 97 microseconds), `Flush(3 s)` returns in 1 ms and 3.0 s, `Destroy` in 5.0 s and 6.5 s. |

Findings, fixed:

- **A custom CA bundle did not replace the default trust.** libcurl keeps its compiled-in CA file and directory when only
  an in-memory bundle is set, so with `tls.ca_pem` set to an unrelated CA the SDK still connected to staging (Linux and
  macOS). Fixed in `src/runtime/http.cpp`: the defaults are cleared first. The Secure Transport backend ignores an
  in-memory bundle, so it is refused with a configuration error instead of silently trusting the system store. The Linux
  behaviour is covered by the live check only (the unit tests have no HTTPS server); the refusal has the unit test
  `http_custom_ca_is_refused_where_the_backend_would_ignore_it`.
- **`Flush` chased data queued while it ran.** With constant evaluation the queue never emptied, so `Flush` (and the
  flush inside destroying one client) ran to the full timeout, cut the last request off and logged a delivery error on a
  healthy network. Fixed in `src/runtime/delivery.cpp`: a flush sends what was queued when it started. Test
  `flush_does_not_chase_data_queued_while_it_runs` (failed before the fix).

Many keys over time: `live_check soakkeys` holds 50 keys on one factory, evaluates them from four threads, tracks one event
per key every 10 s and, in the churn run, destroys the oldest key's client and adds a new key every 20 s (which renews
the streaming token). Linux, Ubuntu 24.04 in a container, both runs against staging with streaming on.

| Run | Length | Evaluations | Control | Slow (over 50 ms) | Keys not ready | Threads | Resident memory |
|---|---|---|---|---|---|---|---|
| With churn (180 keys added and dropped) | 1 hour | 1,322,704 | 1,368 | 6 | 3 | 14 | 27 MB at 1 min, 29 MB at 5 min, 35 MB at 20 min, 46 MB at 30 min, 52 MB at 60 min |
| Without churn | 50 minutes | 907,630 | 0 | 9 | 0 | 13 | 26 MB at 5 min, 30 MB at 30 min, 32 MB at 50 min |

Both runs are marked FAIL by the tool because its checks are strict (no control, no slow evaluation, no key not ready).
What they showed:

- Evaluation stayed fast and threads did not grow. The slow evaluations (6 and 9 in over a million) were not explained;
  the containers shared the machine with builds and the other run, and each is a single call over 50 ms.
- The 1,368 control answers and the 3 keys not ready come from one event: about 32 minutes in, the container's network
  dropped for about 2 minutes (timeouts, and one TLS handshake failure on a default-trust connection). The SDK
  recovered on its own and went back to streaming; three keys added during the drop did not become ready within 30 s,
  and evaluations for them returned control until they did. No evaluation after that returned control.
- **Open: resident memory grows slowly in both runs.** Without churn it rose about 6 MB in 50 minutes, in steps with long
  flat stretches (about 0.1 MB a minute, slowing). With churn it rose about 25 MB in an hour (about 0.4 MB a minute
  before the network drop, and a 9 MB step during it), which is roughly 100 kB per key added and dropped. It is not
  known whether this is retained data, allocator fragmentation or a bounded cache filling. A longer run under a heap
  profiler is needed before the SDK is called leak-free over days. The impression queue also reported being full about
  every 28 s (1 impression dropped each time): the soak evaluates 300 times a second against a default queue of 10,000
  and a 30 s period, which is more than a device does.

## Not covered yet

- The customer's x86-64 hardware and toolchain. x86-64 itself is covered: see "Hosted CI on Harness (17 November 2026)" below.
- Automatic CI runs: `cpp_client_ci` has no pull request trigger and no nightly schedule.
- Soak runs of many hours (no completed Harness soak yet), outage or reconnect behaviour over hours, and any real device. The live service has been checked only as described above. Outage behaviour is covered against the mock service and, for outages of a few minutes, against staging through a proxy that cuts the path (see the section above); a partial outage, a slow link and the Linux flavor are not.
- Fuzzing the Redis modes, and fuzzing for a day or more (each target has had up to one hour). Behaviour when memory runs out is an OOM kill, see the memory section.
- Python `repr()` of non-printable code points above U+00A0 (found by mutation testing, not fixed).
- Mutation survivors left in `localhost.cpp`, `model.cpp`, the consumer and recorder runtime files (see the mutation section).

## Host safety tests

`tests/host_safety_test.cpp` checks that the application is never hurt by the SDK (localhost mode, no network):
hostile keys, flag names, attributes and properties (empty, NUL bytes, invalid UTF-8, 1 MB strings, NaN and
infinity, 20,000-name lists) never throw out of any evaluation or track call; every public method is safe after
`Destroy()`; a throwing impression listener, event handler and logger do not escape or stop the SDK; `Destroy()`
returns within 5 s while eight threads evaluate, and when eight threads call it at once.

The same checks run against `client_side::SplitFactory` and its client (loopback mock service): hostile input to every treatment and
track call (never throws, and the client still evaluates correctly afterwards), every method after `Destroy()`,
throwing impression listener, event handler and logger, `Destroy()` within 5 s while eight threads evaluate, track and
flush, and a service that refuses every connection (evaluation returns control, `IsReady()` stays false,
`BlockUntilReady` throws `SdkError(kTimeout)`, `Destroy()` returns promptly; `WaitUntilReady` no longer exists).

Not covered by these tests: a server that hangs mid-response (covered separately in `tests/runtime_outage_test.cpp`),
`std::bad_alloc` (see the memory section: on Linux this is usually an OOM kill), and the constructors and
`BlockUntilReady`, which throw `SdkError` by design (`TryCreate` is the non-throwing way to create).

The macOS AddressSanitizer binary hangs inside ASan's own startup on this host (before any SDK code runs), so
sanitizer results come from the Linux containers only.

## x86-64 under Rosetta (11 November 2026)

Until now every run was arm64 (macOS and arm64 Linux containers). amd64 containers ran through Rosetta 2 on the Apple
M4 (Colima, `--vm-type vz --vz-rosetta`); QEMU user-mode emulation was tried first and was unusable (the compiler crashed
at random and a test run hung). Rosetta runs real x86-64 instructions, so x86-64 behaviour such as float-to-integer
conversion is exercised, but it is a translation layer and not hardware, and it cannot run ThreadSanitizer.

| Compiler | C++ | Sanitizer | Result |
|---|---|---|---|
| GCC 11.4, Ubuntu 22.04 | 20 | none, `-Werror` | all tests pass (124 s) |
| GCC 11.4, Ubuntu 22.04 | 20 | ASan + UBSan, `-Werror` | all 3 ctest targets pass, no sanitizer report |
| Clang 18.1.3, Ubuntu 24.04 | 17 | ASan + UBSan, `-Werror` | all 3 ctest targets pass, no sanitizer report (after the fix below) |

Finding: the Clang build failed with `-Werror` on the new `Flush` deadline code (`try_lock_until` result ignored, marked
nodiscard in libstdc++). The Apple Clang build on the Mac did not flag it. Fixed by discarding the result explicitly.

Superseded on 17 November 2026: ThreadSanitizer, GCC 13 and C++17 on x86-64 now run on native x86-64 CI runners (next
section). Not covered by either: the customer's own x86-64 hardware. `tools/x86-check.sh` runs the whole matrix on any
native machine.

## Hosted CI on Harness (17 November 2026)

Pipeline `cpp_client_ci` (project `Harness_Split`) runs on Harness Cloud VMs: Linux `Amd64` (x86-64 CPUs in virtual
machines, not emulated), Linux `Arm64`, and macOS arm64. The runner CPU model is not recorded in the logs. Both runs
below passed, using the cpp known-difference entry for the negated missing-attribute case in the conformance suite
(rust-client commit `200b92b`, not yet merged to its main branch).

| Run | Profile | What ran | Result |
|---|---|---|---|
| #10 | default (`pr`) | quality; Linux debug matrix (Ubuntu 22.04 and 24.04, GCC and Clang, none and ASan + UBSan); Clang with libc++; OpenFeature; 4 installed-package jobs; device size; TSan on amd64 and arm64 | success |
| #11 | full (`nightly`, with the arm64, macOS and Dart-fixtures inputs switched on; whether the Dart-fixtures step ran has not been checked in the log) | everything in #10 plus the nightly matrices on amd64 and arm64, and macOS arm64 Debug and Release | success |

Before these passed, run #9 failed for two reasons that were in the pipeline and the suite, not the SDK: the package
job built `split_sdk` (an INTERFACE target that builds nothing) instead of the three libraries, and `split_conformance`
failed the negated missing-attribute case (the C++ SDK follows Dart and Java there, the suite follows Python and Rust).

Run #12 (default profile, 18 November 2026, after adding the `redis_consumer` stage) also passed in 8 m 26 s. The new
stage builds with `SPLIT_REDIS=ON` and `SPLIT_REDIS_TLS=ON`, starts the single-node, sentinel, cluster and TLS fixtures
with `tools/redis-fixtures.sh`, runs `split_tests redis` and fails on a skipped fixture test (2 m 49 s). The same script and
tests also passed in an Ubuntu 24.04 arm64 container (15 tests, none skipped).

Soak: `cpp_client_soak` run #3 (default inputs: 1,800 s, 50 keys, key churn) completed successfully in 35 m 42 s on a
Harness Cloud Linux amd64 VM. Its resource numbers are in the run log (`summary.md`, `samples.csv`); the API used here
returns only the status, and artifacts upload is not set up.

Heap profile (heaptrack, Linux arm64 container, 1,476 s, 50 keys, key churn, live staging): 429,305 evaluations, 0 control,
0 slow, 0 keys not ready; 58,008,146 allocations; peak live heap 10.07 MB; 118.97 KB still allocated at exit against
109.73 KB for the same binary exiting right after start-up. No heap growth was found. The resident-memory growth seen
in earlier soaks is not retained heap.

Allocator test (Linux arm64 containers, two runs of 1,500 s with 50 keys and key churn, live staging, the same build):

| | default glibc | `MALLOC_ARENA_MAX=2` |
|---|---|---|
| Evaluations / control | 544,559 / 0 | 545,338 / 0 |
| Slow evaluations | 0 | 1 (host was busy with builds; not checked) |
| RSS first / last / max | 32.2 / 43.8 / 45.6 MB | 27.6 / 31.2 / 31.4 MB |
| RSS slope after warm-up | 33.0 MB/h | 6.6 MB/h |
| Thread / descriptor growth | 0 / 2 | 0 / 0 |

Limiting arenas cut the growth to about a fifth, so the allocator explanation is supported, but it is one run of each
and 25 minutes long; a longer run is still needed before saying memory is flat over days. The second run is marked
FAIL by the soak script only because of its one slow evaluation.

Still not in CI: Windows, and any trigger (runs start only when someone starts them).
