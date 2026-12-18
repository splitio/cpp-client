# Parity of the C++ client-side SDK with the JavaScript browser SDK and the Dart SDK

Read from source on 20 November 2026. Nothing here was run against the three SDKs except where it says so.

| SDK | What was read |
| --- | --- |
| JavaScript browser | `javascript-browser-client` 1.7.1-rc.1 (`5c15972`). Its public API is the type file of `@splitsoftware/splitio-commons` 2.12.1 (`types/splitio.d.ts`), which that version pins; the package was downloaded from npm to read it. |
| Dart | `dart-client` `main` (`8f3fb6d`): `splitio_client_side` 2.0.0, `splitio_commons` 3.0.0. The public API in `lib/`, `models/config.dart` and `docs/SDK-Specification-v1-RFC2119.md`. |
| C++ | `cpp-client`, `include/split/client_side.hpp`, `include/split/config.hpp`, `include/split/client_side/config.hpp`, `include/split/factory.hpp`. |

"Not found" means I searched the library sources and the public types for it, not that I proved it absent everywhere.

## Result in one paragraph

Against the **Dart** SDK the C++ client-side SDK lacks nothing; it has everything Dart has and more. Against the
**JavaScript browser** SDK it lacks five things, listed in "What C++ lacks". It offers things neither SDK has, listed in
"What only C++ offers"; the Harness Configs client (`GetConfig`, `GetAiConfig`) was the one of them that was a public
API, and it has been removed (see below). Dart also has two gaps against its own specification, which matter when
Dart is used as the reference.

## Client API

| Feature | JavaScript browser | Dart | C++ client-side |
| --- | --- | --- | --- |
| `getTreatment`, `getTreatments`, `...WithConfig` | Yes | Yes | Yes |
| `getTreatmentsByFlagSet` (one set) and `...WithConfigByFlagSet` | Yes | **No**: only the `...ByFlagSets` (list) forms | Yes |
| `getTreatmentsByFlagSets`, `...WithConfigByFlagSets` | Yes | Yes | Yes |
| `track` argument order | `track(trafficType, eventType, value?, properties?)` | `track(eventType, trafficType, {value, properties})` | `Track(traffic_type, event_type, value, properties)`: the JavaScript order, not Dart's |
| Several keys per factory | `factory.client(key)` | `factory.client([key])` | `factory.client(key)`, no limit |
| Attributes bound to the client (`setAttribute`, `getAttribute(s)`, `clearAttributes`) | **Yes** | No; the Dart spec says it must not exist | No |
| Attributes per call, evaluation options (properties) | Yes | Yes | Yes |
| `Flush` without destroying | No client `flush` in the types | Yes | Yes |
| `Destroy` flushes | Yes | Yes | Yes |
| Manager: names, one flag, all flags | `names`, `split`, `splits` | `names`, `split`, `splits` | `Names`, `Split`, `Splits`: same as the client-side SDKs (`SplitNames` was renamed to `Names` on 20 November 2026; Go, Python and Ruby say `splitNames`). |
| Fallback treatments (global and per flag) | Yes (`fallbackTreatments`) | **Spec says required (§15.1, §17.1); no code found** | Yes |
| User consent | `UserConsent.setStatus/getStatus` and config | `UserConsentManager` and config | `SetUserConsent` and `Config::set_user_consent` |
| Impression listener, impressions modes (optimized, debug, none) | Yes | Yes | Yes |
| Ready, timed out, update events | `SDK_READY`, `SDK_READY_TIMED_OUT`, `SDK_UPDATE`, listeners and promises | `whenReady`, `whenTimeout`, `whenUpdated` (list of flag names) | `On(event, handler)` with replay and `IsReady()`; no blocking wait on the client side (`BlockUntilReady` is server-side only, as in Go, Java, Python and Ruby) |
| Ready from cache | `SDK_READY_FROM_CACHE`, `whenReadyFromCache` | Not in v1 (no persistence) | Yes (`Config::set_device_cache`) |
| Update event carries the changed flags | Yes (metadata) | Yes (names) | Yes (metadata) |
| Status query | `getStatus()` | `isReady` | `IsReady()`, `status()` |
| Preload from a rollout plan (`initialRolloutPlan`) | **Yes** | No | No |

## Configuration

| Setting | JavaScript browser | Dart | C++ client-side |
| --- | --- | --- | --- |
| Flag and segment polling rates, impressions and events push rates | Yes | Yes | Yes |
| Streaming on/off, endpoint URLs | Yes | Yes | Yes |
| Ready timeout | Yes | Yes | Yes |
| Impressions and events queue sizes | Yes | No | Yes |
| Labels on/off | Yes | No | Yes |
| IP address and host name sent (`IPAddressesEnabled`) | **Yes** | No | **No**: never sent, on purpose |
| Startup tuning: `requestTimeoutBeforeReady`, `retriesOnFailureBeforeReady` | **Yes** | No | **No** |
| `eventsFirstPushWindow` | Yes | No | Yes (default 0) |
| `pushRetryBackoffBase` (streaming reconnect) | **Yes** | No | **No** |
| `flagSpecVersion` | **Yes** | No | **No** |
| Default traffic type (`core.trafficType`) | **Yes** | No | **No**: `Track` takes it every call |
| Flag-set and name filter (`splitFilters`) | Yes | No | Yes (`flag_filter`) |
| Header override hook, request options | Yes | No | Yes (`header_hook`, proxy, TLS) |
| Persistent storage (localStorage, expiry, clear on init, prefix, wrapper) | Yes | No (no-op `PersistentStore`) | Yes (`device_cache`) |
| Localhost mode | Yes (SDK key `localhost` plus a `features` object) | No | Server-side factory only (a file); not on the client-side factory, which refuses the SDK key `localhost`. Decided not required (20 November 2026): Dart has none either. |
| Telemetry | Yes | No (reserved) | Yes |
| Sync on/off (`sync.enabled`) | Yes | No | Yes (`sync_enabled`) |
| Log level or logger | Yes | `logLevel` | `logger` |

## What C++ lacks (JavaScript browser has it)

| # | Missing | Worth adding? |
| --- | --- | --- |
| 1 | Attributes bound to the client | No. Dart does not have it either and its spec forbids it; per-call attributes cover the need. |
| 2 | `initialRolloutPlan` (start from a preloaded plan) | No for a device: `Config::set_device_cache` already starts from disk. Only a server-rendered page needs it. Decided not required (20 November 2026). |
| 3 | Startup tuning (`requestTimeoutBeforeReady`, `retriesOnFailureBeforeReady`) and `pushRetryBackoffBase` | No. Dart has none; `connection_timeout` (5 s) matches the JS pre-ready timeout, `retry_enabled` retries the first sync until it succeeds, and `ready_timeout` exists. Decided not required (20 November 2026). |
| 4 | Default traffic type | Optional convenience. Neither Dart nor the C++ device SDK offers it. |
| 5 | `flagSpecVersion`, `IPAddressesEnabled` | No: the SDK pins its own wire version, and sending no machine name or IP is a deliberate privacy choice. |

Against Dart the list is empty: every Dart client-side feature has a C++ counterpart.

## What only C++ offers (neither JavaScript browser nor Dart has it)

| Feature | Decision |
| --- | --- |
| **Harness Configs client: `GetConfig`, `GetAiConfig`** (`ConfigsClient`) | **Removed** on 20 November 2026 (this branch). No other SDK has it. |
| OpenFeature provider | Keep: it is an adapter, not part of the SDK surface. Open question for the owner. |
| Redis consumer and storage wrapper | Server-side product only; Dart has no consumer mode. Keep or drop is a server-side decision. |
| TLS pinning, custom CA, client certificate, proxy | Keep: needed on devices. Neither SDK has certificate pinning in its config (Android and iOS do, per `client-side-parity.md`). |
| `BlockUntilReady` (throws on timeout) | Server-side only: Go, Java, Ruby and Python have the same blocking wait (`BlockUntilReady`, `blockUntilReady`, `block_until_ready`). JavaScript and Dart (the client-side SDKs) are asynchronous and have none, so the client-side SDK has none either: it was removed from `client_side::SplitClient` and from client-side factories (December 2026). |
| `WaitUntilReady` (returns false on timeout) | Removed (20 November 2026): no other SDK has it. Hosts without exceptions poll `IsReady()` or use the `kSdkReady` event. The client-side SDK has no blocking wait; see the next row. |
| Destroyed full client identities stay destroyed | Dart-compatible destruction. There is no cap on the number of keys, as in JavaScript and Dart (the 100-key cap was removed in December 2026). |
| Bulk sizes, flush timeout, retry switch | Keep: tuning knobs with defaults. |

## Gaps in the Dart SDK itself (useful when Dart is the reference)

- **Fallback treatments** are required by the spec (§15.1, §17.1) but no `fallbackTreatment` exists in the source tree
  outside the spec.
- **`getTreatmentsByFlagSet` and `getTreatmentsWithConfigByFlagSet`** (one set) are not in the Dart client; only the
  list forms are.
- The spec mentions a flag-set filter on the `splitChanges` request, but the config has no way to set one.

## What changed in the C++ SDK because of this comparison

The Configs client was removed so the public surface matches the other SDKs: `include/split/server_side/configs.hpp`,
`src/server_side/configs*.cpp/.hpp`, the tests for it, the `SPLIT_CONFIGS` build option and the install rule, the
`Method::kConfig`/`kAiConfig` values, the impression `entity_type` field and the `config_type`/`config_subtype` flag
fields that only it used, and the text about it in the README, the changelog and the code walkthrough.

`SplitManager::SplitNames()` became `Names()`. `Factory::WaitUntilReady` and `SplitClient::WaitUntilReady` (a
non-throwing wait no other SDK has) were removed; `SplitClient::BlockUntilReady` was added next to the factory's and
removed again in December 2026: client-side SDKs (Dart, JavaScript) have no blocking wait.

## Open points (20 November 2026)

| # | Point | State |
| --- | --- | --- |
| 1 | Rename `SplitManager::SplitNames()` to `Names()` to match Dart and JavaScript. No behaviour change. | Done (20 November 2026) |
| 2 | Add startup tuning (`requestTimeoutBeforeReady`, `retriesOnFailureBeforeReady`) and `pushRetryBackoffBase`. | Decided: not required |
| 3 | Keep or drop the OpenFeature provider and the Redis consumer, which neither SDK has. | Decided: keep both (Redis is server-side only) |
| 4 | Bring `docs/developer-guide/` (untracked) up to date: it still describes the removed Configs client. | Not started |
| 5 | Push the `feature/FME-21869-remove-configs-client` branch and open a PR targeting the PR #53 branch. | Waiting |
| 6 | Drop `WaitUntilReady` (no other SDK has it; `BlockUntilReady` covers the same wait and exists in Go, Java, Ruby and Python). `SplitClient::BlockUntilReady` was added for the per-key wait and removed again (December 2026) for parity with Dart and JavaScript. | Done |
