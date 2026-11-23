# Dart parity audit — client-side flavor

Scope: externally visible behaviour that the Dart client-side SDK guarantees, compared with the C++ client-side flavor
(`include/split/client_side.hpp`, `src/sdk/`, `src/runtime/`, `src/core/`).

- Dart reference: `/Users/mayank/Documents/fme-repos/dart-client`
  - Spec: `docs/SDK-Specification-v1-RFC2119.md`, cited as `§n`.
  - E2E tests: `packages/e2e/test/<name>_e2e_test.dart`, cited by short name.
  - Shared fixtures: `packages/e2e/test/shared_data/*`.
- C++ branch: `feature/FME-21869-dart-parity-client-api`, working tree at audit time.
- Method: read-only. No builds or tests were run. Statuses come from reading the code and grepping `tests/`.
  A test is counted only if its name or body asserts the behaviour. I did not execute any test.

Status legend:

| Status | Meaning |
| --- | --- |
| COVERED | C++ implements it and a C++ test asserts it. |
| IMPL-ONLY | C++ implements it, but no test asserts it. |
| GAP | Missing, or different from Dart. "(by design)" means the C++ header or docs state the difference on purpose. |
| N/A | Dart-VM or Flutter specific, statically typed away, a Dart reserved feature, or a C++ extra. |

Priority tags in the last column: **P1** is a real behaviour gap or a high-value missing test, **P2** is medium, **P3** is low or cosmetic.

The summary counts are at the end, followed by the prioritised run-next list.

## 1. Factory and client creation, keys

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| A1 | `create` never throws. An invalid SDK key or config gives a NoOp factory and an ERROR log. | §7, §8.1, §16; `noop_factory`, `input_validation` | `client_side::SplitFactory::Create/TryCreate` (`src/sdk/client_side.cpp`), `Inner::Create`, `ValidateConfig`, `Inner::CreateNoOp` | `client_side_api_test: create_never_throws_and_a_failed_factory_does_nothing`; `sdk_test` invalid-SDK-key cases; `core_validation_test: validate_factory_and_flag_sets` | COVERED | Also assert that a NoOp factory sends no `/splitChanges` or `/memberships` request (Dart `noop_factory`). P3 |
| A2 | The default key is validated at create time: empty, whitespace, over 250 chars gives NoOp, and exactly 250 is OK. | §16; `key_validation` | `ValidateConfig` (`src/sdk/inner.cpp`) calls `core::ValidateKey` on the device key | `core_validation_test: validate_key_rules`, `validate_limits_are_inclusive_at_their_edges` (unit level only) | IMPL-ONLY | Factory-level test with keys of 0, 250, 251 chars and "   " that asserts NoOp versus live and the request count on the mock. P2 |
| A3 | `client(Key)` with an invalid bucketing key gives a NoOp client and an ERROR log. | §16; `factory_hardening` | `SplitFactory::client(Key)` / `Inner::AddKey(matching_key)` validate only the matching key. A bad bucketing key is caught per call in `Inner::Treatment`, which returns control. | none | GAP | Validate the whole `Key` in `ValidateConfig` and in `client(Key)`. Test: `client({"u","  "})` returns a NoOp client and sends no `/memberships` request. P2 |
| A4 | Keys are trimmed. The trimmed value is used for evaluation, impressions, events and `/memberships/{key}`. | §16; `key_validation` | `core::ValidateKey` / `ValidKey` in `src/core/validation.cpp` only rejects an empty-after-strip key and does not trim. This follows Python and the shared conformance suite (`validation/public_api.json`). | none | GAP | The conformance suite (Python rule, untrimmed) and Dart (trimmed) disagree, so a cross-SDK decision is needed. Record it in `docs/client-side-parity.md`. If Dart wins, trim in `ValidKey` and update the conformance expectation. P1 |
| A5 | `num` or other key types are coerced to string with a warning. | §16; `string_key_shorthand`, `key_validation` | Statically typed `Key{std::string}`. | n/a | N/A | Not applicable in C++. |
| A6 | `client()` returns the main client. `client(key)` returns a cached instance per matching and bucketing key. A destroyed instance stays destroyed. | §7, §8.5; `factory_hardening` | `Inner::AddKey/RemoveKey`, registered by matching key only. After `Destroy()`, asking again re-adds the key from scratch. | `client_side_api_test: destroying_a_client_stops_serving_its_key_and_leaves_the_others` asserts the re-add behaviour | GAP (by design) | Documented in `client_side.hpp`. Decide whether to keep it. If Dart semantics win, cache the handle in the registry and return a destroyed client. P3 |
| A7 | Live factories per SDK key warn ("You already have N factories…"). NoOp factories are not counted. Destroy releases the count. | §8.6; `factory_hardening` | `RegisterFactory` (`src/sdk/config.cpp`), `Inner::Create`, `Inner::Destroy` | `sdk_test: sdk_registry_counts_factories_per_key` | COVERED | Add the "different key" warning and a NoOp-not-counted assertion. P3 |
| A8 | Maximum number of keys. | not in the Dart spec | `KeyRegistry` caps at 100 keys. | `runtime_keys_test: key_registry_*` | N/A | C++ extra. Document the limit in the parity doc. |
| A9 | A NoOp client evaluates to control, tracks false, sends no `/memberships` request and records no events. | §16; `key_validation`, `noop_factory` | `Inner::CreateNoOp` | `client_side_api_test: an_invalid_key_gets_a_client_that_does_nothing`; `host_safety_test` | COVERED | Assert the mock saw no `/memberships` request for the invalid key. P3 |

## 2. Readiness and events

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| B1 | Per-client READY = rules synced and that client's own memberships synced. A slow key does not block the others. | §8.3; `per_client_readiness` (a) | `Inner::OnFlagsReady`, `OnMembershipsLoaded`, `StateFor` (`flags_ready_` plus `loaded_keys_`) | `client_side_api_test: a_key_is_not_ready_until_its_own_memberships_arrive`, `a_key_that_never_loads_times_out_alone` | COVERED | none |
| B2 | READY and TIMEOUT are latched. A handler added after the event fires at once. READY can follow TIMEOUT. Each fires once. | §8.2–8.4; `readiness_lifecycle` | `core::EventsManager`, `Dispatcher` | `core_events_test: events_ready_fires_once_and_a_late_handler_is_called_at_once`, `events_timeout_*` | COVERED | Add "READY after TIMEOUT" at SDK level on the client-side flavor. P3 |
| B3 | `readyTimeout` (default 10 s) starts at factory creation. TIMEOUT fires without anyone waiting. It is cancelled on READY and destroy. Per client, the timer starts when the client is created. | §8.2; `readiness_lifecycle`, `noop_factory` | `Config::ready_timeout` (default 10 s). `Inner::StartReadyTimer` starts it at factory creation and `Inner::ArmReadyTimer` arms a key added with `client(key)` (it gets the time left to the factory's deadline, or a full window). It fires `kSdkReadyTimedOut` per scope without a waiter, only for a key that is not ready and never after READY; `Destroy()` cancels it; zero or negative turns it off. `BlockUntilReady(timeout)` stays independent. | `sdk_layer_test: sdk_layer_ready_timeout_fires_without_a_waiter_and_initialization_goes_on`, `sdk_layer_ready_timeout_does_not_fire_after_ready`, `sdk_layer_ready_timeout_is_per_key_on_a_client_side_factory`, `sdk_layer_ready_timeout_on_a_server_side_factory`, `sdk_layer_a_non_positive_ready_timeout_never_fires`; `sdk_test: sdk_block_until_ready_timeout_is_recorded_and_fires_event` (the wait-driven variant) | COVERED | none |
| B4 | A NoOp factory or client never fires READY. It fires TIMEOUT after `readyTimeout`. | §8.2, §16; `noop_factory` | (`WaitUntilReady` was removed.) The wait is `BlockUntilReady`. `On()` is ignored. No TIMEOUT event. | `host_safety_test` (non-throw only) | GAP | Follows B3. A NoOp inner should also run the ready-timeout timer. P3 |
| B5 | A failed initial sync becomes READY through later sync (poll or streaming). | §8.1, §10.5 | `SyncAll` retries with backoff (max 60 s, jitter). `RunSync` then goes to streaming or polling. | `runtime_delivery_test: delivery_failed_initial_sync_recovers_through_polling`; `runtime_push_test: push_failed_initial_sync_becomes_ready_when_streaming_syncs` | COVERED | none |
| B6 | UPDATE: a flag, kill or rule-based-segment change goes to every client. A membership change goes only to clients with the affected key. | §8.5; `per_client_readiness` (b)(c), `segment_update_event` | `Dispatcher` sinks. `KeySink` routes `kSegmentsUpdated` to one scope. The flag and rbs sinks go to all. | `client_side_api_test: events_are_per_key` (membership only); `sdk_test: sdk_ready_event_and_impression_listener` | IMPL-ONLY | Add: a flag change via streaming or poll fires UPDATE on every key. Also assert that a membership change on key A leaves key B silent. P2 |
| B7 | No UPDATE before READY. A fetch that changes nothing emits no UPDATE. | §8.4; `segment_update_event` | `core::EventsManager`; change sets come from `ReplaceMemberships` / storage diff | `core_events_test: events_update_needs_readiness_and_then_fires_every_time` | IMPL-ONLY | Add a no-op membership refetch (same `ms`) that must not emit UPDATE. P3 |
| B8 | Destroy unblocks pending waiters and drops handlers. | §8.6 | `Inner::Destroy`, `WaitReady` | `client_side_api_test: waiting_for_a_key_returns_when_the_factory_is_destroyed`; `core_events_test: events_destroy_forgets_handlers_and_history` | COVERED | none |
| B9 | READY logs must not contain the matching key (PII). | §8; `ready_log_pii` | The code does not log the key at READY (not checked exhaustively). | none | IMPL-ONLY | Capture `Config::logger` output at debug level. Assert it never contains the key, including the `/memberships/{key}` URL in debug logs. P2 |
| B10 | Evaluating before READY returns control, or the fallback treatment. It records an impression labeled "not ready" with no change number, and no impression for unknown or invalid flags. | §8.7, §13; `not_ready_impression` | `core::Client::Evaluate` (`labels::kNotReady`), `CheckUsable` | `client_side_api_test: a_key_is_not_ready_until_its_own_memberships_arrive` (label seen through the listener) | COVERED | Also assert the wire payload (see B11). P3 |
| B11 | The "not ready" impression is posted without a `c` field. | §13.2; `not_ready_impression` | `ImpressionsBulk` (`src/runtime/senders.cpp`) writes `c` only when a change number exists. | `runtime_recorder_test: senders_impression_without_a_change_number_leaves_out_c` | FIXED | `ImpressionsBulk` now omits `c` when `change_number` is empty. |
| B12 | Not-ready log level is WARN. | §8.7; `not_ready_impression` | `CheckUsable` appends a WARNING-level message. | `client_side_api_test` (not-ready level is `kWarning`) | FIXED | Downgraded from ERROR. |
| B13 | `getTreatmentsByFlagSet(s)` while the client is not ready returns an empty map and posts nothing. | §8.7; `not_ready_impression` (c) | `core::Client::GetTreatmentsByFlagSets` never checks `state_`. If the flags are loaded but the key's memberships are not, it returns per-flag controls and records not-ready impressions. | none (`sdk_test` by-flag-set cases at ~L315 are server-side) | GAP | In `GetTreatmentsByFlagSets`, return `{}` when the client state is not ready. Test the by-set methods on a client whose memberships are held back; assert an empty result and zero impressions. P1 |
| B14 | In NONE mode a not-ready evaluation still registers the key in `/v1/keys/cs`. | §13.4; `not_ready_impression` | `ImpressionsManager` → unique keys, `Recorder` | none | IMPL-ONLY | Mock test with `impressions_mode=NONE` and a not-ready evaluation. Assert the `/v1/keys/cs` POST. P2 |
| B15 | READY_FROM_CACHE and persistent cache. | Dart: deferred (§19) | `LoadCache`, `kSdkReadyFromCache`, `device_cache` | `runtime_device_test: device_cache_*` | N/A | C++ extra. |

## 3. Evaluation API

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| C1 | `getTreatment` and `getTreatmentWithConfig` are bound to the client's key, with a per-call bucketing key. | §7; `shared_evaluation` | `client_side::SplitClient` | `client_side_api_test: client_side_clients_are_bound_to_their_key`; conformance `evaluation/*` | COVERED | none |
| C2 | `getTreatments` and `…WithConfig` return a map keyed by trimmed names. Invalid names are omitted. An empty input gives an empty map. | §7, §16; `multi_flag_map`, `input_validation` | `ValidateFeatureFlagsGetTreatments` | `core_validation_test: validate_flag_names`; conformance `validation/public_api.json` | COVERED | The conformance dir is wired through a stale CMake default (see X1). P2 |
| C3 | `getTreatmentsByFlagSet(s)` (+ with config) with normalised sets. | §7; `multi_flag_map` | `core::Client::GetTreatmentsByFlagSets`; `ValidateFlagSets` | `core_validation_test: validate_factory_and_flag_sets` (normalisation); no client-side evaluation test | IMPL-ONLY | Client-side test: flags with sets, `GetTreatmentsByFlagSet(s)`, an invalid set name, and the impressions produced. P2 |
| C4 | Attributes: ints, doubles, bools, strings, string sets. Browser rules for dates and numbers. | §7.6, §9; `attribute_coercion` | `AttributeRules::kBrowser` (`ClientSideFlavor`) | `core_attribute_rules_test`; `runtime_device_test: device_factory_reads_numeric_and_date_attributes_like_the_browser_sdk` | COVERED | none |
| C5 | Evaluation-option properties go to the impression as a JSON string. They skip dedupe and are not counted. | §13; `impression_properties` | `OptionsProperties` in `core::Client`; `senders.cpp` writes `"properties"` | `core_impressions_test: impressions_properties_skip_dedupe`; `runtime_recorder_test` (properties) | COVERED | none |
| C6 | Property validation on evaluation options: a value over 32 KB drops the properties but evaluation proceeds. A non-primitive value becomes null with a warning. | §13; `impression_properties_validation` | `ValidateProperties` | `core_validation_test: validate_track_inputs` (track path only) | IMPL-ONLY | Evaluation-options property validation test (over the limit, nested value). P3 |
| C7 | Fallback treatments: per-flag, then global, then control. They carry the "fallback - " label prefix. The sanitiser rejects bad values. The impression is recorded after the fallback. | §15 | `src/core/fallback.cpp`, `Evaluator::ControlResult` | `core_fallback_test`; `core_evaluator_test`; `sdk_test: sdk_fallback_treatment_replaces_control` | COVERED | none |
| C8 | The public API never throws. After destroy it returns control. `track` returns false. | §16 | `host_safety_test` family | `host_safety_test: host_client_every_method_is_safe_after_destroy`, `sdk_destroyed_factory_returns_control` | COVERED | none |
| C9 | `SplitManager` names, splits and split return `SplitView` with the documented fields. After factory destroy it returns empty or null and logs an ERROR. | §7.1; `factory_hardening` | `Inner::ToView`, `ManagerUsable` | `sdk_test: sdk_manager_exposes_split_views`; `host_safety_test` (non-throw) | IMPL-ONLY | Assert the destroyed-manager log text. The C++ message has no per-method prefix, unlike Dart. P3 |
| C10 | `SplitView.treatments` lists the treatments of the first ROLLOUT condition, in order. | §7.1 | `ToView` takes the sorted union over all conditions (to be confirmed against JS `collectTreatments`). | `sdk_manager_exposes_split_views` | GAP | Compare against Dart and JS `objectToView`. Test with a flag whose targeting rule uses a treatment the default rule lacks. P3 |
| C11 | Client-bound attributes (`setAttribute`, …). | Dart: MUST NOT exist | Not present on the new API. | n/a | N/A | none |
| C12 | A matcher on a missing or null attribute is false even when negated. A wrong-type attribute is not missing: negation still applies. | §4.1, §5.4; `matchers_suite` case 55 | `LocalEvaluator::MatcherMatches` returns false before applying `negate`. | `core_evaluator_test: evaluator_negated_matcher_on_a_missing_attribute_is_false`, `evaluator_negated_matcher_on_a_wrong_type_attribute_still_negates`; Dart fixtures `matchers_suite` case 55 (59/59) | COVERED | none. Python and Rust negate the miss; the shared conformance case `negated_missing_attr-missing-attr-negated` is a documented `cpp` difference. |

## 4. Validation

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| D1 | Flag-name trim, empty input, and over-length handling return control with no impression. | §16; `input_validation` | `ValidateFeatureFlagName` | `core_validation_test: validate_flag_names`; conformance | COVERED | none |
| D2 | `track` validation: eventType regex, traffic type, numeric value. A failure returns false. | §16; `events` (invalid eventType) | `ValidateTrackInputs` | `core_validation_test: validate_track_inputs` | COVERED | none |
| D3 | Properties: more than 300 keys warns and the event is still tracked. A size over 32 KB returns false. A non-scalar value becomes null with a warning. | §16; `event_properties_warnings` | `ValidateProperties` | `core_validation_test: validate_track_inputs`, `validate_limits_are_inclusive_at_their_edges` | COVERED | none |
| D4 | The traffic-type existence check on `track`. | Dart: spec silent | `core::Client::Track` warns when the type is unknown (only when ready and not localhost). | none | N/A | C++ extra, JS parity. Warning only. |
| D5 | Flag-set filter normalisation: lowercase, regex, dedupe, sort. | §14 | `ValidateFlagSets` | `core_validation_test: validate_factory_and_flag_sets` | COVERED | none |
| D6 | An event for a key that is not served by this client is not sent. | §13.5 | `Flavor::Serves`, `Recorder::RecordEvent` | `runtime_delivery_test: delivery_device_events_are_retried_and_foreign_keys_are_not_sent` | COVERED | none |

## 5. Sync: polling and HTTP

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| E1 | `/splitChanges` query order `s, since, rbSince, [sets], [till]`. `/memberships/{key}` has an encoded path. | §10.1; `memberships_key_encoding` | `SplitsApi::Get`, `MembershipsApi::Fetch` (`src/runtime/api.cpp`) | `runtime_sync_test` (`s=1.3&since=-1&rbSince=-1`); `runtime_http_test: http_device_path_keeps_special_and_dot_keys_in_one_component` | COVERED | none |
| E2 | One fetch per poll cycle. There is no catch-up loop to `ff.t == ff.s`. | §10.1 | `FetchFlagsUntil` (`src/runtime/sync.cpp`) loops until `ff.t == ff.s && rbs.t == rbs.s`. | `runtime_sync_test` (backoff and on-demand) | GAP (by design) | Go and Python heritage. Document it, or switch to one fetch per cycle. More requests, but stricter convergence. P3 |
| E3 | Cursors are monotonic. A stale `ff` or `rbs` response (till below the stored cursor) is discarded for each section. | §10.4; `streaming_on_demand_fetch` | `Stale(stored, till)` in `src/runtime/storage.cpp` | none | IMPL-ONLY | Test: in-place SPLIT_UPDATE to cursor N, then a stale `/splitChanges` for N-1. The storage must keep N. Do the same for rbs. P1 |
| E4 | `Cache-Control: no-cache` is sent only on streaming-triggered fetches, never on the initial sync or polls. | §10.2; `streaming_on_demand_fetch` | `FlagOptions(till)` returns `FetchOptions{true, till, sets}`. The flag fetch always sends the header. Memberships send it only for push-triggered fetches (`segment_feed.cpp`). | `runtime_sync_test.cpp:117` asserts the header on the initial fetch, which is the opposite of Dart. | GAP | Pass `cache_control=true` only from the push and on-demand paths. Flip the L117 assertion. Add a poll-cycle assertion. P1 |
| E5 | Failed data fetches log at ERROR. 401 and 403 are visible in the log. | §10.5; `auth_failure_log_level` | `sync.cpp` and `api.cpp` error paths | none | IMPL-ONLY | Capture logs against a 401 mock. Assert ERROR and the status. P3 |
| E6 | Non-retryable 4xx (other than 429 and 408) are not retried. 414 is handled. | §10.5 | The initial sync retries every `SyncError`. 414 is special-cased. | `runtime_sync_test: sync_uri_too_long_is_not_retried` | GAP | Treat 4xx as permanent apart from 408 and 429. Test with a 403 on `/splitChanges`. P3 |
| E7 | Client-side polling defaults to 60 s. There is no 30 s minimum. An explicit value wins. | §14; `config_defaults` | `ClientSideFlavor::DefaultPollRate`; `Sanitize` | `sdk_test: sdk_polling_default_is_60s_on_both_flavors_and_an_explicit_value_wins`; `runtime_flavor_test` | COVERED | none |
| E8 | A non-positive rate falls back to the default. | §14 | `Poll` clamps with `std::max(rate, Millis(1))` (`sync.cpp`). Zero or negative becomes a 1 ms busy loop. | none | GAP | In `Sanitize`, replace non-positive with the default (and log a warning). Test with 0 and -1. P1 |
| E9 | `impressionsRefreshRate` is not clamped client-side. Non-positive falls back to the default. The minimum applies to the server flavor only. | §14 | `SanitizeImpressionsRefreshRate` (`src/runtime/config.cpp`) clamps to 60 s or 1 s for every flavor, with no warning. | `runtime_flavor_test` (rates) | GAP | Skip the clamp for the client-side flavor, or log. Test 1 s optimized on client-side. P3 |
| E10 | `sync_enabled=false` fetches once and never polls or streams (SINGLE_SYNC). | §14 | `Runtime::RunSync` | `runtime_delivery_test` (sync disabled syncs once and never polls) | COVERED | none |
| E11 | The flag-set filter is sent as `sets=` and applied to storage. | §10.1, §14 | `SplitsApi::Get` | `runtime_sync_test: sync_flag_sets_filter_is_sent_and_applied` | COVERED | none |
| E12 | Memberships are fetched per key, in LS and MS form. Keys added later are fetched in the background with retry. A removed key's memberships are dropped. | §10.3, §8.5 | `ClientMemberships`, `KeyMemberships` (`segment_feed.cpp`) | `runtime_keys_test`; `client_side_api_test` | COVERED | none |
| E13 | On-demand fetch retry and CDN bypass with `till`. The flag path uses 10 retries, a 10 s base and a 60 s cap, then a bypass fetch. | §10.2, §11.5; `streaming_on_demand_fetch` | `AttemptFlagSync`; on-demand config (cap 60 s). Memberships use 6 attempts, bypass from the third. | `runtime_sync_test: sync_on_demand_fetch_bypasses_cdn_when_till_not_reached`; `runtime_device_push_test` (bounded and unbounded fetch) | FIXED | Flag cap is now 60 s like Dart. Memberships max 6 vs Dart's is still unaligned. P3 |

## 6. Streaming (SSE)

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| F1 | Streaming starts only after the initial sync. Polling is the fallback. | §8.1, §11 | `Runtime::RunSync` | `runtime_push_test: push_streaming_stops_polling_and_applies_instant_updates` | COVERED | none |
| F2 | The auth request is `GET /v2/auth?s=1.3&users=k1&users=k2`. A JWT is decoded for channels. `pushEnabled=false` means poll only. | §11.2 | `AuthApi`, `ClientSideFlavor::AddAuthQuery` | `runtime_device_push_test` (auth with `users=`); `runtime_push_test: push_disabled_*` | COVERED | none |
| F3 | The SSE URL carries the channels, token, `SplitSDKVersion` and `SplitSDKClientKey`. | §11.3 | `ClientSideFlavor` stream path | `runtime_flavor_test: flavor_streaming_path_and_parameters_follow_the_product` | COVERED | none |
| F4 | The token is refreshed proactively at exp minus 10 min. A short-lived token is handled. A change of served keys reconnects. | §11.4; `streaming_token_refresh` | `SseSession` (`src/runtime/push.cpp`) | `runtime_push_test: push_token_is_refreshed_before_it_expires`, `push_short_lived_token_*`; `runtime_device_push_test` (keys covered) | COVERED | none |
| F5 | A reactive token error (40140–40149) re-authenticates. Reconnect backoff is 1 s to 30 min. | §11.4; `streaming` (401 token error) | `AblyError::IsRetryable` | `runtime_push_test: push_retryable_errors_and_disconnects_reconnect` | COVERED | none |
| F6 | Occupancy 0 falls back to polling. Recovery makes a catch-up fetch. | §11.6 | `Occupancy` handler | `runtime_push_test: push_occupancy_and_control_switch_*` | COVERED | none |
| F7 | CONTROL STREAMING_PAUSED, RESUMED and DISABLED. | §11.6 | `ParseControlType` (`src/core/push.cpp`) | `runtime_push_test` (control switch) | COVERED | Add an explicit DISABLED case. P3 |
| F8 | CONTROL STREAMING_RESET triggers re-authentication and a reconnect. | §11.6 | `ParseControlType` does not know RESET. It throws a `ParseError` and `HandleEvent` logs "error parsing event" at ERROR and ignores it. | none | GAP | Add `kStreamingReset`: close the session, invalidate the token, re-auth and reconnect. Test through the SSE mock. P1 |
| F9 | Unknown notification types (for example EVALUATIONS_UPDATE) are ignored quietly. | §11.7 | A ParseError is logged at ERROR and the event is ignored. | none | IMPL-ONLY | The behaviour is safe but noisy. Downgrade unknown types to debug. Test that the stream stays up. P3 |
| F10 | SPLIT_UPDATE and RB_SEGMENT_UPDATE apply in place (gzip, zlib, plain). A malformed or unknown compression falls back to a fetch. SPLIT_KILL kills locally, then fetches. | §12.2; `streaming_compression`, `streaming_in_place_update` | `ApplyInstantUpdate`, `DecodePayload` | `runtime_push_test: push_updates_without_payload_fetch_and_kill_and_segment_updates_apply`, `push_payloads_decompress_and_are_capped` | COVERED | none |
| F11 | The base64 payload accepts input with or without `=` padding. | §12.2 | `DecodePushBase64` pads the input before decoding, so both forms work. | `core_push_test: push_payloads_accept_padded_and_unpadded_base64` | FIXED | Token-claims path stays strict. |
| F12 | Membership strategies 0–3, with bitmap low 32 bits, a key list compared as 64-bit decimal strings, the murmur128 hash and the delay jitter. | §12.3 | `src/core/push.cpp` (`MembershipDelay`, parse); `src/runtime/segment_feed.cpp` | `runtime_device_push_test` (murmur128 hash, bitmap, key lists above 2^53, compressions) | COVERED | Import the spec's known-answer vectors (Appendix A.3, B.2) verbatim. P2 |
| F13 | A membership notification goes only to the affected key. | §12.3 | `ClientMemberships`, `KeySink` | `runtime_device_push_test: device_streaming_covers_every_served_key_and_routes_updates_by_key` | COVERED | none |
| F14 | A 401 or 403 from auth stops streaming for the session (SINGLE_SYNC). | §11.2 | A 4xx from auth (other than 408 and 429) stops streaming and the SDK keeps polling at the normal rate; then it makes ONE fresh auth attempt per hour (not exponential), resuming streaming if the key is accepted again. 408, 429, 5xx and network errors keep the backoff. `pushEnabled=false` is final. JS has no recovery; Dart does not retry. | `runtime_push_test: push_auth_client_errors_are_not_retried_and_polling_continues`, `push_auth_rejection_recovers_when_the_key_is_accepted_again`, `push_auth_rejection_retries_once_per_interval` | INTENTIONAL-DIFFERENCE | none: an intentional extra, closer to Dart's SINGLE_SYNC recovery spirit than a permanent stop. The interval is an internal seam (`RuntimeConfig::auth_recovery_interval`), not a public option. |
| F15 | `streaming_enabled=false` means polling only. | §14 | `Runtime::RunSync` | `runtime_device_push_test: device_streaming_can_be_turned_off` | COVERED | none |

## 7. Recorders, impressions, events, consent

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| G1 | Impression modes OPTIMIZED (default), DEBUG, NONE. They carry `SplitSDKImpressionsMode` and DEBUG sends `pt`. | §13.1–13.4; `impressions`, `none_mode_recorder` | `ImpressionsManager`; `senders.cpp`; `http.cpp` | `core_impressions_test` (mode behaviours); `runtime_recorder_test`; `runtime_delivery_test` | COVERED | none |
| G2 | The dedupe observer and impression counts. NONE sends counts and unique keys. | §13.3 | `Counter`, `UniqueKeys` | `core_impressions_test` (none-mode counts and unique keys); `runtime_recorder_test: delivery_unique_keys_cs_bulks_group_features_by_key` | COVERED | none |
| G3 | `impressionsDisabled` per flag: no impression, but counts and unique keys. | §13.4 | `ImpressionsManager` routes disabled flags to NONE. | `core_impressions_test: impressions_manager_routes_disabled_flags_to_none_mode` | COVERED | none |
| G4 | The impression listener is called once per impression, even for disabled flags and NONE mode, but not when consent is declined. A throwing listener is caught. | §13.6 | `Dispatcher` listener lane (bounded) | `sdk_test: sdk_ready_event_and_impression_listener`; `runtime_device_test: user_consent_declined_records_nothing_and_the_listener_hears_nothing`; `host_safety_test` (throwing callbacks) | COVERED | none |
| G5 | Consent: GRANTED, DECLINED (drops everything, evaluation still works), UNKNOWN (queues but does not send; GRANTED then flushes; DECLINED drops). It applies to all clients. | §7.2; `consent_declined_retained_batch` | `Recorder::set_consent`, `DiscardUserData` | `runtime_device_test: user_consent_declined_*`, `user_consent_unknown_queues_until_granted_and_declined_discards` | COVERED | none |
| G6 | DECLINED drops a batch already retained for retry. | §7.2; `consent_declined_retained_batch` | `DiscardUserData` clears `failed_impressions_` and `failed_events_`. | none | IMPL-ONLY | Mock the server to fail one POST, decline consent, then re-grant and flush. Assert nothing is re-sent. P2 |
| G7 | Events: flush when the queue reaches the bulk size (5000), and flush on destroy. | §13.5; `events` | `Recorder::AdmitEvent`, `RunPeriodic` | `runtime_delivery_test: delivery_full_queue_flushes_early*`, `delivery_destroy_flushes_everything_in_python_format` | COVERED | none |
| G8 | Defaults: events push 60 s, events queue 500, impressions queue 30000. | §14; `config_defaults` | `Config`: events push 10 s, events queue 10000, impressions queue 10000. | `runtime_flavor_test` (recording limits) | GAP (by design) | `docs/client-side-parity.md` covers it. Confirm the numbers against the other client SDKs. P3 |
| G9 | Recorder retry: retain the batch once, then drop it with a warning. A 4xx is dropped. | §13.7; `recorder_retry` | A failed bulk in a periodic run comes back first (bounded) and is retried once on the next run, then dropped with a warning. A permanent 4xx is dropped at once. Destroy/Flush keep failures queued. | `runtime_recorder_test: recorder_failed_bulks_come_back_first_and_are_bounded`; `runtime_delivery_test: delivery_permanently_rejected_bulk_is_dropped*` | COVERED | none (matches Dart and JS) |
| G10 | Unique-keys (CS) payload `{"keys":[{"k","fs"}]}` goes to `/v1/keys/cs`. Count and key rates are 30 min and 15 min. | §13.4 | `ClientSideFlavor::ClientUniqueKeys`; `RuntimeConfig` rates | `runtime_flavor_test`; `runtime_delivery_test` | COVERED | none |

## 8. Lifecycle

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| H1 | Factory destroy: mark clients destroyed, stop sync, stop timers, flush all recorders, dispose. It is idempotent. | §8.6; `readiness_lifecycle` | `Inner::Destroy`, `Runtime::stop` (stop sync, join, flush within `flush_timeout`) | `runtime_delivery_test: delivery_destroy_flushes_everything_in_python_format`; `host_safety_test` (concurrent destroy) | COVERED | none |
| H2 | A concurrent `destroy()` waits for the in-flight final flush. | §8.6 | The second caller logs "Factory already destroyed." and returns at once. | `host_safety_test` (safety only) | GAP | Make the second caller wait on a shared future. Test: a slow flush where both callers return only after it completes. P2 |
| H3 | Destroy during the initial sync leaves no timers or threads. | §8.6 | `Runtime::stop` | `runtime_sync_test: sync_stop_interrupts_the_initial_retry_loop`; `runtime_delivery_test: delivery_stop_before_start_and_twice_is_safe` | COVERED | none |
| H4 | `client.destroy()` marks only that client destroyed and flushes. Destroying the main client leaves the factory operational. A destroyed client stays destroyed. | §8.5; `factory_hardening` | `SplitClient::Destroy` calls `RemoveKey` with no flush. Destroying the first key only logs an Info line. | `client_side_api_test: destroying_a_client_stops_serving_its_key_and_leaves_the_others` | GAP (by design) | Documented difference. Decide on a final flush for non-first clients. P2 |
| H5 | `flush()` is non-destructive and completes when the POSTs finish. On a destroyed client it does nothing. | §7 | `Factory::Flush(timeout)` | `runtime_device_test: flush_sends_queued_data_and_keeps_the_sdk_running` and deadline variants | COVERED | A removed-key client's `Flush` still flushes the whole factory. Harmless. P3 |
| H6 | Post-destroy calls: control, track false, and an ERROR log. | §16 | `Inner` guards | `sdk_test: sdk_destroyed_factory_returns_control`; `host_safety_test` | COVERED | none |

## 9. Config, headers, versioning, misc

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| I1 | Service endpoint overrides, and proxy mode. | §14 | `ServiceUrls`, `FromSplitProxy` | the `runtime_*` tests use them throughout; `runtime_sync_test` (1.1 proxy fallback) | COVERED | none |
| I2 | Headers: Bearer auth, `SplitSDKVersion`, `SplitSDKImpressionsMode`. Client-side never sends the machine IP or name. | §10, §13; `client_side_commons_wiring` | `http.cpp`, `senders.cpp` | `runtime_http_test: http_sends_sdk_headers_and_keeps_reserved_ones`, `http_metadata_skips_machine_when_ip_unknown`, `http_device_rejects_zero_response_limit_and_never_sends_machine_identifiers` | COVERED | none |
| I3 | SDK version format is `dart_st-x.y.z` for client-side and `dart_mt-…` for server-side. | §19 | `sdk_version = "cpp-" + Version()`, and `Version()` is `0.0.0` for both flavors. | `version_test` asserts `0.0.0` | GAP | Decide on a per-flavor prefix and real version injection (CMake). Check what the backend and telemetry expect. P2 |
| I4 | Log level (`logLevel`, default none). Messages follow JS levels. | §14, §16 | A `Logger` callback, default warn and error to stderr. No level setting. | `runtime_*` log captures | N/A | A C++ design choice (Python and Rust heritage). Level mismatches are listed in B12 and C9. |
| I5 | The SDK key is validated: trimmed, non-empty. | §16 | `ValidateFactoryInstantiation` | `core_validation_test: validate_factory_and_flag_sets` | COVERED | none |
| I6 | Telemetry. | Dart: reserved, not implemented | `runtime_telemetry` | `runtime_telemetry_test` | N/A | C++ extra. |
| I7 | Localhost and offline mode. | Not in the Dart spec | `Localhost` runner | `conformance/cases/localhost` (11 cases) | N/A | C++ extra, covered only if the conformance suite is wired (X1). |
| I8 | The `SplitSDKClientKey` and other client-side-only query parameters. | §11.3 | `ClientSideFlavor` | `runtime_flavor_test` | COVERED | none |

## 10. Engine and cross-SDK fixtures

| # | Behaviour | Dart ref | C++ impl | C++ test | Status | Suggested test or fix |
|---|---|---|---|---|---|---|
| X1 | The shared evaluation, impression, SSE, localhost and validation suites run in CI. | n/a | `CMakeLists.txt:16` defaults `SPLIT_CONFORMANCE_DIR` to `../rust-client/conformance`. Next to `comes-check/cpp-client` that path does not exist, so a fresh configure warns and skips `split_conformance`. | `conformance/*`, only when the dir is set. The existing build dirs cache `/Users/mayank/intent/workspaces/later-add/rust-client/conformance`. | GAP | Fix the default (vendor the suite, or require `-DSPLIT_REQUIRE_CONFORMANCE=ON` in CI). P1 |
| X2 | The Dart shared fixtures run through the C++ client-side flavor. These are `basic_evaluation_suite` (6 cases), `engine_features_suite` (11) and `matchers_suite` (59), 76 cases in all, with expected impressions `{k,t,m,c,r,b}`. | `packages/e2e/test/shared_evaluation_test.dart`, `shared_data/*` | The engine is in `src/core`. | none. `grep` finds no reference to `shared_data` or `matchers_suite` in `tests/` or `docs/`. | GAP | See run-next 3.1. P1 |
| X3 | Engine: matchers, semver, rule-based segments, prerequisites, bucketing (murmur3 vectors). | §9 | `src/core` | `core_evaluator_test`; conformance `evaluation/*` (about 250 cases) | COVERED | none |
| X4 | Large-segment membership matcher for client-side. | §9 | `core` matchers with `KeyMemberships` | `core_evaluator_test`; `runtime_device_test` | COVERED | none |

---

## Summary counts

| Status | Rows |
| --- | --- |
| COVERED | 55 |
| IMPL-ONLY | 12 |
| GAP | 23 (5 of them "by design") |
| N/A | 8 |
| Total | 98 |

P1 items: B13, A4, E3, E4, E8, F8, X1, X2.

---

## Run next

### 1. Missing tests to write (impl exists, nothing asserts it)

1. **E3, stale cursor.** In-place SPLIT_UPDATE to N, then a stale `/splitChanges` for N-1. Storage keeps N. Do the same for rbs. File: `tests/runtime_push_test.cpp`.
2. **B14, NONE-mode not-ready key.** Evaluate before READY with `impressions_mode=NONE`. Assert the `/v1/keys/cs` POST. File: `tests/client_side_api_test.cpp`.
3. **B6, UPDATE routing.** A flag change fires UPDATE on every key. A membership change on key A leaves key B silent. Payload shape. File: `tests/client_side_api_test.cpp`.
4. **G6, retained batch under consent.** Fail one impressions POST, decline consent, re-grant, flush. Nothing is re-sent. File: `tests/runtime_device_test.cpp`.
5. **A2, factory-level key validation.** Keys of 0, 250, 251 chars and whitespace. Assert NoOp versus live and the mock request count. Also assert that NoOp factories and NoOp clients send no requests (A1, A9).
6. **B9, PII in READY logs.** Capture `Config::logger` at debug level. The matching key must not appear.
7. **C3, client-side by-flag-set.** Flags with sets, valid and invalid set names, impressions.
8. **F12, spec vectors.** Import the spec's known-answer vectors (Appendix A.3, B.2) verbatim.
9. **E5, E7 variants.** A 401 on `/splitChanges` logs at ERROR. A poll cycle sends no `Cache-Control` (after the E4 fix).
10. **F7, F9.** A CONTROL DISABLED case. An unknown notification type does not drop the stream.
11. **C6, C9, B7.** Property validation on evaluation options. The destroyed-manager log text. A no-op membership refetch emits no UPDATE.

### 2. Real behaviour gaps to fix or decide on

1. **B4, `readyTimeout` for a NoOp factory or client.** `Config::ready_timeout` exists and works for real factories (B3, covered). A NoOp inner should also fire TIMEOUT after it.
2. **E4, `Cache-Control`.** Send `no-cache` only on streaming-triggered or bypass fetches. `FlagOptions` currently sends it always, and `runtime_sync_test.cpp:117` asserts that.
3. **F8, STREAMING_RESET.** Re-authenticate and reconnect instead of logging a parse error.
4. **B13, by-flag-set before READY.** Return `{}` and record nothing when the client is not ready.
5. **E8, non-positive rates.** Fall back to the default instead of a 1 ms busy loop. Check E9 (impressions rate clamp on client-side).
6. **A4, key trimming, and A3, bucketing-key validation at `client(Key)`.** First decide the cross-SDK rule, because the conformance suite follows Python (untrimmed).
7. **H2 and H4, lifecycle.** A concurrent destroy waits for the flush. Decide whether a non-first `client.Destroy()` flushes, and whether a destroyed handle stays destroyed (A6).
8. **I3, SDK version.** A per-flavor prefix and real version injection.
9. **X1, conformance wiring.** Fix the CMake default.
10. Lower priority: B11 (`c` omitted for not-ready), B12 (WARN level), E2 (one fetch per cycle), E6 (4xx taxonomy), F11 (unpadded base64), G8 and G9 (defaults, retry shape), C10 (`SplitView.treatments`), E13 (on-demand numbers).

### 3. Cross-checks against Dart and other SDK repos

1. **Run the Dart shared fixtures through the C++ client-side flavor (X2).**
   - Location: `/Users/mayank/Documents/fme-repos/dart-client/packages/e2e/test/shared_data/{basic_evaluation_suite,engine_features_suite,matchers_suite}`.
   - Each suite has `split_changes.json` (1.3 `ff` and `rbs` format), `segments/*.json` and `test_cases.json` (76 cases).
   - Each case has: method (`getTreatment` or `getTreatmentWithConfig`), key, bucketingKey, attributes, expectedTreatment, expectedConfig, and `expectedImpression {k,t,m,c,r,b}`.
   - Harness: add `tests/shared_dart_fixtures_test.cpp` with the mock server in `tests/mock_server.*`.
   - Serve `/splitChanges` from `split_changes.json`.
   - Serve `/memberships/{key}` computed from the `segments/*.json` `added` lists.
   - Use `user_c` as the init key, as Dart does, and create one client per case with `factory.client(Key{matching, bucketing})`.
   - Assert the treatment and config, and the impression via the listener.
   - Reference runner: `shared_evaluation_test.dart` with `helpers/mock_backend.dart` (`stubFromFixtures`).
2. **Make the existing conformance suite run (X1).**
   - The suite is at `/Users/mayank/intent/workspaces/later-add/rust-client/conformance`.
   - Contents: `cases/evaluation` (about 252 cases), `impressions` (9), `localhost` (11), `sse` (18), `validation/public_api.json` (64), and murmur vectors.
   - Fix the `SPLIT_CONFORMANCE_DIR` default, or configure with `-DSPLIT_REQUIRE_CONFORMANCE=ON`.
   - Do not touch `build-dev`, `build-rel` or `build-of`. Use a fresh build dir.
3. **Reconcile key trimming (A4).** Run the same key cases through Dart and the conformance suite. The two disagree today.
4. **Port Dart e2e scenarios as mock-server tests.** Names refer to `packages/e2e/test/*_e2e_test.dart`:
   - `per_client_readiness`, `not_ready_impression`, `readiness_lifecycle`
   - `streaming_compression`, `streaming_poll_fallback`, `streaming_on_demand_fetch`, `streaming_in_place_update`
   - `recorder_retry`, `consent_declined_retained_batch`, `factory_hardening`
5. **Other SDK repos.**
   - `go-client`: `testdata/` (for example `splits_prereq.json`, `rule_base_segments*.json`, `streaming-auth-*.json`).
   - `java-client`: `client/src/test/resources`.
   - Neither repo has a cross-SDK `testSuite` or matcher fixture set. They hold ad-hoc `splits*.json` and `segment*.json` files.
   - Use them as extra inputs for rule-based segments, prerequisites and streaming auth, not as parity references.
