# Client-side SDK: conformance with the documentation

Review of the merged C++ client-side SDK (`client_side::SplitFactory`, `cpp_st-`) against:

- the Harness Developer Hub pages for the client-side SDKs (JavaScript, Browser, Android, iOS, Flutter, Dart);
- the Confluence pages "Harness FME SDK Basics", "SDK events", "Thin clients SDK spec - Milestone 1", "SDK Spec template", "Client Side User Consent", "Client SDKs Single Sync" and "C++ client SDK: approaches, trade-offs and estimate";
- the Dart client source (`dart-client/packages/*/lib`) where the documents are silent.

Branch `feature/FME-21869-dart-parity-client-api`. This was a read-only review. The verdicts rest on the C++ source (not on `ARCHITECTURE.md` or the other docs). I ran two existing tests (`sdk_layer_ready_timeout_is_per_key_on_a_client_side_factory`, `events_are_per_key`); both passed. I did not run the rest. "Test" names are the `SPLIT_TEST` names found in `tests/`. Line numbers are as of this working tree.

Verdicts: **MATCH**, **INTENTIONAL-DIFFERENCE** (a reason is written in the note), **GAP**.

## 1. Conformance table

### 1.1 Factory, clients and keys

| # | Behaviour | Doc source | C++ implementation | C++ test | Verdict | Note |
|---|---|---|---|---|---|---|
| 1 | Client-side SDK is bound to one key per client, with an optional bucketing key | SDK Basics; HDH JS/Browser "Instantiate the SDK" | `include/split/types.hpp` `Key`; `src/sdk/client_side.cpp` `SplitClient` (key_) | `client_side_clients_are_bound_to_their_key` | MATCH | |
| 2 | `factory.client(key)` creates more clients that share the factory (no hard limit, 1-2 recommended) | HDH JS "no limitation, we recommend 1 or 2" | `src/runtime/key_registry.hpp:19` `kMaxKeys = 100`; `key_registry.cpp:13`; `inner.cpp:358-377` (error text at :374) | `key_registry_stops_at_its_limit` | INTENTIONAL-DIFFERENCE | Each key costs memberships polling and a stream subscription on a device. The 101st key gets the NoOp client and an error log. Documented in `client_side.hpp:42` and `docs/client-side-parity.md` row 1; README names the cap. |
| 3 | Asking for the same key again returns a client on the same state | JS docs (one client per key); Dart `factory.client(key)` caches | `client_side.hpp:157`; `inner.cpp:358-377` | `sdk_layer_a_destroyed_key_asked_for_again_is_served_again` | MATCH | The registration is keyed by matching key only, so two `Key(m, b1)` / `Key(m, b2)` handles share readiness and memberships. Each handle keeps its own bucketing key for evaluation. Dart makes one client per `m#b`. Not documented, harmless. |
| 4 | Invalid key gives a NoOp client, an ERROR log, and never throws | SDK Spec template (never throw); Dart spec §16 | `inner.cpp:58-66` `ValidIdentity`, `inner.cpp:352` `SharedNoOp`; `client_side.cpp` `SplitFactory::client` | `sdk_layer_invalid_keys_share_one_noop_client_and_each_logs_an_error`; `an_invalid_key_gets_a_client_that_does_nothing` | MATCH | One shared NoOp inner for all invalid keys (verified at `inner.cpp:352-356`). |
| 5 | Key max 250 chars, for both the matching and the bucketing key | Task brief (Thin spec / HDH validation) | `src/core/validation.cpp:15,145-150,190-211` | `sdk_layer_client_validates_the_matching_and_the_bucketing_key`; `validate_limits_are_inclusive_at_their_edges` | MATCH | 250 is accepted, 251 rejected. C++ counts code points. JS/Dart count UTF-16 units, so astral characters (emoji) differ. Only matters at the edge. |
| 6 | Over-250 key evaluates to `control`, logs an error and records no impression | Task brief | `core/client.cpp:130-133,138` (invalid path never reaches `impression()`); `inner.cpp:624` `AcceptsKey` | `sdk_layer_a_key_over_250_characters_evaluates_to_control_and_records_nothing` | MATCH | |
| 7 | Whitespace in keys is trimmed (Dart `validateKey`, spec §16) | Dart source | `validation.cpp:97-100,190-211` keep the key as is; `client_side.hpp:39` | `validate_key_rules` (`core_validation_test.cpp:43`) | INTENTIONAL-DIFFERENCE | Decision: keep no trim. HDH is silent; Dart trims (`"  a "` becomes `"a"`); C++ treats them as different keys, and whitespace-only is empty. Trimming would silently change which user a key buckets as. Documented with the reason in `client_side.hpp` (Keys) and the README section "Where the client-side SDK differs". |
| 8 | Empty bucketing key is invalid | Dart `validateKey` | `validation.cpp:196-203` | `sdk_layer_factory_creation_rejects_an_invalid_bucketing_or_matching_key` | MATCH | |
| 9 | Non-string key is converted with a warning | Dart spec §16 | `validation.cpp:132-142` `CheckCanConvert` | `input_py_str_and_repr` | MATCH | The public C++ API takes `std::string`, so only the core path can see a number. |
| 10 | `Create` never throws; an invalid key or config returns a factory that does nothing | SDK Spec template; Dart | `inner.cpp:70-95,114-157`; `client_side.cpp` `Create` | `create_never_throws_and_a_failed_factory_does_nothing`; `sdk_layer_factory_creation_rejects_an_invalid_bucketing_or_matching_key` | MATCH | `TryCreate` returns the error without throwing. |
| 11 | Evaluating a key the factory does not serve gives `control` | Dart (dead client returns control) | `inner.cpp:624-630` | `destroying_a_client_stops_serving_its_key_and_leaves_the_others` | MATCH | Error log, no impression. |
| 12 | `client.destroy()` | JS/Android/iOS docs: destroys the factory. Thin spec: destroys the target. Dart: kills that client and flushes | `inner.cpp:391-395` `DestroyKey` (flushes the whole recorder, then removes the key); `client_side.cpp` `SplitClient::Destroy` | `sdk_layer_destroying_a_non_first_client_flushes_its_pending_data_first` | INTENTIONAL-DIFFERENCE | Destroys only that key. On the first key it is a logged no-op. Documented in `client_side.hpp:116-119`. |
| 13 | A destroyed client stays dead | Dart caches the dead client | `inner.cpp:358-377` re-adds the key | `sdk_layer_a_destroyed_key_asked_for_again_is_served_again` | INTENTIONAL-DIFFERENCE | Documented in `client_side.hpp`; handles of one key share a registration, so an old handle revives. |
| 14 | `factory.destroy()` flushes, then every evaluation returns `control` and manager methods return empty | HDH JS/Android/iOS/Flutter; Thin spec | `inner.cpp:452-491` | `sdk_destroyed_factory_returns_control`; `sdk_destroy_delivers_queued_impressions_before_stopping`; `host_every_method_is_safe_after_destroy` | MATCH | |
| 15 | Destroy: idempotent, other callers block until the first finishes; flush is bounded by `flush_timeout` (default 5 s) | Task brief (C++ rule, docs silent) | `inner.cpp:445-491`; `config.hpp:130` | `sdk_layer_a_second_concurrent_destroy_waits_for_the_first_flush`; `delivery_flush_on_destroy_is_bounded_by_timeout`; `host_destroy_from_many_threads_at_once_is_safe` | MATCH | |
| 16 | Destroy attempts to flush events and telemetry (and stops sync) | Thin spec "destroy() must attempt to flush" | `inner.cpp:452-491`; `runtime.cpp` `stop` | `delivery_destroy_flushes_everything_in_python_format` | MATCH | Telemetry flush at destroy is not separately asserted. |
| 17 | Destroy with consent UNKNOWN loses the unsent data | Client Side User Consent | `inner.cpp:494-503`; `delivery.cpp:118,150,182,208` skip when not Granted | `consent_unknown_then_declined_discards_the_retained_batch_for_good` | MATCH | Verified by reading; the test covers UNKNOWN then DECLINED, not a destroy while UNKNOWN. |
| 18 | The public API never throws (constructor type errors excepted) | SDK Spec template | `inner.cpp:600-621` (catch-all in `Evaluate`, `Track`) | `host_hostile_input_never_throws_from_evaluation`; `host_client_hostile_input_never_throws` | MATCH | `BlockUntilReady` throws `SdkError` on timeout. That is an extra, not a documented API. |
| 19 | A failing handler does not stop the other handlers or the SDK | SDK events spec | `src/sdk/dispatcher.cpp` handler delivery | `handlers_run_in_registration_order_and_a_throwing_handler_does_not_stop_the_others`; `host_client_throwing_callbacks_do_not_escape_or_stop_the_sdk` | MATCH | |

### 1.2 Readiness and events

| # | Behaviour | Doc source | C++ implementation | C++ test | Verdict | Note |
|---|---|---|---|---|---|---|
| 20 | Readiness is per client: flags synced and the client's own memberships loaded | SDK Basics; SDK events "Client side" | `inner.cpp:328-350` `OnFlagsReady`, `OnMembershipsLoaded`; `inner.cpp:412-416` | `a_key_is_not_ready_until_its_own_memberships_arrive` | MATCH | |
| 21 | SDK_READY fires once; a late subscriber is called at once (replay) | SDK events Appendix 1; Dart futures | `src/core/events.cpp:28,49` | `once_only_events_replay_to_a_handler_registered_after_they_fired`; `events_ready_fires_once_and_a_late_handler_is_called_at_once`; `sdk_registering_after_ready_calls_the_handler_once` | MATCH | HDH JS says a listener attached afterwards is never triggered. The SDK events spec and Dart say replay. C++ follows the spec. The replay rules (what, to whom) and the JS difference are documented in `client_side.hpp` `On()` and the README. Each late handler is replayed alone. |
| 22 | SDK_UPDATE needs READY first, repeats, and is not replayed | SDK events | `events.cpp:12-23,51` | `events_update_needs_readiness_and_then_fires_every_time`; `sdk_update_does_not_replay_to_a_late_handler_but_is_delivered_afterwards`; `a_key_hears_no_update_before_its_own_ready` | MATCH | |
| 23 | Membership change updates only that key's client; flag, kill and RBS changes update every client | SDK events "Client side"; Dart settled decision | `dispatcher.cpp:240-261` (`Sink` all scopes, `KeySink` one scope) | `a_membership_change_updates_only_its_key_and_a_flag_change_updates_every_key`; `device_streaming_routes_large_segment_updates_by_key_and_kills_reach_every_key` | MATCH | |
| 24 | SDK_READY_TIMED_OUT fires once, is suppressed by READY and does not stop initialization | SDK events; Thin spec; HDH | `events.cpp:50,73-75`; `inner.cpp:418-423` | `sdk_layer_ready_timeout_fires_without_a_waiter_and_initialization_goes_on`; `sdk_layer_ready_timeout_does_not_fire_after_ready`; `events_timeout_fires_once_and_never_after_readiness` | MATCH | |
| 25 | A late TIMED_OUT handler is replayed only while the SDK is not ready | SDK events | `events.cpp:50` | `events_timeout_handler_added_late_is_called_only_if_the_sdk_never_became_ready` | MATCH | |
| 26 | `readyTimeout` default 10 s | HDH JS/Flutter; Thin spec; Dart | `config.hpp:140` | `sdk_layer_the_default_ready_timeout_is_ten_seconds` (asserts `Config{}.ready_timeout == 10 s` without waiting) | MATCH | Pinned by a test; no 10 s wait. |
| 27 | `readyTimeout` runs per key. A late key gets the time left to the factory's deadline, or a full window if that passed | Dart `ClientReadiness` | `inner.cpp:397-410` | `sdk_layer_ready_timeout_is_per_key_on_a_client_side_factory` (run: ok) | MATCH | |
| 28 | `readyTimeout <= 0` turns the timeout off | Thin spec (-1 none); Flutter ("negative = none"); Dart | `inner.cpp:398` | `sdk_layer_a_non_positive_ready_timeout_never_fires` | MATCH | |
| 29 | The timer is cancelled by READY, by `Destroy`, and by removing a key | AGENTS rule "readyTimeout cancelled on READY and destroy" | `inner.cpp:386` (RemoveKey), `inner.cpp:469` (`Stop`), `inner.cpp:418-420` (skips when ready) | `sdk_layer_destroy_cancels_the_ready_timer_at_once`; `sdk_layer_ready_timeout_does_not_fire_after_ready` | MATCH | |
| 30 | `readyTimeout` unit is seconds | Thin spec; HDH; Dart | `config.hpp:140` is `Millis` | all `sdk_layer_ready_timeout_*` | INTENTIONAL-DIFFERENCE | C++ uses `std::chrono`. The value (10 s) is identical. |
| 31 | `WaitUntilReady` timeout also emits TIMED_OUT (the manager dedupes) | SDK events scenario "waitUntilReady timeout" | `inner.cpp:300-310` | `sdk_block_until_ready_timeout_is_recorded_and_fires_event`; `a_key_that_never_loads_times_out_alone` | MATCH | |
| 32 | A timeout fires even if the first key is ready from cache (suppressed only by READY) | SDK events / Thin config (`suppressedBy: SDK_READY`) | `inner.cpp:418-423`; `ScopeReady` uses real readiness | none | MATCH | The Flutter HDH page says TIMED_OUT fires only when there is no cache. Docs disagree with each other. C++ follows the spec and JS/Android. No test for the cache and timeout mix. |
| 33 | SDK_READY_FROM_CACHE fires once. With a cache it fires after the cache loads. Without a cache it fires just before READY | HDH JS/Android/iOS; Thin spec | `events.cpp:81-95`; `inner.cpp:203-220` | `events_ready_from_cache_comes_first_when_no_cache_was_loaded`; `events_ready_from_cache_fires_when_the_cache_loads_and_not_again_at_ready`; `device_cache_event_fires_with_ready_when_there_is_no_cache` | MATCH | The Flutter HDH page says no cache means no event. C++ follows JS, Android, iOS and the Thin spec. FROM_CACHE is attached to the first key only. For other keys it fires just before READY. |
| 34 | READY and READY_FROM_CACHE carry metadata `initialCacheLoad` and `lastUpdateTimestamp` | SDK events (Metadata) | `types.hpp` `EventMetadata::initial_cache_load` / `last_update_timestamp`; `inner.cpp` `ReadyMetadata`; `dispatcher.cpp` `ready_metadata` / `cache_metadata` (kept per scope, so a late handler gets them too) | `device_cache_ready_events_carry_the_initial_cache_load_and_last_update_metadata`; `once_only_events_replay_to_a_handler_registered_after_they_fired`; `sdk_ready_event_and_impression_listener` (localhost) | MATCH | Per the SDK events page (QA scenarios A1 and A2): no cache means both events carry `initialCacheLoad = true` and no timestamp; a warm cache means both carry `false` and the time the cache was written. Only the first key is cached, so other keys report true and no timestamp. Localhost and consumer modes follow the page's "special modes" (`false`, no timestamp). Documented on `EventMetadata`. |
| 35 | SDK_UPDATE metadata type is FLAGS_UPDATE or SEGMENTS_UPDATE | SDK events | `types.hpp:115-119`; `dispatcher.cpp:240-261` | `sdk_localhost_refresh_fires_sdk_update_with_the_changed_flags` | MATCH | |
| 36 | SEGMENTS_UPDATE has an empty `names` list (names are flag names only) | SDK events "Memberships update ... names = []"; open question closed "No" | `dispatcher.cpp` `Sink` and `KeySink` pass empty names for `kSegmentsUpdated` | `a_membership_change_updates_only_its_key_and_a_flag_change_updates_every_key` now asserts empty names | MATCH | The segment names are no longer put in the event; `EventMetadata` documents it. |
| 37 | RBS-only change gives SEGMENTS_UPDATE with empty names. A flag (and RBS) change gives FLAGS_UPDATE with the flag names | SDK events | `dispatcher.cpp:240-247` | none found for RBS | MATCH | No test pins the RBS case. |
| 38 | Several callbacks per event are allowed (spec: unless a hard language limit) | SDK events "Delivery" | `dispatcher.cpp` `Scope::handlers` is a vector per event; `EventsManager::ReplaysToLateHandler` | `several_handlers_of_one_event_run_in_order_and_a_throwing_one_does_not_stop_the_rest`; `sdk_registering_after_ready_calls_each_handler_once`; `events_replay_to_a_late_handler_is_decided_per_event_and_state`; `once_only_events_replay_to_a_handler_registered_after_they_fired` | MATCH | Any number of handlers per event and scope, in registration order; a throwing handler is logged and the rest still run; an empty handler is still ignored; each late handler gets its own replay. Documented on `On()`. |
| 39 | After Destroy, registering a handler does nothing and old handlers are cleared | SDK events "Lifecycle" | `dispatcher.cpp:150-158`; `events.cpp` Destroy | `registering_a_handler_after_destroy_is_a_no_op`; `events_destroy_forgets_handlers_and_history` | MATCH | |
| 40 | Handlers run on a dedicated thread and cannot block the SDK | SDK events | `dispatcher.cpp` events thread; `client_side.hpp:102-105` | `sdk_stuck_listener_does_not_block_destroy`; `sdk_full_listener_lane_drops_impressions_and_keeps_control` | MATCH | |
| 41 | `IsReady()` is true only when SDK_READY has fired for the key | HDH (`isReady`, `isReadyFromCache` are separate); SDK events | `inner.cpp` `KeyReady` is `runtime_->IsReady()` plus the key's memberships; `StateFor` still lets the first key evaluate from the cache | `device_cache_client_is_not_ready_until_sdk_ready_even_though_it_evaluates_from_the_cache`; `a_key_that_never_loads_times_out_alone` | MATCH | From the cache `IsReady()` is now false until SDK_READY, as `WaitUntilReady` and the factory-wide `IsReady()` are; evaluation before ready is unchanged. Documented on `IsReady()`. |
| 42 | NoOp client: `whenTimeout` fires after readyTimeout; `whenReady` never completes | Dart `ClientReadiness` | `inner.cpp:537` `On()` is ignored on a NoOp; `WaitReady` returns false at once (`inner.cpp:301`) | `an_invalid_key_gets_a_client_that_does_nothing` | INTENTIONAL-DIFFERENCE | Recorded only in `docs/dart-parity-audit.md` B4. Not in `client_side.hpp` or README. Now also in `client_side.hpp` (Readiness timeout) and the README. |
| 43 | Evaluating before READY returns control (or fallback) and records a `not ready` impression | HDH; SDK Basics; Dart | `core/client.cpp:92-101` | `sdk_layer_flag_set_calls_before_ready_return_nothing_and_record_nothing` (counts 2 `not ready`) | MATCH | |
| 44 | Fallback treatments replace `control` | HDH; Thin spec | `core/client.cpp:35-37` | `sdk_fallback_treatment_replaces_control` | MATCH | |
| 45 | Flag-set calls before READY return an empty map, log a warning, record no impression | Dart `treatmentsByFlagSets` | `inner.cpp:649-656` | `sdk_layer_flag_set_calls_before_ready_return_nothing_and_record_nothing` | MATCH | |
| 46 | Flag-set calls after READY with no matching flag return an empty map and warn | Dart | `core/client.cpp:202-210` | `validate_factory_and_flag_sets` | MATCH | |
| 47 | Unknown flag after READY returns control, warns, records no impression | Dart | `core/client.cpp:76,143-145` | `core_evaluator_test.cpp:110` (label); `sdk_test.cpp:324` | MATCH | The "no impression" part is read from `impression()`, not asserted by name. |
| 48 | The first key evaluates from the cache before READY | HDH Android/iOS/JS (evaluate after FROM_CACHE) | `inner.cpp:432-443` | `device_cache_serves_the_next_start_before_the_network_is_ready` | MATCH | |
| 49 | Blocking until ready exists only on server-side SDKs | SDK Basics; Dart page "do not block your app" | `client_side.hpp:106-112` `WaitUntilReady`; `Factory::BlockUntilReady` | `sdk_block_until_ready_timeout_is_recorded_and_fires_event` | INTENTIONAL-DIFFERENCE | A C++ host has no app lifecycle or event loop. Documented in the header. |
| 50 | READY retries until it succeeds, with exponential backoff; polling then takes over | SDK Basics | `runtime/flavor.cpp:149` (client-side backoff ceiling 60 s with jitter); `runtime.cpp:150-168` | `sync_initial_sync_retries_until_success`; `sync_backoff_doubles_up_to_max`; `delivery_failed_initial_sync_recovers_through_polling`; `push_failed_initial_sync_becomes_ready_when_streaming_syncs` | MATCH | |

### 1.3 Synchronization and streaming

| # | Behaviour | Doc source | C++ implementation | C++ test | Verdict | Note |
|---|---|---|---|---|---|---|
| 51 | Client-side syncs `/splitChanges` and `/memberships/{key}`, not `/segmentChanges` | SDK Basics | `runtime/api.cpp:229` `MembershipsApi::Fetch`; `segment_feed.cpp` `ClientMemberships` | `device_factory_syncs_memberships_and_enforces_its_key`; `client_flavor_serves_and_authenticates_for_every_key_of_its_registry` | MATCH | |
| 52 | Streaming on by default; polling is the fallback | SDK Basics; HDH | `config.hpp:81`; `runtime.cpp:169`; `push.cpp:827-865` | `device_streaming_falls_back_to_polling_when_authentication_fails`; `push_occupancy_and_control_switch_between_streaming_and_polling`; `device_streaming_can_be_turned_off` | MATCH | |
| 53 | Streaming auth for the keys served (`users=`), path `sse` | Client-side streaming | `runtime/flavor.cpp:124-132` | `device_streaming_authenticates_for_the_key_and_takes_over_from_polling`; `device_streaming_covers_every_served_key_and_routes_updates_by_key` | MATCH | Only verified against a mock. See section 6. |
| 54 | Polling default 60 s client-side | HDH JS/Browser 60; Dart 60 | `flavor.cpp:144` | `sdk_polling_default_depends_on_the_flavor_and_an_explicit_value_wins` | MATCH | HDH mobile pages say 3600 s (features) and 1800 s (segments). C++ follows JS and Dart. |
| 55 | A non-positive rate falls back to the default; a positive rate is kept (no minimum client-side) | Dart settled decision | `runtime/config.cpp:39-69`; `flavor.cpp:145` | `rates_non_positive_values_fall_back_to_the_documented_defaults`; `rates_positive_values_are_kept_and_the_client_side_has_no_minimum` | MATCH | |
| 56 | Rate minimums apply to server-side only | Dart settled decision | `flavor.cpp:94` | `sdk_impressions_minimum_applies_to_the_server_side_flavor_only`; `rates_impressions_minimum_applies_to_the_server_side_only` | MATCH | |
| 57 | `impressionsRefreshRate` default: 300 s Optimized, 60 s Debug | HDH JS 300 | `runtime/config.cpp:32-35,52-57` | `rates_non_positive_values_fall_back_to_the_documented_defaults` | MATCH | |
| 58 | `impressionsQueueSize` 30000 (JS and mobile) | HDH JS/Browser/mobile | `config.hpp:96` is 10000 | `recorder_full_queues_drop_count_and_signal` | INTENTIONAL-DIFFERENCE | Memory on a device or set-top box. README:127 mentions the 10,000 default but gives no reason or comparison. Should be recorded in the header. Now documented with the JS and mobile figures on `config.hpp` and in the README. |
| 59 | `eventsQueueSize` 500 (JS) / 10000 (mobile) | HDH | `config.hpp:106` is 10000 | `recorder_full_queues_drop_count_and_signal` | INTENTIONAL-DIFFERENCE | Matches the mobile figure. Same documentation note as row 58. Now documented with the JS and mobile figures on `config.hpp` and in the README. |
| 60 | `eventsPushRate` 60 s (JS, Dart) / 1800 s (mobile); `eventsFirstPushWindow` 10 s (JS) | HDH | `config.hpp:98,102` (10 s, 0) | `client_events_first_push_window_sends_before_a_full_period` | INTENTIONAL-DIFFERENCE | A shorter push period gives data sooner on short-lived devices, and a 0 first-window is harmless with a 10 s period. Not explained in the header. Now explained on `config.hpp` and in the README. |
| 61 | `telemetryRefreshRate` default 3600 s, minimum 60 s | HDH JS 3600 | `src/sdk/config.cpp:181-185`; `runtime/config.cpp:65` | `telemetry_device_config_reports_membership_refresh_without_changing_server_shape` | MATCH | A value below 60 s falls back to 3600 s rather than clamping to 60 s. |
| 62 | `syncEnabled = false`: sync everything once at start, no auth, no streaming, no polling; submitters still run | Client SDKs Single Sync; HDH | `runtime.cpp:159-169` | `delivery_sync_disabled_syncs_once_and_never_polls` | MATCH | A late key added with `sync_enabled=false` is not tested (see section 6). |
| 63 | STREAMING_RESET: close, re-authenticate and reconnect | Dart `ControlReset`; JS | `push.cpp:281-310,845-856` | `push_streaming_reset_reauthenticates_and_reconnects`; `device_streaming_reset_reauthenticates_for_every_served_key_and_reconnects` | MATCH | The reset goes through the retryable-error path: `SyncAll`, polling, then `backoff_.NextWait()` before the stream restarts. A reset is not an error, so the wait grows on repeated resets. |
| 64 | `Cache-Control: no-cache` only on fetches a streaming notification triggered | Dart/JS; task brief | `runtime/sync.cpp:66-67` (`trigger == kStreaming`); `segment_feed.cpp:53,181`; `api.cpp:54-55` | `push_cache_control_is_sent_only_on_notification_triggered_flag_fetches`; `sync_cache_control_is_sent_only_on_streaming_triggered_flag_fetches`; `device_streaming_fetches_for_unbounded_and_bounded_updates_and_revalidates` | MATCH | `segment_feed.cpp:53` sets it always, but `SynchronizeOne` is reached only from `push.cpp:578` (server-side streaming). Memberships polling passes `false` (`segment_feed.cpp:247-255`). |
| 65 | No retry for 4xx; Thin spec lists 400/401/403/404/405/413/422/429 | Thin spec, "Retry policies" | `runtime/api.hpp:38` (`IsClientErrorStatus` = 4xx except 408 and 429) | `sync_client_errors_are_not_retried_by_the_initial_sync` (retries 408/429/5xx) | INTENTIONAL-DIFFERENCE | 429 and 408 are retried, like Dart `classifyStatus` (transient). The Thin spec is written for the remote-evaluator thin client. The reason is in `api.hpp` and the test comments only, not in the README or header. Now in the README, `client_side.hpp` and `api.hpp`. |
| 66 | 414 (URI too long) stops sync with an error and is not retried | Dart `classifyStatus` | `runtime.cpp:152-157` | `sync_uri_too_long_is_not_retried`; `delivery_uri_too_long_stops_synchronization_with_an_error` | MATCH | |
| 67 | Impression and event posts: 4xx drops the batch; transient errors are retried | Dart `BatchSubmitter` | `runtime/delivery.cpp:62-66,132,164,194` | `delivery_client_error_statuses_drop_the_batch_and_transient_ones_are_retried` | MATCH | |
| 68 | Dart retries a failed batch once on the next flush, then drops it | Dart `BatchSubmitter` | `runtime/recorder.cpp` keeps failed bulks, bounded by queue size | `recorder_failed_bulks_come_back_first_and_are_bounded`; `delivery_destroy_retries_every_failed_post_until_delivered` | INTENTIONAL-DIFFERENCE | C++ keeps a failed batch until it is delivered or the queue bound drops it. Better for flaky device networks. Not documented. Now documented in the README and `client_side.hpp`. |
| 69 | 401/403 on impressions and events | Dart (`authFailure`) | `delivery.cpp:62-66` keeps the batch and posts once per flush | `delivery_destroy_does_not_retry_when_the_key_is_refused` | INTENTIONAL-DIFFERENCE | The key may be accepted later. Code comment only. Now documented in the README and `client_side.hpp`. |
| 70 | SDK sends `SplitSDKVersion: cpp_st-<ver>` (`cpp_mt-` server-side) | SDK Basics; task brief | `src/version.cpp:13,15`; `runtime/http.cpp:109` | `client_side_flavor_sends_cpp_st_version`; `server_side_flavor_sends_cpp_mt_version`; `the_two_flavors_report_different_versions_on_the_wire`; `each_flavor_has_its_own_well_formed_sdk_version` | MATCH | |
| 71 | `Authorization: Bearer <sdk key>` | SDK Basics | `runtime/http.cpp` | `http_sends_sdk_headers_and_keeps_reserved_ones` | MATCH | |
| 72 | IP and hostname are server-side only | HDH; SDK Basics | `src/sdk/config.cpp:238-240`; `flavor.cpp:120` `ReportsHost() == false`; `http.cpp:111-112` | `http_device_rejects_zero_response_limit_and_never_sends_machine_identifiers`; `http_metadata_skips_machine_when_ip_unknown` | MATCH | `Config::ip_addresses_enabled` defaults to true but the client-side flavor ignores it. |
| 72b | `SplitSDKClientKey` header | Docs are silent | `push.cpp:755`; `flavor.cpp:132` (query form on the stream) | `device_streaming_authenticates_for_the_key_and_takes_over_from_polling` | INTENTIONAL-DIFFERENCE | Verified in `push.cpp:755` (header) and `flavor.cpp:132` (URL): sent on the SSE stream only, as the last four characters of the SDK key; `http.cpp` never adds it to the REST calls. The Python and Rust SDKs this one follows send it on their stream; Dart, Go and Java do not mention it. Documented in `client_side.hpp` and the README. Still needs confirming against the live service. |
| 73 | `SplitSDKImpressionsMode` header on impression posts | Dart | `runtime/senders.cpp:139` | `senders_impressions_grouped_by_sorted_feature` | MATCH | |
| 74 | Localhost mode on client-side SDKs | HDH JS/Android/iOS ("localhost") | `client_side.hpp:20` "The localhost key, redis and storage_wrapper are not supported" | `device_rejects_unsupported_configurations` | INTENTIONAL-DIFFERENCE | Documented in the header. |
| 75 | Flag sets filter in config | SDK Basics; HDH | `runtime/sync.cpp:67` | `sync_flag_sets_filter_is_sent_and_applied` | MATCH | |

### 1.4 Impressions, events, consent, cache

| # | Behaviour | Doc source | C++ implementation | C++ test | Verdict | Note |
|---|---|---|---|---|---|---|
| 76 | `impressionsMode`: OPTIMIZED default, DEBUG, NONE | HDH; SDK Basics | `config.hpp:113`; `core/impressions.hpp:101` | `debug_mode_sends_every_impression_attributed_to_its_own_key`; `optimized_mode_dedupes_per_key_and_counts_the_repeats` | MATCH | |
| 77 | OPTIMIZED dedupes inside the current hour; a changed treatment is a new impression | SDK Basics (1 h LRU) | `core/impressions.cpp:140-143`; `impressions.hpp:21` | `optimized_mode_treats_a_changed_treatment_of_a_key_as_a_new_impression` | MATCH | On a device the observer cache holds 500 entries (`impressions.hpp:24`), against 500,000 server-side. |
| 78 | NONE mode: no impression is sent, counts and unique keys are tracked, client-side posts to the `/keys/cs` endpoint | SDK Basics; Dart | `core/impressions.cpp`; `runtime/delivery.cpp` | `none_mode_not_ready_key_sends_no_impression_but_counts_and_tracks_its_unique_key`; `delivery_device_unique_keys_use_client_side_endpoint_and_survive_a_failure` | MATCH | |
| 79 | Impressions are attributed to the evaluating key | Dart | `runtime/recorder.cpp:96-100` | `debug_mode_sends_every_impression_attributed_to_its_own_key` | MATCH | |
| 80 | Consent default GRANTED; an invalid value falls back to GRANTED | Client Side User Consent | `config.hpp:179` (`enum class`, so no invalid value) | `consent_declined_from_the_start_sends_no_user_data_but_still_sends_telemetry` | MATCH | |
| 81 | UNKNOWN: impressions and events are recorded but not sent | Client Side User Consent | `delivery.cpp:118,150,182,208`; `recorder.cpp:69,211-219` | `consent_unknown_records_but_sends_nothing_until_granted_for_every_key`; `user_consent_unknown_queues_until_granted_and_declined_discards` | MATCH | |
| 82 | DECLINED: nothing recorded, queued data discarded | Client Side User Consent | `recorder.cpp:102,172,211-219` | `consent_declined_drops_what_was_queued_and_stops_recording_for_every_key` | MATCH | |
| 83 | Status cannot return to UNKNOWN (warning, ignored) | Client Side User Consent | `inner.cpp:512-517` | `user_consent_unknown_queues_until_granted_and_declined_discards` (`runtime_device_test.cpp:735-744`) | MATCH | |
| 84 | Impression listener is not called when DECLINED | Client Side User Consent | `recorder.cpp:101-102` | `user_consent_declined_records_nothing_and_the_listener_hears_nothing` | MATCH | |
| 85 | `track()` when DECLINED returns false (after validation) | Client Side User Consent | `core/client.cpp:229-253`; `recorder.cpp:172` | `user_consent_declined_records_nothing_and_the_listener_hears_nothing` | MATCH | |
| 86 | Telemetry is always sent regardless of consent | Client Side User Consent | `delivery.cpp` (consent checks apply to impressions, events, counts only) | `consent_declined_from_the_start_sends_no_user_data_but_still_sends_telemetry` | MATCH | |
| 87 | `Flush()` sends queued impressions and events and keeps the SDK running | Thin spec; Dart | `inner.cpp:494-503` | `flush_sends_queued_data_and_keeps_the_sdk_running`; `flush_returns_at_its_deadline_when_the_service_does_not_answer` | MATCH | When consent is not Granted it returns true only if nothing is pending. The Thin spec also says flush covers telemetry; that is not asserted. |
| 88 | `track()` allowed before ready, with a warning | Dart | `core/client.cpp:235-239` | `sdk_standalone_syncs_evaluates_and_flushes_on_destroy` | MATCH | |
| 89 | Event and property validation (event type pattern, 32 KB, 300 properties) | Dart; HDH | `core/validation.cpp:10-20` | `validate_track_inputs` | MATCH | |
| 90 | Cache expiry 10 days by default, minimum 1 day | HDH `expirationDays` 10 | `config.hpp:169`; `runtime/cache.cpp:80,121-125` | `device_cache_expires_after_ten_days_by_default_and_never_below_one_day` | MATCH | |
| 91 | `clearOnInit` default false, clears at most once per 24 h | HDH | `cache.cpp:114-120` | `device_cache_clear_on_init_discards_it_once_a_day_and_expiry_has_a_minimum` | MATCH | |
| 92 | Cache holds flags, RBS and the first key's memberships; another key or a damaged file is ignored | HDH (JS shares flags) | `cache.cpp:105-110` fingerprint | `device_cache_is_ignored_for_another_key_expiry_and_damage` | INTENTIONAL-DIFFERENCE | One file, one identity. README:88 describes the file; the "first key only" limit is stated in the header. |
| 93 | Telemetry (config and usage stats) is sent | SDK Basics; HDH | `runtime/telemetry.cpp` | `telemetry_config_stats_shape`; `telemetry_usage_stats_pop_and_keep_counters` | MATCH | Dart does not implement telemetry. |

Count of rows: 94 (rows 1-93 plus 72b).

## 2. Counts per verdict

Run `awk` on the table to recount if you edit it. After the fixes of branch `feature/FME-21869-docs-conformance-fixes` (the review found 74, 15 and 5):

| Verdict | Rows |
|---|---|
| MATCH | 78 |
| INTENTIONAL-DIFFERENCE | 16 |
| GAP | 0 |

## 3. Gaps, with suggested fixes

Status: all five are closed. Gaps 1 to 4 were fixed in code with tests (rows 36, 34, 38, 41); gap 5 (row 7) is now a documented decision, keep no trim. The text below is the original finding.

1. **Row 36: SEGMENTS_UPDATE carries segment names.** The SDK events spec says `names = []` for every memberships or segments change (names are flag names only). `dispatcher.cpp:250,261` pass the changed segment names and `parity_events_test.cpp:177-196` asserts them. Fix: pass `{}` in `Sink` (`kSegmentsUpdated`) and `KeySink`, and change the test to expect an empty set. If the segment names are useful to keep, put them behind a separate, clearly named field.
2. **Row 34: READY and READY_FROM_CACHE have no metadata.** Spec requires `initialCacheLoad` (bool) and `lastUpdateTimestamp` (ms; null when loaded from cache). Fix: extend `EventMetadata` (or add a variant) and fill it in `Dispatcher::ReadyNotifier` / `ReadyFromCacheNotifier`; `EventHandler` already receives a `const EventMetadata*`.
3. **Row 38: only the first handler per event is kept.** Spec: allow several callbacks per event. Fix: make `scope.handlers` a multimap or vector, deliver in registration order, keep the "empty handler is ignored" rule, and keep replay per late handler.
4. **Row 41: `SplitClient::IsReady()` is true from cache.** Fix: make `KeyReady` use the real readiness (`runtime_->IsReady()` plus `loaded_keys_`), as `ScopeReady` does. Keep evaluating from cache in `StateFor`. Add a test: from cache, `IsReady()` is false until SDK_READY.
5. **Row 7: keys are not trimmed.** Decide the cross-SDK rule first (check `javascript-commons` `validateKeyValue` and the conformance fixtures). If JS and Dart trim, trim in `ValidateKey` and warn, as `RemoveEmptySpaces` does for flag names. If not, record the reason in `client_side.hpp` and fix the Dart side or the audit doc.

## 4. Intentional differences that should be written down

| Difference (row) | Already documented? |
|---|---|
| 100-key cap (2) | Yes: `client_side.hpp:42`, `docs/client-side-parity.md`, README |
| `client.Destroy()` only closes its key, no-op on the first key (12) | Yes: `client_side.hpp:116-119` |
| A destroyed key is served again (13) | Yes: `client_side.hpp` |
| Extra `WaitUntilReady` and `BlockUntilReady` (49) | Yes: `client_side.hpp:106-111` |
| Localhost, redis and storage wrapper not supported (74) | Yes: `client_side.hpp:20` |
| Keys are not trimmed (7) | Yes, with the reason (`client_side.hpp` Keys, README). Decision: keep no trim; Dart differs. |
| 429 and 408 are retried (65) | Yes: README, `client_side.hpp`, `api.hpp` |
| `impressions_queue_size` 10000, `events_queue_size` 10000, `events_push_rate` 10 s, first-push window 0 (58-60) | Yes: `config.hpp` and README give the rationale and the JS/mobile figures |
| Failed batches are kept until delivered or bounded (68), 401/403 batches kept (69) | Yes: README and `client_side.hpp` |
| NoOp client never fires TIMED_OUT (42) | Yes: README, `client_side.hpp`, `docs/dart-parity-audit.md` B4 |
| `SplitSDKClientKey` sent on the SSE stream only (72b) | Yes: README and `client_side.hpp` (verified in `push.cpp`, `flavor.cpp`; not against the live service) |
| Timeout unit is `std::chrono` (30) | Implicit in the type |
| Cache holds the first key's identity only (92) | Partly (README:88, header) |
| Late-subscriber replay differs from the JS HDH page (21) | Yes: `client_side.hpp` `On()` and README state what is replayed |
| FROM_CACHE without a cache, and TIMED_OUT with a cache, follow JS/Android and the spec, not the Flutter page (32, 33) | No |

## 5. Double-checks of the merged behaviours

| Item | Result |
|---|---|
| `ready_timeout`: default 10 s | `config.hpp:140`; `sdk_layer_the_default_ready_timeout_is_ten_seconds` pins it. |
| `ready_timeout`: per key | `inner.cpp:397-410`; test passes (I ran it). |
| `ready_timeout`: late keys | A key added before the factory deadline gets the time left; after it, a full window (`inner.cpp:405-410`). |
| `ready_timeout`: off when <= 0 | `inner.cpp:398`; `sdk_layer_a_non_positive_ready_timeout_never_fires`. |
| `ready_timeout`: cancelled on Destroy | `inner.cpp:469`; `sdk_layer_destroy_cancels_the_ready_timer_at_once`. Also cancelled per key (`inner.cpp:386`) and skipped when ready (`inner.cpp:418-420`). |
| `kSdkReadyFromCache` | Once, after the cache load, or just before READY when there is no cache (`events.cpp:81-95`, three tests). Carries `initialCacheLoad` and `lastUpdateTimestamp` (gap 2, fixed). `IsReady()` is false until SDK_READY (gap 4, fixed). |
| Shared NoOp client for invalid keys | Yes: one inner reused (`inner.cpp:352-356`). |
| Bucketing-key and 250-char validation | Yes, for both keys, at factory creation and at `client(key)`. Whitespace is not trimmed, by decision (row 7). |
| Flag-set methods before ready | Empty map, warning, no impression (`inner.cpp:649-656`). A single flag or a list returns control and records `not ready`. |
| Destroy blocking and flush | First caller flushes within `flush_timeout`; other callers block until it ends; idempotent (`inner.cpp:445-491`). `DestroyKey` flushes the shared recorder first. |
| Consent changes | UNKNOWN to GRANTED or DECLINED allowed. Back to UNKNOWN ignored with a warning. DECLINED discards the queue and silences the listener. Telemetry still sent. |
| `SplitSDKVersion` | `cpp_st-<version>` client-side, `cpp_mt-<version>` server-side (`version.cpp:13,15`). |
| Polling-rate fallbacks | Non-positive falls back to 60 s client-side (30 s server-side); positive kept; minimums are server-side only. |
| STREAMING_RESET | Handled at `push.cpp:281-310`: re-authenticates for every served key and reconnects. Uses the error backoff. |
| `Cache-Control` | Sent only on fetches that a streaming notification triggered (flags, memberships and server-side segments). |

## 6. Things I could not verify

- The live service: client-side `/sse`, `users=` and `SplitSDKClientKey` behaviour are verified against mock servers only (the "C++ client SDK: approaches" page says the same).
- The Flutter HDH page versus the other pages on FROM_CACHE (no cache) and TIMED_OUT (cache present). I followed the majority and the SDK events spec.
- What JS `validateKeyValue` does with whitespace. I only have the Dart note that trimming is "Node parity".
- A TIMED_OUT/cache mix, the RBS-only SDK_UPDATE case, and a late key under `sync_enabled=false`: no test.
- Whether telemetry is part of `Flush()` and of the destroy flush (Thin spec says yes). I did not trace `telemetry` posting through `Flush`.
- I did not read the parts of `src/runtime/delivery.cpp` (lines 200-417), `telemetry.cpp` or the Dart streaming, `flags_fetcher` and unique-keys code in full.
- I did not fetch Jira FME-19100 and FME-21873. FME-21869 only says "testing: host-safety tests, qualification record and documentation so far".
- The Thin clients spec is for the remote-evaluator thin client (JWT, `/evaluations`). I used it for readiness, events, consent and retry rules only; its retry list (incl. 429) may not be intended for local-evaluation SDKs.
- Some doc statements (e.g. "destroy() on a client also destroys the factory") are from the JS/Android/iOS pages; I did not check the Browser page for differences.
