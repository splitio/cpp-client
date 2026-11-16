# C++ SDK: deep code walkthrough

Repo: `cpp-client`. Paths are relative to the repo root.

## 0. The big picture

One library serves two products: a server-side SDK and a client-side (device) SDK. They share one runtime. They differ only through a small injected strategy object, the `Flavor`.

Layers and libraries. Dependencies point downward only, and `tools/check-code-quality.sh` enforces this. The three
lower layers are the library `split_commons`; each product is a library of its own on top of it, like the Dart
packages `splitio_commons`, `splitio_server_side` and `splitio_client_side`.

```
include/split/*.hpp      public API (server_side::SplitFactory, client_side::SplitFactory, SplitClient, Config, Key ...)
src/openfeature          optional OpenFeature provider (links split_commons only; takes a server_side or client_side factory through `EvaluationTarget`)
src/server_side          split_server_side: localhost, consumer (Redis, storage wrapper), segment definitions,
                         the server flavor and edition, the Configs client
src/client_side          split_client_side: memberships per key, key registry, persistent cache, the client flavor
                         and edition
------------------------ the two products do not include each other, and nothing below includes them
src/sdk                  split_commons: glue (Inner, Dispatcher, config sanitizing, public class bodies) and the
                         Edition interface the products implement
src/runtime              split_commons: everything with I/O or threads: HTTP, sync, streaming, recorder; the Flavor,
                         SnapshotCache and LocalBackend interfaces the products implement
src/core                 split_commons: pure logic: parse flags, evaluate, hash, validate, impressions strategy
```

The commons never name a product. Three interfaces carry the differences: `runtime::Flavor` (how keys, polling, the
recorder and the segment feed differ), `runtime::LocalBackend` (localhost and consumer mode, server-side only) and
`detail::Edition` (the SDK version, product-only configuration, and the factory of the backends). Each product
implements them and passes its `Edition` to `Inner::Create`. A program that links one product therefore carries none
of the other (checked by the `split_link_*` tests).

`core` has no threads, files, network or runtime/sdk includes. That makes it deterministic and testable against the conformance corpus (310,777 cases).

## 1. Creating the SDK (`server_side::SplitFactory` and `client_side::SplitFactory`)

There are two entry points that share one handle type, `split::Factory` (`include/split/factory.hpp`):

```cpp
// server-side (include <split/server_side.hpp>): any key, passed on every call
auto factory = split::server_side::SplitFactory::Create("YOUR_SDK_KEY", config);

// client-side (include <split/client_side.hpp>): a first key at creation, more through factory.client(key)
auto factory = split::client_side::SplitFactory::Create(client_side_sdk_key, "device-1", config);
```

Both constructors (`src/sdk/server_side.cpp`, `src/sdk/client_side.cpp`) call `detail::Inner::Create(sdk_key, config, device_key)` (`src/sdk/inner.cpp`). The client-side one passes the first key it was given (called the device key inside the runtime); the server-side one passes `nullopt`. `TryCreate` wraps the constructor with `detail::TryCreate` (`src/sdk/try_create.hpp`), and `Create` calls `TryCreate` and, on error, logs it and returns a NoOp factory (`Inner::CreateNoOp`). That is the only thing that selects the flavor. There is no source argument: where the rollout plan comes from is worked out from the SDK key and the config (step 1 below). `Factory` (in split_commons) holds the shared lifecycle methods (`manager()`, `BlockUntilReady`, `Destroy`, `status`, consent); each product's `SplitFactory` adds its own `client()` (the key-per-call `server_side::SplitClient`, or the key-bound `client_side::SplitClient`). Code that does not care which flavor it has, such as the OpenFeature provider, takes an `EvaluationTarget` that each product header builds with `MakeEvaluationTarget`.

The constructor does not wait for readiness. It validates, starts background threads and returns. Waiting is a separate blocking call, `WaitUntilReady(timeout)` (or `BlockUntilReady`, which throws on timeout).

`Inner::create`, in order:
1. `ChooseRolloutPlanSource`: one of three rollout plan sources (`kFmeCloud`, `kLocalFile`, `kSharedStore`; standalone, localhost and consumer mode in the other SDKs), picked once. All three evaluate locally.
   - `Standalone`: `runtime::Runtime`. Talks to the Split servers.
   - `Localhost`: the SDK key is `"localhost"`. Uses `runtime::Localhost`, which reads a flags file.
   - `Consumer`: `Config::redis` or `Config::storage_wrapper` is set. Uses `runtime::Consumer`, which reads from an external store.
2. `ValidateConfig`, then `sanitize` (`src/sdk/config.cpp`).
   - `ValidateConfig` throws `SdkError` for an invalid SDK key, for both Redis and a storage wrapper set together, and (client-side only) for the `localhost` key, Redis, a storage wrapper, an invalid device key, or a zero `device_max_response_bytes`.
   - `sanitize` turns the public `Config` into a `RuntimeConfig`: it clamps rates, copies network and recording settings, applies the flag-set filter, and picks the flavor.
   - If `Inner::create` was given a device key (only `client_side::SplitFactory` does), the flavor is `ClientSideFlavor`. Otherwise it is `ServerSideFlavor`.
3. Builds the `core::Evaluator`, the `ClientOptions`, registers the factory, and builds the `Dispatcher` (the events thread).
4. Starts the chosen source (`StartFromFmeCloud`, `StartFromLocalFile` or `StartFromSharedStore`). On any failure it calls `Destroy()` and rethrows as an `SdkError`.

`Inner` is shared (`shared_ptr`) by the factory, `SplitClient` and `SplitManager`. They are thin handles over it.

## 2. Startup of the standalone runtime (`Runtime::start`, `src/runtime/runtime.cpp`)

1. Build the `HttpClient` (libcurl, `src/runtime/http.cpp`).
2. Build the `InMemoryStorage`, the `SplitsApi` and the `SyncContext` (`src/runtime/sync.cpp`).
3. Ask the flavor for a segment feed: `flavor->MakeSegmentFeed(...)`.
   - Server side: `SegmentDefinitions`. It downloads the members of each referenced segment.
   - Client side: `ClientMemberships`. It fetches the memberships of each served key (the first key with the initial sync; keys added with `factory.client(key)` on their own threads), never segment definitions.
4. Build `Recorder`, `Senders` and `DataSync`.
5. Optional disk cache: `DeviceCache` is created only if the flavor gives a non-empty `CacheIdentity()` and the cache is configured. `LoadCache()` then seeds the storage from disk and fires "ready from cache".
6. Start two threads:
   - `sync_thread_` runs `RunSync`.
   - `delivery_thread_` runs `DataSync::RunPeriodic`.

`RunSync`:
- `SyncAll(retry)` loops with `Backoff` until the first sync succeeds. It runs `SynchronizeSplits`, then `segment_feed_->SynchronizeInitial()`, then fires `on_synced_` once.
- `MarkReady()` sets health to ready, records the ready time, calls `data_->StartConfig()` (which schedules the init-config post), and calls the ready callback. That callback goes to the Dispatcher and becomes the `kSdkReady` event.
- If streaming is enabled, `RunStreaming` takes over. If streaming is off or fails, it falls back to `Poll()`.

`Runtime::Stop()` requests stop, aborts any in-flight sync, joins the threads, saves the cache, and flushes with a watchdog deadline.

## 3. Syncing flags (`SyncContext`)

- `FetchFlagsUntil(till)` pages `/splitChanges`. It takes a `FlagLock` so only one flag sync runs at a time.
  - `SplitsApi::fetch` (`src/runtime/api.cpp`) sends `s=<spec version>`, `since`, `rbSince` and optional `sets`/`till`. It also handles the spec fallback: if a proxy replies 400, it switches to spec 1.1 and re-fetches. After 24 hours it tries the new spec again.
  - HTTP 414 becomes `SyncError::Kind::kUriTooLong`. That happens when the flag-set filter is too long for the URL.
  - Pages are parsed by `core` (`Flag::FromJson`, `CompileMatcher`). Rule-based segments are applied first, then flags.
  - Pages are mirrored into the persistent cache if one exists.
  - `FlagsUpdated` and `RuleBasedSegmentsUpdated` events are emitted after the lock is released, so listeners never run under the lock.
- `SynchronizeFlags` makes a normal attempt, then a CDN-bypass attempt (`Cache-Control: no-cache` plus `till`), because CDNs may serve stale data.
- `KillLocally` handles a kill notification from streaming. It queues the kill and the lock holder applies it on release, so an in-flight sync cannot overwrite it.

Storage (`src/runtime/storage.hpp/.cpp`):
- `InMemoryStorage` is copy-on-write. A writer copies the current `Snapshot`, edits the copy, then swaps the pointer under a small mutex.
- Readers hold an immutable `shared_ptr<const Snapshot>`. A reader never blocks on a writer and never sees a half-applied update.
- Change numbers never move backward (`Stale()`), except `till == -1` and `clear`, which are always applied.
- `Snapshot` implements `core::ClientData`, which is how `core` reads flags without knowing about storage.
- In client-side mode, `SegmentContains` answers from the device memberships, and throws if asked about a key with no memberships stored. `Inner` only evaluates keys that are served and ready, so the throw is a safety net: the evaluator would turn it into the `exception` label.

## 4. The two flavors, side by side

| Concern | Server side | Client side |
|---|---|---|
| Entry point | `server_side::SplitFactory` | `client_side::SplitFactory` |
| Who it serves | any key | the keys it was asked for (`factory.client(key)`), each ready on its own |
| Segments | `/segmentChanges` per segment, worker pool | `/memberships/{key}` |
| Streaming auth | plain | adds the user key query |
| Streaming channels | status, flags, segments | status, flags, memberships |
| Unique keys path | server path | client-side path (`ClientUniqueKeys`, keys grouped by key) |
| Host reporting | yes | no |
| Disk cache | none | yes (`CacheIdentity` set) |
| Recording limits | server defaults | tighter, bounded by size |

The interface is `src/runtime/flavor.hpp`; the two implementations are `src/server_side/flavor.cpp` and `src/client_side/flavor.cpp`. The rule in `CONTRIBUTING.md` is that shared runtime code never tests `device_key`; it asks the flavor.

## 5. Evaluating a flag (the hot path)

Call: `SplitClient::GetTreatment(key, flag, attributes, options)`.

1. `SplitClient` (`src/server_side/client.cpp`; for a client-side factory `client_side::SplitClient` in `src/client_side/`, which supplies its bound key) calls `Inner::treatment`.
2. `Inner::evaluate<>` (`src/sdk/inner.cpp`):
   - checks `AcceptsKey`. A client-side factory rejects (logs, returns control, records nothing) a key it does not serve: a `client_side::SplitClient` is bound to a served key, so this is a safety net inside the runtime.
   - gets the state of that key (not ready, ready, destroyed; `Inner::StateFor`, per key on a client-side factory) and a storage snapshot.
   - builds a short-lived `core::Client` over that snapshot.
   - calls `core::Client::GetTreatmentDetails`.
   - on any exception returns the fallback treatment (`control`).
3. `core::Client::GetTreatmentDetails` (`src/core/client.cpp`):
   - If the SDK is destroyed, it logs an error and returns control. If not ready, it logs a warning and continues, but `Evaluate()` then returns `control` with label `not ready`.
   - Validates the key, flag name, attributes and properties. Failures return control with `EvaluationError::kInvalidInput`.
   - Warns if the flag is unknown.
   - Calls `Evaluator::evaluate`.
   - Builds an impression with `MakeImpression()`. It skips impressions for `definition not found`, strips the label if labels are disabled, and carries the `impressions_disabled` flag.
   - Returns an `Outcome` holding the result, the log lines to emit, and the impressions.
4. `Evaluator::eval` (`src/core/evaluator.cpp`), per flag:
   - Flag missing: control, label `definition not found`.
   - Flag killed: default treatment, label `killed`.
   - Otherwise check prerequisites. Each is evaluated recursively with `depth + 1`. If a prerequisite's treatment is not in the allowed list, the result is the default treatment with label `prerequisites not met`.
   - Then `TreatmentForFlag`:
     - Walk the conditions in order. At the first `ROLLOUT` condition, apply traffic allocation: `bucket(key, traffic_allocation_seed, algo)`. If it is greater than `traffic_allocation`, return the default treatment with label `not in split`.
     - A condition matches only if all its matchers match (`ConditionMatches`).
     - On match, `TreatmentForPartitions` picks the treatment from the partition percentages using `bucket(key, seed, algo)`.
     - No match: default treatment, label `default rule`.
   - Configs: `flag->ConfigFor(treatment)` attaches the config string.
   - Any internal failure throws `Fault`. `Evaluator::evaluate` catches it (`noexcept`) and returns control with label `exception`. A recursion depth over `kMaxDepth` is also a `Fault`, which stops dependency loops.
5. Matchers (`Evaluator::MatcherMatches`):
   - The input is the key, or `attributes[matcher.attribute]`.
   - Special kinds: `AllKeys` (always true), `InSegment`, `InLargeSegment`, `Dependency` (evaluates another flag), `InRuleBasedSegment` (key exclusion, excluded segments, then its own conditions).
   - Everything else goes to `core::MatchInput` (`src/core/matcher.cpp`): whitelist, numeric and date comparisons (128-bit integers, with date truncation), sets, string starts/ends/contains, boolean, regex, and semver (equal, >=, <=, between, in list).
   - A rule on an attribute the request does not carry (missing, null, or no attributes at all) is false, negated or not, so "is not in list" is not true for a user without that attribute (Harness Developer Hub "Missing attribute values"; Dart spec §4.1/§5.4; Java `AttributeMatcher`). A value of the wrong type is not missing: it matches nothing and `negate` inverts that, as in Dart and Java.
   - Otherwise `negate` is applied last.
   - A matcher that cannot decide returns nullopt, which throws `Fault`.

Parsing happens once, when flags arrive (`CompileMatcher`), so evaluation only walks compiled structures. An unsupported matcher type makes the flag use a fallback template rather than breaking the whole response.

### Bucketing (`src/core/hash.cpp`)
- `bucket(key, seed, algo)` hashes the key and returns a number from 1 to 100.
- `Murmur`: `murmur3_32(key, seed)`.
- `Legacy`: a Java-style string hash, then an absolute-value fix-up.
- Result is `hash % 100 + 1`. A traffic allocation of 100 skips the hash entirely.
- `murmur3_128_x64` is used elsewhere (Bloom filter, cache and attribute file names).

## 6. Recording what happened (impressions, events, telemetry)

After evaluation `Inner::evaluate<>` calls `Recorder::RecordTreatment` (`src/runtime/recorder.cpp`):
1. Records latency in telemetry.
2. Drops impressions the flavor does not serve (client side: keys the factory is not serving).
3. If consent is `Declined`: queue nothing, count nothing, and return nothing for the impression listener.
4. Runs `ImpressionsManager::process` (`src/core/impressions.cpp`). The mode decides what happens:
   - `DEBUG`: log every impression.
   - `OPTIMIZED`: an observer remembers the last time each impression was seen. An impression already seen this hour is not logged, but it is counted. First-time or older ones are logged.
   - `NONE`: nothing is logged, but counts and unique keys are tracked.
   - A flag with `impressions_disabled` always uses the `NONE` strategy.
5. Puts logged impressions into a bounded queue. If it is full it signals the delivery thread and counts drops. Drops are logged once per episode, not once per impression.
6. Tracks counts (`ImpressionCounter`) and unique keys (`UniqueKeysTracker`, backed by a Bloom filter). A full unique-keys cache signals an early flush.
7. Returns the list for the listener. `Inner` hands it to `Dispatcher::impressions`.

`Track()` (events) follows the same shape: core validates and builds an `Event`, then `Recorder::RecordEvent` admits it. `AdmitEvent` enforces the queue limit and the byte-size limit.

## 7. Delivery (`DataSync`, `Senders`)

`DataSync::RunPeriodic` is one loop with six timed tasks: impressions, events, impression counts, unique keys, unique-keys filter clear, and usage stats.
- The loop sleeps until the next due task, or until the recorder raises a signal (queue full, config due, stop).
- The first events push uses a shorter window so early events leave quickly.
- A slow task delays its own next run, not the others.

Each send:
- Take a batch (`impressions_bulk_size`, `events_bulk_size`).
- `Senders` builds the JSON and POSTs it. Impressions are sorted by feature and grouped. The impressions mode goes out as the `SplitSDKImpressionsMode` header.
- Outcomes: success; a permanent rejection (400, 413, 422), where the batch is dropped and logged; or a transient error, where the batch is put back in the queue (`requeue_*`, bounded) and retried next cycle.
- The init config (`/v1/metrics/config`) is posted once, with up to three tries and backoff.

Shutdown flush (`FlushAll`):
- Impressions, events, counts, unique keys and config each run on their own thread, each with retries and backoff, until a deadline. A slow endpoint cannot hold up the others.
- It records the session length and posts usage stats if time remains.

## 8. Streaming (`src/runtime/push.cpp`, protocol in `src/core/push.cpp`)

Goal: get changes in seconds instead of waiting for polling.

- `RunStreaming` builds a `Supervisor`. The supervisor does auth (`AuthApi`, gets a token), then opens an SSE connection (`SseSession`). It refreshes the token on a timer and enforces an idle timeout.
- `HandleEvent` parses each SSE event into one of:
  - `SplitUpdate` and `RuleBasedSegmentUpdate`: sent to the flag worker. The update may carry the definition inline, which saves a fetch.
  - `SplitKill`: calls `KillLocally` right away, then asks the flag worker to sync.
  - `SegmentUpdate`: segment worker (server side).
  - `MembershipUpdate`: `PlanMembership` picks `Ignore`, `Delta` (apply in place) or `Fetch` (refetch memberships). This is client side only.
  - `Occupancy` and `Control`: update `PushStatusTracker`, which says whether streaming is up or down.
  - `AblyError`: classified as retryable or not.
- Workers have bounded queues, so a flood of events cannot grow memory without limit.
- `Supervisor` outcomes: `Up` stops polling. `Down` or `RetryableError` starts polling and reconnects with backoff. `NonRetryableError` stays on polling.

## 9. The events thread (`Dispatcher`, `src/sdk/dispatcher.cpp`)

User callbacks must never run on SDK worker threads or under SDK locks. The `Dispatcher` owns one thread with two queues:
- Control lane: ready, ready-from-cache, update and timeout events, and handler registrations. It drives a `core::EventsManager`, which decides when each handler fires (for example, a handler registered after `kSdkReady` fires immediately).
- Impression lane: a bounded queue for the impression listener, with drop-episode logging.

Each callback runs inside try/catch. On `stop`, the thread gets a grace period. If a user callback is stuck, the thread is detached and abandoned, and queued impressions are dropped with a warning. That way `Destroy()` can never hang forever.

## 10. Localhost and consumer modes

- Localhost (`src/server_side/localhost.cpp`, `src/server_side/localhost_file.cpp`): reads a YAML or JSON flags file, parses it into the same `Flag` model, and loads it into the same storage. Evaluation is unchanged. A `till == -1` update forces a reload, which is why `Stale()` allows it.
- Consumer (`src/server_side/consumer.cpp`, `redis.cpp`, `pluggable.cpp`): no sync threads. Each evaluation reads flags from Redis or a custom storage wrapper, through `ClientData::prefetch`. Impressions and events are written back to the store.

## 11. OpenFeature (`src/openfeature/provider.cpp`)

A thin adapter. The OpenFeature evaluation context maps to a `Key` and `Attributes`, and the typed methods (bool, string, number, object) call `GetTreatmentWithConfig`. It maps treatments to typed values, and maps SDK errors to OpenFeature error codes.

## 12. Cache (`src/client_side/cache.cpp`, interface `runtime::SnapshotCache`)

Client-side only. File name: `<prefix>-split-cache-<fnv1a fingerprint>.json`. The fingerprint comes from the flavor's identity (SDK key, first key, flag-set filter; only the first key is persisted), so a cache never loads under another identity.
- Load checks, in order: file size limit, format version, fingerprint, `clear_on_init` (once per day), expiry (minimum 24 hours), and that all sections are present. Any failure means "ignore the cache".
- Save is throttled (`kMinSaveInterval`), written to `.tmp`, set to owner-only permissions, then renamed over the target. A write failure is logged once and never affects evaluation.
- A cache hit fires `kSdkReadyFromCache`, so a device can evaluate from the last known flags before the network answers.

## 13. Concurrency model, in one place

- Evaluation threads: lock-free reads of an immutable snapshot, plus short mutexes in the recorder.
- `sync_thread_`: all flag, segment and membership fetching, and streaming supervision.
- `delivery_thread_`: all POSTs.
- Streaming worker threads: flags, segments, memberships.
- Dispatcher thread: all user callbacks.
- Shared state goes through: the `InMemoryStorage` pointer swap, the `FlagLock`, the recorder's per-queue mutexes, and the `FlushSignals` wakeups.

## 14. How initialisation compares with the Dart SDK

The Dart SDK was read from `split_factory.dart`, `dependency_container.dart`, `sync_manager.dart` and `client_readiness.dart`.

| Aspect | Dart | C++ |
|---|---|---|
| Entry point | `SplitFactory.Create(...)` in one of two packages | `server_side::SplitFactory` (library `split::server_side`) or `client_side::SplitFactory` (`split::client_side`), both on `split::commons` |
| Flavor chosen by | which package you import | which factory class you construct |
| Rollout plan source chosen by | nothing: there is one source | the SDK key and config (`"localhost"`, Redis, storage wrapper); no source argument |
| Bad SDK key or key | logs an error, returns a NoOp factory, never throws | `Create` does the same (`Inner::CreateNoOp`); the constructor throws `SdkError`, `TryCreate` returns it as a value |
| Constructor work | builds the object graph; startup runs in a fire-and-forget `Future` | builds the graph and starts two real threads |
| First sync | `initialSync()`, then streaming (unawaited), then recorders | `SyncAll` with backoff, then streaming or polling; delivery thread starts alongside |
| Waiting for ready | `whenReady()` Future | blocking `WaitUntilReady(timeout)` (false on timeout) or `BlockUntilReady(timeout)` (throws); per key on `client_side::SplitClient` |
| Ready timeout | timer armed at factory creation, fires `whenTimeout()` | only inside `WaitUntilReady` / `BlockUntilReady`; fires `kSdkReadyTimedOut` (for that key) and, for `BlockUntilReady`, throws |
| Readiness | per client (`ClientReadiness`) | per key on a client-side factory (flags plus that key's memberships); one state per server-side factory |

Not checked: whether Dart's `syncAll` retries internally, and whether C++ has any timer armed at creation beyond the wait calls.

Localhost and consumer modes, and the Redis and storage-wrapper code, have no counterpart in Dart.

## 15. What I read and what I only skimmed

Read in detail (C++): `inner.cpp`, `runtime.cpp`, `sync.cpp`, `segment_feed.cpp`, `storage.*`, `core/client.cpp`, `evaluator.cpp`, most of `matcher.cpp`, `hash.cpp` (the bucket function), `delivery.cpp`, `senders.cpp`, `impressions.cpp`, `cache.cpp`, `dispatcher.cpp`, `sdk/factory.cpp`, `server_side/client.cpp`, `api.cpp`, `recorder.cpp` (record_treatment, put_impressions), and `HandleEvent` in `push.cpp`.

Described from structure and earlier work, not re-read line by line this time: the localhost, consumer, Redis, pluggable and OpenFeature sources, `core/validation.cpp`, `core/model.cpp`, the HTTP/curl layer, and the supervisor and SSE session internals.

## 16. Harness Configs and AI config (optional, `SPLIT_CONFIGS`)

A separate client, `split::ConfigsClient` (`include/split/configs.hpp`), that reuses the evaluator but not the factory or the runtime above. The protocol is in beta, so it is isolated behind a CMake option and its own classes.

```
ConfigsClient (include/split/configs.hpp)              public handle, shared_ptr to ConfigsInner
  -> detail::ConfigsInner (src/sdk/configs.cpp)        validates, builds the evaluator, maps results
       -> runtime::ConfigsRuntime (src/runtime/configs.cpp)   2 threads: poll /v1/configs, push impressions
            -> core::configs (src/core/configs.cpp)          wire JSON -> core::Flag, LlmCall parsing
            -> InMemoryStorage / Snapshot                    reused unchanged
       -> core::Client::GetTreatmentDetails                reused unchanged (validation, evaluation, impressions)
```

Flow of `GetAiConfig("bot", "user-1")`:
1. `ConfigsInner::evaluate` takes a storage snapshot and builds a `core::Client` over it, exactly as `Inner::evaluate` does.
2. `GetTreatmentDetails` runs the normal evaluator. A config is stored as a `core::Flag`, so bucketing, matchers, fallbacks and the `not ready` impression all behave as for flags.
3. The impressions get `entity_type` (`config` or `ai-config`) from the stored flag. If the config is not an `llm_call` AI config, the result becomes control and the impression label becomes `exception`.
4. The result is turned into `{variant, value}`, and for an `llm_call` the value is parsed field by field into `LlmCall`.
5. Impressions go to `ConfigsRuntime::record` (a bounded queue). The push thread posts them to `/testImpressions/bulk`; `ImpressionsBulk` writes the `et` field and omits `b` and `pt` for these.

Flow of a sync (`ConfigsRuntime::SyncLoop`): `GET /v1/configs?since=<change number>&rbSince=-1` with `Authorization: Bearer <sdk key>`, repeated until `till` stops moving. `core::configs::ToFlag` converts each config (a config with no targeting becomes one "all keys" rule serving the default variant; segment matchers are rejected so the flag evaluates to control). Removed names become archived flags, which storage drops. The first success marks the client ready; later cycles run every `polling_interval`.
