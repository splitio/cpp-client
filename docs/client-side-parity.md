# Client-side SDK parity: where the C++ device mode differs

Compared against the public Harness FME documentation for the standard client-side SDKs
(JavaScript, Android; the iOS page was fetched but not read in detail), the Android Thin SDK, the
"Remote vs local evaluation" page and the SDK key-types page, on 29 October 2026. These are
documentation sources, not source-code reads, and behaviour in the docs may not match every SDK
version. The status column was brought up to date with the code on 2 November 2026 by reading the
public headers and tests; nothing here was tested against a real client-side key or the live
backend.

## What matches

| Behaviour | Harness client SDKs | C++ device mode |
| --- | --- | --- |
| Client-side SDK key, never a server key | Yes | Yes (documented; not detectable) |
| Rules downloaded from `/splitChanges`, evaluated in-process | Yes | Yes |
| Segments from `/memberships/{key}` only, never `/segmentChanges` | Yes | Yes |
| One client bound to one matching key; several keys per factory (JavaScript, Java, Dart: `factory.client(key)`) | Yes | Yes: `factory.client()` and `factory.client(key)`, up to 100 keys, readiness and events per key |
| Impressions (optimized, debug, none), events, listener, `Destroy()` flush | Yes | Yes |
| Fallback treatments, flag sets, flag-set filter, `sync_enabled` | Yes | Yes |
| Ready timeout that keeps retrying, `SDK_UPDATE` with metadata | Yes | Yes |
| Localhost mode, proxy, header hook | Yes | Yes (localhost is not combinable with device mode) |
| Persistent cache, `SDK_READY_FROM_CACHE` | Yes | Yes (`Config::device_cache`) |
| Streaming | On by default, polling as fallback | Yes (`Config::streaming_enabled`, membership notifications) |
| Attributes bound to the client | `setAttribute` and friends | No, as in Dart (C11 in `dart-parity-audit.md`); `client_side::SplitClient` takes attributes per call |
| `Flush()` without destroying | Yes | Yes (`client_side::SplitClient::Flush`) |
| User consent | `GRANTED`, `DECLINED`, `UNKNOWN` | Yes (`Config::user_consent`, `SetUserConsent`) |
| Default traffic type | Yes | No: `client_side::SplitClient::Track` takes the traffic type on every call |
| Certificate pinning | Android, iOS | Yes (`Config::tls.pinned_public_keys`) |

## Still different

| # | Difference | Harness client SDKs | C++ today | Why it matters |
| --- | --- | --- | --- | --- |
| 1 | Polling defaults | JS and Dart: flags 60 s, segments 60 s. Android: flags 3600 s, segments 1800 s. | 60 s for both in a `client_side::SplitFactory` unless set (30 s for server-side and localhost). `Config::features_refresh_rate` and `segments_refresh_rate` are now `std::optional`. | Android polls far less often. 60 s is the JS/Dart value; confirm with Comcast, who may want a longer period to cut request volume. |
| 2 | Startup tuning | JS: `readyTimeout` 10 s, `requestTimeoutBeforeReady` 5 s, `retriesOnFailureBeforeReady` 1. | `BlockUntilReady(timeout)`, `connection_timeout` 1.5 s, `events_first_push_window` exists but defaults to 0; no startup-specific request timeout. | Behaviour on slow links. |
| 3 | Queue defaults | Impressions queue 30,000 (JS, Android); events queue 500 (JS), 10,000 (Android). | 10,000 and 10,000. Device impression dedupe cache is 500. | Keep deliberate, memory-driven values and document them. |
| 4 | Background pause | Mobile SDKs pause sync in the background. | Not applicable on a box without an app lifecycle; `sync_enabled` and `Flush` are the controls. | Optional. |
| 5 | Thin (remote) mode | Separate thin SDKs call the Remote Evaluator, cache results, refetch on target change. | Not built. The Remote Evaluator contract is not in this repo. | Only needed if the customer does not want rules on the device. Tracked as question 2 in `docs/open-questions.md`. |

## Attribute rules: decided 6 November 2026

Numeric and date rules (`age >= 18`, `signup >= 2026-01-01`) have to read the attribute the application passes.
The SDKs do not agree, so the choice is recorded here (checked in the source of each SDK on 5 November 2026):

| SDK | Decimal attribute against a number rule | Date attribute |
| --- | --- | --- |
| JavaScript browser, Dart | Compared as a number | Milliseconds |
| Java | No match (only `Integer` and `Long` are read) | Milliseconds |
| Go, Python, Rust conformance suite | No match (integers only) | Seconds (the rule's milliseconds are divided by 1000) |

**Decision:** the client-side SDK (`client_side::SplitFactory`, `AttributeRules::kBrowser`) follows the browser SDK and the
Dart SDK: any number is compared as a number, and a date attribute is milliseconds, the unit of the rule's own date.
The server-side SDK keeps the server rules (`AttributeRules::kServer`), which is what the shared conformance suite
asks for, so the 310,777 conformance cases are unchanged. The choice is made once per flavor in
`Flavor::attribute_rules()` and reaches the matchers through `core::ParseOptions`, so it also applies to flags
loaded from the persistent cache and to rule-based segments.

Details of the client-side rules:

- A number, whole or decimal, is compared as a double, as in JavaScript. `NaN` never matches.
- A date is cut to the minute (to the day for "equal to") in UTC before it is compared, as before, but in milliseconds.
- A string is read as a number only if it is made of digits (the server rule). The JavaScript SDK would also read
  `"21.5"`; here that does not match. Booleans and lists never match a numeric rule.
- Localhost mode and the Redis consumer still parse with the server rules. Their flags rarely carry numeric rules.

Not settled outside this repo: Java reads date attributes in milliseconds while Go and Python read seconds, so the
shared conformance suite and the Java SDK disagree. That is for whoever owns the suite.

## Not checked

The iOS standard SDK page was not compared line by line. Whether the customer needs any of the
remaining differences is a customer question.
