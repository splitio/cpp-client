# Open questions

Decisions that are not made yet. Each entry says what is open, what we know, and what it blocks. Remove an
entry when it is decided and record the decision where it belongs (header comment, README or
`ARCHITECTURE.md`).

## 1. Should creating a factory be able to fail without throwing?

Raised 3 November 2026 during the host-protection audit. Status: **decided 5 November 2026: keep the throwing
constructors and add `TryCreate`; extended with the Dart-style `Create` when the API was aligned with Dart (FME-21869).
Still open for Comcast: do they build with exceptions? See [`docs/comcast-questions.md`](comcast-questions.md).**

### Decided and built

The constructors still throw `SdkError`. Beside them there is a non-throwing path that returns the factory or the
error and never throws:

- `server_side::SplitFactory::TryCreate(sdk_key, config)`
- `client_side::SplitFactory::TryCreate(sdk_key, key, config)`
- `server_side::SplitFactory::Create(sdk_key, config)` and `client_side::SplitFactory::Create(sdk_key, key, config)`: never throw; log the error and return a factory that does nothing, like the Dart SDK

The `TryCreate` functions return `CreateResult<T>` (`include/split/types.hpp`): `value` (an `std::optional<T>`) or `error` (an
`std::optional<SdkError>`), with `ok()` and `explicit operator bool`. Whatever the constructor throws comes back as the
error with the same kind; anything that is not an `SdkError` (including `std::bad_alloc` and non-standard exceptions)
becomes `kStart`. The conversion is one function, `detail::TryCreate` in `src/sdk/try_create.hpp`, so the constructor
and `TryCreate` cannot drift apart.

What it does and does not give a host built with `-fno-exceptions`: the public headers compile with
`-fno-exceptions`, and a program built that way links against the library and gets bad keys back as values (checked on
5 November with GCC 11, C++17 and C++20). The library itself is still built with exceptions, because the internals use
them, and the server-side `BlockUntilReady` still throws `SdkError(kTimeout)`. There is no non-throwing blocking wait (no
other SDK has one; `WaitUntilReady` was removed on 20 November 2026) and the client side has no blocking wait at
all, so such a host polls `IsReady()` or `status()`, or waits for `kSdkReady` from an event handler.

**Still to ask Comcast:** is the application built with exceptions enabled, and do they compile the SDK themselves? The draft questions are in [`docs/comcast-questions.md`](comcast-questions.md).

### What the other SDKs do

Read from their source on 5 November 2026.

| SDK | Setup failure | Not-ready timeout |
| --- | --- | --- |
| Go | `NewSplitFactory` returns `(nil, error)` and logs it | `BlockUntilReady` returns an error |
| Rust | `build()` and `new()` return `Result<SplitFactory, SdkError>` | `block_until_ready` returns `Err(Timeout)` |
| Java | `build()` declares checked `IOException` and `URISyntaxException`. An empty or null key is only logged (a null key then fails with a `NullPointerException`). | `blockUntilReady()` throws `TimeoutException` |
| Python | `get_factory` does not validate the key; only a failed pluggable-storage check raises a plain `Exception` | `block_until_ready` raises `TimeoutException` |
| Dart | Returns a no-op factory and logs an error (spec section 8); never throws | `whenReady` never fires for it; `whenTimeout` fires after `readyTimeout` |

Most SDKs make the failure visible to the caller: Go and Rust as a value, Java and Python by throwing. Only Dart
makes creation succeed silently. That is why option 3 below was first not taken as the only behavior; it was added
later as `Create` (with the Dart alignment), next to the constructors and `TryCreate`, which still report the error.

### Options considered

1. **Keep as is.** Throw `SdkError`. Taken, for the constructors.
2. **Add a non-throwing creation path** next to the constructors. Taken (`TryCreate`). Additive, so existing code keeps
   compiling.
3. **Return a no-op factory on failure,** as Dart does. Not taken as the only behavior (5 November 2026): it hides the
   error on a device nobody watches, and no server-side SDK does it. Taken later as the separate `Create` function
   (it logs the error), so an application that must start whatever the SDK does can use it, and one that wants the
   reason uses the constructor or `TryCreate`.

### What it blocks

- The public API review before release now includes `Create`, `TryCreate` and `CreateResult`.
- The Comcast integration design, if their build disables exceptions. Which creation path they use is asked in [`docs/comcast-questions.md`](comcast-questions.md).

## 2. Remote (thin) evaluation: build it, and how does a user switch to it?

Raised 4 November 2026. Status: **missing piece, not started; the placeholder question below needs a decision
from the owner.**

### What is missing

Only local evaluation exists. `EvaluationMode` has one value, `kLocal`, and it is the default and the only
choice. Remote evaluation (the thin SDKs) is not built: there is no remote evaluator, no JWT authentication, no
per-target result cache and no mock Remote Evaluator. The full list is in `ARCHITECTURE.md`, "Remote
evaluation"; the difference from the Harness client SDKs is row 5 of `docs/client-side-parity.md`.

### Decided: only the cloud Remote Evaluator

The Confluence page "C++ client SDK: approaches, trade-offs and estimate" lists a second thin-client option,
a client for the self-hosted Split Evaluator (Approach 3). **That option is discarded** (decided 4 November
2026), so it is not designed for or built. If remote evaluation is ever built, it is the cloud Remote Evaluator
(Approach 2) only, which is the contract described in `ARCHITECTURE.md`. This also means `kRemote` would be a
single mode and needs no sub-option for a second backend.

### What is ready

- `core::Evaluator` is an interface and `core::LocalEvaluator` is the only implementation.
- `MakeEvaluator` in `src/sdk/evaluation_mode.hpp` is the one place that maps a mode to an implementation.
- `RolloutPlanSource` (`kFmeCloud`, `kLocalFile`, `kSharedStore`) is a separate question that only applies to
  local evaluation. It is inferred from the SDK key and the config, so a device with a normal key uses
  `kFmeCloud`. Nothing logs or reports the chosen source at run time.

### How a user would switch

Remote evaluation cannot be inferred from the arguments, because the same SDK key and cloud work either way.
It needs one explicit public option, defaulting to local, for example `Config::evaluation_mode`. Adding it
changes the public API, so it needs the review in `CONTRIBUTING.md`. It would also need these changes:

- `Inner::Start` must not start the rule sync in remote mode, or the device still holds every rule in memory.
- Readiness means "the evaluator is reachable", not "rules downloaded".
- Combining remote mode with `kLocalFile` or `kSharedStore` is rejected with an `SdkError`.
- Network failure and latency need a defined result, such as the fallback treatment or control.

### Decision needed

Whether to add `kRemote` before it is implemented. The recommendation is **no**: an enumerator that nothing
implements is dead code, and a public option for it is API to keep. Add `kRemote`, the option and the startup
change together, when the remote evaluator is built. The alternative is a placeholder that creation rejects
with an `SdkError`, marked experimental.

### What it blocks

Nothing today. The default device path is local evaluation with `kFmeCloud`. It matters only if Comcast does not
want rules on the device, or has a memory budget the downloaded rules cannot fit. Both are open customer
questions. The contract in `ARCHITECTURE.md` was read from the public `javascript-thin-client` source and needs
confirmation from the Harness team before anything is built on it.

## 3. How long may a device stay not ready after a failed first sync?

Raised 4 November 2026 by `tests/runtime_outage_test.cpp`. Status: **applied 5 November 2026 as a default, still open
for Comcast's answer** (option 2 below, client-side flavor only).

### Applied

The client-side flavor now waits at most 60 s between first-sync attempts, and each wait is randomized between half
and all of its value (`Flavor::InitialSyncRetryPolicy`, `Backoff` jitter). The sequence is about 2, 4, 8, 16, 32 s,
then 30-60 s. The server-side flavor is unchanged (2 s up to 600 s). What the other SDKs do, read from their source on
5 November: Go 2 s to 10 min (same as the old value, and Rust); Java capped at 10 s; Python base 10 s capped at 30 s
(flags); Dart client-side makes one attempt and then recovers on the next poll (60 s). The 600 s cap was the outlier.
Whether devices should retry faster still depends on Comcast's boot behaviour and on how many devices start together,
which is not known. It is not a `Config` field (option 3) until a customer needs it.

### What happened before

When the first synchronization fails (no network at boot, a captive portal, a 5xx, a damaged response), `SyncAll`
retries with a doubling wait: 2 s, 4 s, 8 s and so on up to 600 s (`SyncTimings::sync_all_base` and `sync_all_max` in
`src/runtime/sync.hpp`). The attempts happen at about 0, 2, 6, 14, 30, 62, 126, 254, 510 and 1,022 seconds, then every
10 minutes. These are the Go server SDK's values.

For a server this is sensible. For a set-top box that boots without a network it means the device can stay not
ready for minutes after the network comes back: if it returns at 255 s, the next attempt is at 510 s. Until then every
evaluation returns `control` (or the configured fallback). With `Config::device_cache` and a cache from an earlier run,
the device evaluates from that data and reports `ready_from_cache`, so the effect is limited to devices with no cache,
for example on first boot.

The outage tests show the rest is sound: after ready, polling keeps the flags it has during an outage and recovers in
the next poll; a hung or damaged response never crashes the SDK, blocks evaluation or `Destroy()`, or makes it ready.

### Options

1. **Keep it.** It matches the Go SDK and spares the service from many devices retrying at once.
2. **Cap the device wait** at the poll interval (30 s today) or 60 s, with jitter so a fleet that reboots together does
   not retry in step. Recovery then takes at most about one cap after the network returns.
3. **Make the cap a `Config` field.** A public API change, so it needs the review in `CONTRIBUTING.md`.

My recommendation (not decided): option 2 for the client-side flavor only, with jitter, then option 3 only if a
customer needs to tune it. It changes behaviour, so it should land with its own test and the polling default decision
(row 1 of `docs/client-side-parity.md`).

### What it blocks

Nothing yet. It matters for devices that boot before the network is up, which is common. Ask Comcast how their
boxes behave at boot and whether first boot without a cache is a real case.

## 4. How much memory may the first sync use?

Raised 5 November 2026 by the heap and memory-limit runs in `docs/qualification-results.md`. Status: **open, needs
Comcast's flag count and memory budget.**

### What happens today

Once synced, the SDK holds about 3.5 kB per flag live (17.7 MB at 5,000 flags). During the first sync it peaks at about
16 times the size of the response (111 MB for a 7.0 MB response), because the whole response is parsed into a JSON tree
before the flags are built; the tree alone is about 47 MB. With a memory limit below the peak, the kernel kills the
whole process (exit 137), which the SDK cannot prevent or catch: 5,000 flags die at 96 MB, 1,000 flags at 24 MB.
glibc then keeps the freed memory, so resident size stays near the peak until something trims it.

### Options

1. **Document it.** Tell customers to budget about 20 kB per flag for the first sync and about 4 kB afterwards. No code
   change. Fine if the budget is generous or the flag count is small.
2. **Lower the peak by parsing flags one at a time** (a streaming parser for `splitChanges`), so the full tree never
   exists. The peak would be about the response plus the stored flags: roughly 25 to 30 MB at 5,000 flags (an estimate,
   not measured). It changes `ParseSplitChanges` only, and the conformance suite and the sync tests cover its output.
3. **Call `malloc_trim` after a sync.** Lowers resident size afterwards, not the peak, and trims the host's heap too, so
   not without agreement.
4. **Fetch in pages**, if the service supports a `limit`. Unknown; not checked against the live service.

My recommendation (not decided): option 1 now, and option 2 if Comcast's budget is under about 100 MB with thousands of
flags, since the peak decides whether the process survives.

### What it blocks

- Calling the device footprint qualified (row 7 and row 11 of the plan), and the budget answer for Comcast.
- It does not block anything else.
