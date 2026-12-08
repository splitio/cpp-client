# Architecture

This is a map of the source tree: what each layer is for, what it may depend on, and where the
server-side and client-side (device) SDKs share code and where they differ. Read it before moving
code between layers.

## Layers

Dependencies point downwards only. `tools/check-code-quality.sh` checks the first two rules.

```
include/split/        Public API. The only headers customers include.
src/openfeature/      OpenFeature provider. Optional (-DSPLIT_OPENFEATURE=ON).
src/sdk/              Glue: factory, clients, manager, configuration, events thread.
src/runtime/          Everything with I/O or threads: HTTP, streaming, sync, delivery, storage.
src/core/             Pure logic. No threads, files or network. Same input, same output.
```

| Layer | Contains | May depend on |
| --- | --- | --- |
| `src/core` | Evaluator, matchers, hashing (MurmurHash3), semver, regex, input validation, impressions manager, events manager, SSE and notification parsing, localhost file parsing | Standard library, nlohmann/json, PCRE2 |
| `src/runtime` | `Runtime` (standalone sync and delivery threads), `Consumer` (reads what an external synchronizer wrote to Redis or a custom store), `Localhost` (flags from a file), HTTP over libcurl, streaming, device cache, recorder, telemetry, Redis | `core`, libcurl, hiredis |
| `src/sdk` | `Inner` (state shared by the factory, clients and manager), `Dispatcher` (events thread), configuration sanitizing, the public classes | `core`, `runtime` |
| `src/openfeature` | `SplitProvider` | public API only |
| `include/split` | `server_side::SplitFactory`, `client_side::SplitFactory`, `SplitClient`, `Config`, types | standard library |

Why `core` is kept pure: the evaluator is the part that must agree with every other Harness SDK.
Keeping it free of I/O lets the shared conformance suite run it directly, and lets it be tested without
a network or clock.

## Request path

```
SplitClient::GetTreatment            (include/split, src/sdk/split.cpp)
  -> Inner::treatment                 (src/sdk/inner.cpp)         state, timing, recording
       -> core::Client                (src/core/client.cpp)       validation, labels, impressions
            -> core::Evaluator        (src/core/evaluator.cpp)    rules, matchers, bucketing
  <- result, then impressions go to Recorder (runtime) and Dispatcher (listener)
```

## Modes

Three independent questions, answered in three places. Harness's page "Remote vs local evaluation"
(developer.harness.io, client-side SDKs, evaluation modes) separates the first two.

| Question | Answer in this SDK | Chosen by |
| --- | --- | --- |
| Where does evaluation run? | In this process: **local evaluation**. Remote evaluation (the thin SDKs) is not built; see "Remote evaluation" below. | `EvaluationMode` in `sdk/evaluation_mode.hpp` (only `kLocal`), mapped to an `Evaluator` by `MakeEvaluator` |
| Server-side or client-side SDK? | Both, from one runtime | the entry point you construct, which selects a `Flavor` (below) |
| Where does the rollout plan come from? | One of three sources, below | `ChooseRolloutPlanSource` in `Inner::create` |

The rollout plan is the flag definitions and targeting rules. The three sources all evaluate locally with
the same evaluator; they differ only in where the plan is read from. The other SDKs call them standalone,
localhost and consumer mode.

| `RolloutPlanSource` | Chosen when | Class | Other SDKs call it |
| --- | --- | --- | --- |
| `kFmeCloud` | default | `runtime::Runtime` | standalone |
| `kLocalFile` | SDK key is `localhost` | `runtime::Localhost` | localhost |
| `kSharedStore` | `Config::redis` or `Config::storage_wrapper` is set | `runtime::Consumer` | consumer |

The `kFmeCloud` source serves two products from one implementation:

| | Server-side | Client-side (device) |
| --- | --- | --- |
| Entry point | `split::server_side::SplitFactory`, `SplitClient` (key per call) | `split::client_side::SplitFactory` (a client bound to each served key) |
| Selected by | the entry point you construct | the entry point you construct (it takes the device key) |
| Rules | `/splitChanges` | `/splitChanges` |
| Segments | `/segmentChanges` (all members) | `/memberships/{key}` (each served key) |
| Keys | any, per call | the first key plus up to 99 more (`KeyRegistry`); readiness and events are per key |
| Persistence | none | optional device cache on disk |
| Streaming | optional | on by default |

Everything in `core`, the HTTP layer, the recorder and the evaluator is shared by both.

### Several keys in a client-side factory

A `client_side::SplitFactory` serves a set of matching keys, like the Dart, JavaScript and Java client SDKs. The pieces:

| Piece | Where | Role |
| --- | --- | --- |
| `KeyRegistry` | `runtime/key_registry.hpp` | The served keys: the first one, given at creation, and up to 99 added later. Shared by the flavor (`Serves`, auth query) and the feed. Its version changes with every add or remove. |
| `ClientMemberships` | `runtime/segment_feed.cpp` | One `KeyMemberships` per key. The first is fetched by the initial sync and is what readiness waits for; every other key is fetched on its own thread with retry and backoff, so a slow key never holds the others back. |
| `Snapshot` memberships | `runtime/storage.hpp` | Copy-on-write map key to memberships. A key with none stored is not loaded, and evaluating it throws, which `Inner` never allows to happen (see below). |
| Streaming | `runtime/push.cpp` | The token covers every key's membership channel. A change of the registry version makes the connection renew its token. Notifications are matched to keys by `MembershipKeyHash`. |
| Readiness | `Inner::StateFor`, `OnFlagsReady`, `OnMembershipsLoaded` | A key is ready when the flags are ready and its memberships are loaded; the first key is also ready from the device cache. Not ready means control and a `not ready` impression. |
| Events | `Dispatcher` scopes | One scope (events state machine and handlers) per key. Flag and rule-based-segment updates go to every scope; a membership update goes to the scope of its key; `kSdkReady` and `kSdkReadyTimedOut` go to one scope. |
| NoOp | `Inner::CreateNoOp` | What `Create` returns for a failed factory and `client(key)` for an invalid or refused key. Every method answers control, false or nothing. |

Only the first key is persisted in the device cache (its identity is part of the cache fingerprint), and
`SplitClient::Destroy()` on it does nothing; the others are unregistered, which stops their fetches, drops their
memberships and scope, and renews the streaming token.

### The flavour seam

The two products differ in a fixed set of places, and `runtime/flavor.hpp` names all of them. `Flavor`
is chosen once, in `sdk/config.cpp` (`MakeClientSideFlavor` when `Inner::create` is given a device key, which
only `client_side::SplitFactory` does, otherwise `MakeServerSideFlavor`), and travels in `RuntimeConfig`. The shared runtime asks it instead of
testing `device_key`:

| Question | `Flavor` member |
| --- | --- |
| Is this key one this SDK records for? | `Serves` |
| What is the persistent cache stored for? | `CacheIdentity` |
| Does it report the host name and address? | `ReportsHost` |
| Where and how are unique keys posted and restored? | `UniqueKeys()` |
| Which telemetry field carries the segments rate? | `SegmentsRateField` |
| Streaming path and extra URL and auth parameters | `StreamPath`, `AddStreamQuery`, `AddAuthQuery` |
| How much does the recorder keep? | `recording_limits` |
| What does storage hold? | `MakeStorage` |
| How is segment membership kept current? | `MakeSegmentFeed` |

Segment membership is the one part of synchronization that differs in kind, so it is a strategy of its own
(`runtime/segment_feed.hpp`): `SegmentFeed` downloads segment definitions for the server-side SDK, or the
memberships of one key for the client-side SDK. A client-side feed also exposes a `MembershipFeed` that
streaming uses for instant membership updates; for a server-side feed it is null.

This is the shape of the Dart SDK, where thin composition roots inject strategies into a shared core.
Do not add `device_key` checks to shared code. If behaviour must differ by flavour, add a member to
`Flavor`. `Flavor` describes how the server-side and client-side products differ *inside the standalone
runtime*; it is not the place for a thin client, which would not use that runtime at all (see "Remote evaluation").

One piece is still inside shared code: `InMemoryStorage` keeps the device key internally to answer
membership queries. It is created only through `Flavor::MakeStorage`.

## Remote evaluation

Harness has two ways to evaluate in a client-side SDK. Local evaluation (this SDK) downloads the rollout plan
and evaluates in-process, so user attributes stay on the device. Remote evaluation (the thin SDKs: JavaScript,
iOS, Android) keeps the rules in the cloud: the SDK sends its target (key, traffic type, attributes) to the
Remote Evaluator, caches the per-flag answers, and refetches when the target changes. This SDK does not
implement it. The README says so; `docs/client-side-parity.md` row 5 tracks it.

What is ready for it:

- `core::Evaluator` is an interface and `core::LocalEvaluator` is the only implementation. `core::Client`
  (validation, fallbacks, impressions) depends on the interface, and `tests/core_evaluator_test.cpp` proves a
  different evaluator plugs in. `MakeEvaluator` in `sdk/evaluation_mode.hpp` is the one place that maps an
  `EvaluationMode` to an implementation.
- `EvaluationMode` has only `kLocal`. Add `kRemote` when the rest below exists, not before: an enumerator
  nothing implements is dead code, and a public `Config` option for it would be API to keep.

What a remote mode would still need (nothing here is built or tested):

- A remote evaluator: a lookup over a per-target result cache instead of the rules engine.
- Authentication: a JWT fetched with the SDK key (one `key=` parameter per target), refreshed before it
  expires, plus its streaming variant.
- Requests: a canonical JSON body (sorted keys, attributes and sets) with a SHA-512 content digest, sent to
  the evaluator with the `since` change number; the response carries `till` and the per-flag evaluations.
- Sync: its own fetch loop (initial, target switch, periodic, push) with deduplication, and the
  `EVALUATIONS_UPDATE` streaming notification, instead of the rule-sync loop.
- Impressions are recorded by the service in this mode, so the device recorder must not post them.
- An API decision: the evaluation calls take attributes on every call, but remote answers are fetched for one
  fixed target, so a call with different attributes would need a network round trip or a different meaning.
- A mock Remote Evaluator for tests, and a way to check it against the real service, which this repository
  does not have.

The contract above was read from the public `splitio/javascript-thin-client` source, not from published
documentation, and the Harness team should confirm it before anything is built on it. The `splitd` daemon
used by the Elixir, PHP and Rust thin clients is a different mechanism and is not part of this.

## Public API rules

- The headers in `include/split` are the API. Everything under `src/` is internal and may change.
- Evaluation and tracking never throw. Constructors throw `SdkError` for an invalid key or configuration; `TryCreate` on each factory returns the same error as a value.
- Every public method is safe to call from any thread.
- Changing a public signature, a default, or the meaning of a config field needs an explicit review. Each product's
  CMake package records its built-against commons version as the minimum and uses `SameMinorVersion` before commons
  `1.0.0`, then `SameMajorVersion` from `1.0.0` onward (`versions/README.md`).

## Tests

| Directory | What it covers |
| --- | --- |
| `tests/core_*_test.cpp` | Pure logic: evaluator, hashing, semver, regex, validation, localhost files, push parsing |
| `tests/runtime_*_test.cpp` | Sync, streaming, delivery, recorder, storage, Redis, against `tests/mock_server.cpp` |
| `tests/sdk_test.cpp`, `tests/openfeature_test.cpp` | Public behaviour end to end |
| `conformance/` | The shared suite from the reference SDK: 300,000+ checks that treatments, hashes and validation agree |
| `tests/shared_isolation_*` | A shared build exposes only the public symbols |

## Where to find things

| I want to change... | Look in |
| --- | --- |
| How a rule or matcher evaluates | `src/core/matcher.cpp`, `src/core/evaluator.cpp` |
| Input validation and its log messages | `src/core/validation.cpp`, `src/core/input.cpp` |
| What is fetched and when | `src/runtime/sync.cpp`, `src/runtime/api.cpp` |
| Streaming (SSE) | `src/runtime/push.cpp` (connection, workers), `src/core/push.cpp` (parsing) |
| What is sent and when | `src/runtime/delivery.cpp`, `src/runtime/senders.cpp`, `src/runtime/recorder.cpp` |
| The disk cache | `src/runtime/cache.cpp` |
| Configuration defaults and sanitizing | `src/sdk/config.cpp`, `src/runtime/config.hpp` |
| HTTP, TLS, proxy | `src/runtime/http.cpp`, `src/runtime/net.cpp` |
